#include "audio/pipewire_out.h"

#include <pthread.h>
#include <sched.h>

#include <chrono>
#include <thread>

#include <pipewire/pipewire.h>
#include <spa/support/thread.h>
#include <spa/param/audio/format-utils.h>

#include "engine/engine.h"
#include "engine/module.h"

namespace ion {
namespace {

constexpr uint32_t kChannels = 2;
constexpr uint32_t kStride = sizeof(float) * kChannels;

// Shared by all streams; must outlive them.
const pw_stream_events& streamEvents() {
  static const pw_stream_events events = [] {
    pw_stream_events e{};
    e.version = PW_VERSION_STREAM_EVENTS;
    e.state_changed = [](void* self, pw_stream_state old, pw_stream_state state, const char* error) {
      PipeWireOutput::onStateChanged(self, old, state, error);
    };
    e.process = &PipeWireOutput::onProcess;
    return e;
  }();
  return events;
}

}  // namespace

PipeWireOutput::PipeWireOutput(Module& module, Options options) : module_(module), options_(options) {
  pw_init(nullptr, nullptr);
}

PipeWireOutput::~PipeWireOutput() {
  stop();
  pw_deinit();
}

void PipeWireOutput::onStateChanged(void* self, int /*oldState*/, int state, const char* error) {
  auto* out = static_cast<PipeWireOutput*>(self);
  if (error) out->lastError_ = error;
  out->state_.store(state, std::memory_order_release);
  pw_thread_loop_signal(out->loop_, false);
}

void PipeWireOutput::onProcess(void* self) {
  auto* out = static_cast<PipeWireOutput*>(self);

  if (!out->checkedRealtime_) {
    const int policy = sched_getscheduler(0) & ~SCHED_RESET_ON_FORK;
    out->realtime_.store(policy == SCHED_FIFO || policy == SCHED_RR, std::memory_order_relaxed);
    out->checkedRealtime_ = true;
  }

  pw_buffer* b = pw_stream_dequeue_buffer(out->stream_);
  if (!b) return;
  spa_data& d = b->buffer->datas[0];
  auto* dst = static_cast<float*>(d.data);
  if (!dst) { pw_stream_queue_buffer(out->stream_,b); return; }

  uint32_t frames = d.maxsize / kStride;
  if (b->requested) frames = std::min(frames, static_cast<uint32_t>(b->requested));

  // The graph clock advances by one cycle's worth of frames per callback. If it
  // moved further, cycles were skipped: count a dropout.
  pw_time t{};
  const bool haveTime = pw_stream_get_time_n(out->stream_, &t, sizeof t) == 0;
  if (haveTime && t.ticks != 0) {
    if (out->lastTicks_ != 0 && out->lastFrames_ != 0 && t.ticks > out->lastTicks_ &&
        t.ticks - out->lastTicks_ > out->lastFrames_ + out->lastFrames_ / 2)
      out->dropouts_.fetch_add(1, std::memory_order_relaxed);
    out->lastTicks_ = t.ticks;
  }
  out->lastFrames_ = frames;

  // t.now is the CLOCK_MONOTONIC start of this graph cycle: the reference for
  // placing timestamped MIDI.
  out->module_.process(dst, frames, haveTime ? t.now : 0);

  d.chunk->offset = 0;
  d.chunk->stride = static_cast<int32_t>(kStride);
  d.chunk->size = frames * kStride;
  pw_stream_queue_buffer(out->stream_, b);
}

// Helpers share the tracks when there are many. They get the audio thread's
// priority from PipeWire; without it they'd only make the sound wait.
// No audio runs yet: the loop starts after this.
void PipeWireOutput::startHelpers(spa_thread_utils* priorities) {
  auto& crew = module_.crew();
  const int helpers = options_.threads ? options_.threads - 1 : Crew::suggested();
  if (!priorities || helpers < 1) return;
  crew.start(helpers, [&](pthread_t& thread, void* (*run)(void*), void* arg) {
    spa_thread* made = spa_thread_utils_create(priorities, nullptr, run, arg);
    if (!made) return false;
    thread = reinterpret_cast<pthread_t>(made);
    spa_thread_utils_acquire_rt(priorities, made, -1);
    return true;
  });
  if (!crew.realtime()) crew.stop();
  threads_ = 1 + crew.helpers();
}

bool PipeWireOutput::start(std::string& error) {
  loop_ = pw_thread_loop_new("ion-pipewire", nullptr);
  if (!loop_) {
    error = "could not create a PipeWire loop";
    return false;
  }

  pw_properties* props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
                                           PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "ion",
                                           PW_KEY_NODE_NAME, "ion", PW_KEY_NODE_DESCRIPTION, "ion sound module",
                                           nullptr);
  // A request, not a force: PipeWire runs the graph at the smallest latency any
  // client asks for that the device allows, and goes back when we quit.
  pw_properties_setf(props, PW_KEY_NODE_LATENCY, "%u/%d", options_.latencyFrames, kSampleRate);

  pw_thread_loop_lock(loop_);
  stream_ = pw_stream_new_simple(pw_thread_loop_get_loop(loop_), "ion", props, &streamEvents(), this);
  if (!stream_) {
    pw_thread_loop_unlock(loop_);
    error = "could not create a PipeWire stream (is PipeWire running?)";
    return false;
  }

  uint8_t podBuffer[1024];
  spa_pod_builder builder = SPA_POD_BUILDER_INIT(podBuffer, sizeof podBuffer);
  spa_audio_info_raw info{};
  info.format = SPA_AUDIO_FORMAT_F32;
  info.rate = kSampleRate;
  info.channels = kChannels;
  info.position[0] = SPA_AUDIO_CHANNEL_FL;
  info.position[1] = SPA_AUDIO_CHANNEL_FR;
  const spa_pod* params[1] = {spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};

  const int rc = pw_stream_connect(
      stream_, PW_DIRECTION_OUTPUT, PW_ID_ANY,
      static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                   PW_STREAM_FLAG_RT_PROCESS),
      params, 1);
  pw_core* core = rc < 0 ? nullptr : pw_stream_get_core(stream_);
  pw_context* context = core ? pw_core_get_context(core) : nullptr;
  auto* priorities = context ? static_cast<spa_thread_utils*>(pw_context_get_object(context, SPA_TYPE_INTERFACE_ThreadUtils)) : nullptr;
  pw_thread_loop_unlock(loop_);
  if (rc < 0) {
    error = "could not connect the PipeWire stream";
    return false;
  }
  startHelpers(priorities);

  if (pw_thread_loop_start(loop_) < 0) {
    error = "could not start the PipeWire thread";
    return false;
  }

  // Wait up to 3 s for the stream to start (or fail).
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (std::chrono::steady_clock::now() < deadline) {
    const int s = state_.load(std::memory_order_acquire);
    if (s == PW_STREAM_STATE_STREAMING) return true;
    if (s == PW_STREAM_STATE_ERROR) {
      error = "PipeWire stream error: " + lastError_;
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  // PAUSED is normal until the graph runs; treat a connected stream as started.
  if (state_.load() == PW_STREAM_STATE_PAUSED) return true;
  error = "PipeWire stream did not start within 3 s";
  return false;
}

void PipeWireOutput::onInputState(void* self,int state) {
  static_cast<PipeWireOutput*>(self)->inputState_.store(state,std::memory_order_release);
}

void PipeWireOutput::onInput(void* self) {
  auto& out=*static_cast<PipeWireOutput*>(self);
  auto* buffer=pw_stream_dequeue_buffer(out.input_);
  if (!buffer) return;
  const auto& d=buffer->buffer->datas[0];
  if (d.data && d.chunk && d.chunk->offset<d.maxsize && d.chunk->offset%alignof(float)==0 &&
      (d.chunk->stride==0 || d.chunk->stride==static_cast<int>(kStride))) {
    const auto* src=reinterpret_cast<const float*>(static_cast<const uint8_t*>(d.data)+d.chunk->offset);
    const auto bytes=std::min(d.chunk->size,d.maxsize-d.chunk->offset);
    out.module_.pushInput(src,bytes/kStride);
  }
  pw_stream_queue_buffer(out.input_,buffer);
}

bool PipeWireOutput::startInput(std::string& error) {
  if (!loop_ || !stream_) { error="no PipeWire playback stream"; return false; }
  if (input_) return true;
  static const pw_stream_events events=[]{
    pw_stream_events e{};
    e.version=PW_VERSION_STREAM_EVENTS;
    e.state_changed=[](void* self,pw_stream_state,pw_stream_state state,const char*) {
      onInputState(self,state);
    };
    e.process=&PipeWireOutput::onInput;
    return e;
  }();
  auto* props=pw_properties_new(PW_KEY_MEDIA_TYPE,"Audio",PW_KEY_MEDIA_CATEGORY,"Capture",
    PW_KEY_MEDIA_ROLE,"Music",PW_KEY_APP_NAME,"ion",PW_KEY_NODE_NAME,"ion-input",
    PW_KEY_NODE_DESCRIPTION,"ion · record",nullptr);
  pw_properties_setf(props,PW_KEY_NODE_LATENCY,"%u/%d",options_.latencyFrames,kSampleRate);
  const auto quantum = module_.status().callbackFrames.load();
  const auto generation = module_.primeInput(quantum ? quantum : options_.latencyFrames);
  inputState_.store(PW_STREAM_STATE_UNCONNECTED);
  pw_thread_loop_lock(loop_);
  input_=pw_stream_new_simple(pw_thread_loop_get_loop(loop_),"ion-input",props,&events,this);
  uint8_t pod[1024];
  spa_pod_builder builder=SPA_POD_BUILDER_INIT(pod,sizeof pod);
  spa_audio_info_raw format{};
  format.format=SPA_AUDIO_FORMAT_F32;
  format.rate=kSampleRate;
  format.channels=kChannels;
  format.position[0]=SPA_AUDIO_CHANNEL_FL;
  format.position[1]=SPA_AUDIO_CHANNEL_FR;
  const spa_pod* params[]={spa_format_audio_raw_build(&builder,SPA_PARAM_EnumFormat,&format)};
  int rc=input_ ? pw_stream_connect(input_,PW_DIRECTION_INPUT,PW_ID_ANY,
      static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT|PW_STREAM_FLAG_MAP_BUFFERS|PW_STREAM_FLAG_RT_PROCESS),
      params,1) : -1;
  pw_thread_loop_unlock(loop_);
  if (rc>=0) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while (std::chrono::steady_clock::now()<deadline) {
      auto state=inputState_.load(std::memory_order_acquire);
      if (state == PW_STREAM_STATE_STREAMING && module_.inputReady(generation)) return true;
      if(state==PW_STREAM_STATE_ERROR) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  stopInput();
  error="no active PipeWire input · check default source and permissions";
  return false;
}

void PipeWireOutput::stopInput() {
  if (!input_) return;
  pw_thread_loop_lock(loop_);
  pw_stream_disconnect(input_);
  pw_stream_destroy(input_);
  input_=nullptr;
  pw_thread_loop_unlock(loop_);
}

void PipeWireOutput::stop() {
  stopInput();
  if (loop_) pw_thread_loop_stop(loop_);
  module_.crew().stop();
  if (stream_) {
    pw_stream_destroy(stream_);
    stream_ = nullptr;
  }
  if (loop_) {
    pw_thread_loop_destroy(loop_);
    loop_ = nullptr;
  }
}

}  // namespace ion
