#include "engine/module.h"
#include "audio/stream_take.h"

#include "engine/plaits/plaits_engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numbers>
#include <utility>

#include "core/denormals.h"
#include "engine/drum/drum_engine.h"
#include "engine/fm/fm_engine.h"
#include "studio/expression.h"

namespace ion {
namespace {

// Meter decay per 64-frame block: about 20 dB per second.
constexpr float kPeakDecay = 0.99694f;
// RMS smoothing per block: ~300 ms.
constexpr float kRmsCoeff = 0.0044f;

constexpr uint8_t kCcAllNotesOff = 123;

struct PanGains {
  float left, right;
};

// Constant-power pan, unity at centre: hard left is +3 dB on the left, silent right.
PanGains panGains(float pan) {
  // Make a centred group transparent and avoid a residual on the muted
  // channel at either extreme, independent of libm and SIMD rounding.
  if (pan == 0.f) return {1.f, 1.f};
  if (pan <= -1.f) return {std::numbers::sqrt2_v<float>, 0.f};
  if (pan >= 1.f) return {0.f, std::numbers::sqrt2_v<float>};
  const float theta = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * std::numbers::pi_v<float> / 4.0f;
  return {std::numbers::sqrt2_v<float> * std::cos(theta), std::numbers::sqrt2_v<float> * std::sin(theta)};
}

void meter(const float* l, const float* r, std::size_t n, float& peakL, float& peakR, float& msL, float& msR,
           MeterStatus& out) {
  float pl = 0, pr = 0, sl = 0, sr = 0;
  for (std::size_t i = 0; i < n; ++i) {
    pl = std::max(pl, std::fabs(l[i]));
    pr = std::max(pr, std::fabs(r[i]));
    sl += l[i] * l[i];
    sr += r[i] * r[i];
  }
  peakL = std::max(pl, peakL * kPeakDecay);
  peakR = std::max(pr, peakR * kPeakDecay);
  msL += kRmsCoeff * (sl / static_cast<float>(n) - msL);
  msR += kRmsCoeff * (sr / static_cast<float>(n) - msR);
  out.peakLeft.store(peakL, std::memory_order_relaxed);
  out.peakRight.store(peakR, std::memory_order_relaxed);
  out.rmsLeft.store(std::sqrt(msL), std::memory_order_relaxed);
  out.rmsRight.store(std::sqrt(msR), std::memory_order_relaxed);
}

}  // namespace

Module::Module() : clock_(kSampleRate) {
  for (int t = 0; t < kMaxTracks; ++t) channels_[static_cast<std::size_t>(t)] = t < 16 ? t : -1;
  for (int s = 0; s < ParamStore::kScopes; ++s)
    for (int i = 0; i < kMixerParamCount; ++i)
      values_[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)] = mixerParams()[static_cast<std::size_t>(i)].def;
  for (int s = 0; s < kScopeCount; ++s) {
    const PanGains g = panGains(0);
    strips_[static_cast<std::size_t>(s)].gainLeft = g.left;
    strips_[static_cast<std::size_t>(s)].gainRight = g.right;
  }
  master_.gainLeft = master_.gainRight = 1.0f;
  // Every track's modulation starts at its defaults, routed nowhere.
  for (int t = 0; t < kMaxTracks; ++t) {
    for (int i = 0; i < kModParamCount; ++i) {
      const ParamRef ref{static_cast<uint16_t>(t), static_cast<uint16_t>(kModBase + i)};
      values_[static_cast<std::size_t>(t)][ref.index] = modParams()[static_cast<std::size_t>(i)].def;
      store_.publish(ref, modParams()[static_cast<std::size_t>(i)].def);
    }
    modTarget_[static_cast<std::size_t>(t)].fill(-1);
    modApplied_[static_cast<std::size_t>(t)].fill(-1);
    for (auto& v : status_.modLive[static_cast<std::size_t>(t)]) v.store(-1.0f, std::memory_order_relaxed);
  }
  // The send buses' own effects: wet only, always in.
  for (const auto& [scope, type] : {std::pair{kDelayScope, EffectType::Delay}, std::pair{kReverbScope, EffectType::Reverb}}) {
    Effect* e = createEffect(type).release();
    e->setWetOnly(true);
    fx_[scope][0] = e;
    fxMix_[scope][0] = 1;
    const ParamRef on = insertOnRef(scope, 0);
    values_[scope][on.index] = 1;
    store_.publish(on, 1);
    const auto table = effectParams(type);
    for (std::size_t i = 0; i < table.size(); ++i) {
      const ParamRef ref = insertParamRef(scope, 0, static_cast<int>(i));
      values_[scope][ref.index] = table[i].def;
      store_.publish(ref, table[i].def);
    }
  }
}

Module::~Module() {
  crew_.stop();
  for (Engine* e : engines_) delete e;
  for (auto& scope : fx_)
    for (Effect* e : scope) delete e;
  delete programs_;
  // Samples belong to the Session, which frees them itself.
  while (auto n = notifications_.pop()) {
    if (n->type == Notification::Type::EngineRetired) delete n->engine;
    if (n->type == Notification::Type::ProgramsRetired) delete n->programs;
    if (n->type == Notification::Type::EffectRetired) delete n->effect;
    if (n->type == Notification::Type::BankRetired) delete n->plaitsBank;
    if (n->type == Notification::Type::RoutingRetired) delete n->midiRouting;
  }
  // Engines and tables still in flight to the audio thread.
  while (auto c = commandQueue_.pop()) {
    if (c->type == Command::Type::SetTimeline) delete c->timeline;
    if (c->type == Command::Type::MixPreview) delete c->mix;
    if (c->type == Command::Type::SoundPreview) delete c->sound;
    if (c->type == Command::Type::SetEngine) delete c->engine;
    if (c->type == Command::Type::SetPrograms) delete c->programs;
    if (c->type == Command::Type::SetInsert) delete c->effect;
    if (c->type == Command::Type::SetPlaitsBank) delete c->plaitsBank;
    if (c->type == Command::Type::MidiRouting) delete c->midiRouting;
  }
}

bool Module::pushMidi(const MidiEvent& e) {
  if (midiQueue_.push(e)) return true;
  status_.droppedMidi.fetch_add(1, std::memory_order_relaxed);
  return false;
}

bool Module::pushCommand(const Command& c) {
  if (!commandQueue_.push(c)) return false;
  ++submitted_;
  return true;
}

std::optional<Notification> Module::popNotification() { return notifications_.pop(); }

void Module::releaseSample(const Sample* s) noexcept {
  if (!s) return;
  Notification n{Notification::Type::SampleReleased};
  n.sample = s;
  notify(n);
}

void Module::notify(const Notification& n) noexcept {
  // If the control thread has stopped draining, a retired engine leaks rather
  // than being deleted here: never free memory on the audio thread.
  notifications_.push(n);
}

// ---------------------------------------------------------------------------
// audio thread

void Module::process(float* out, std::size_t frames, int64_t cycleNs) noexcept {
  disableDenormals();
  const auto start = std::chrono::steady_clock::now();
  midiOut_.cycle(outFrame_,cycleNs?cycleNs:std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count());

  // Place newly arrived MIDI on the frame timeline. In Tight mode an event that
  // arrived Δ before this cycle started plays at (callback length − Δ) into it:
  // a constant one-buffer delay instead of jitter.
  const int64_t latency = timing_ == MidiTiming::Tight ? static_cast<int64_t>(frames) : 0;
  while (auto e = midiQueue_.pop()) {
    int64_t frame = -1;
    switch (e->timing) {
      case MidiEvent::Timing::Now: break;
      case MidiEvent::Timing::Frame: frame = e->time; break;
      case MidiEvent::Timing::Monotonic:
        if (cycleNs != 0) {
          frame = outFrame_ + latency + (e->time - cycleNs) * kSampleRate / 1'000'000'000;
          // Clock skew or a stale timestamp must never park an event in the
          // future (it would hold up everything behind it) or far in the past.
          frame = std::clamp(frame, outFrame_, outFrame_ + latency + static_cast<int64_t>(frames));
        }
        break;
    }
    if (pendingCount_ == pending_.size()) {
      status_.droppedMidi.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    pending_[(pendingHead_ + pendingCount_) % pending_.size()] = {e->msg, frame};
    ++pendingCount_;
  }

  // Sharing starts at a load worth a few thread wake-ups. The sound is the
  // same either way, so moving back and forth is harmless.
  // Offline there's no hurry, and helpers that wait between small blocks only
  // take processors from whatever else is running.
  if (crew_.helpers()) {
    if (share_ == Share::Always || (share_ == Share::Auto && load_ > .1f) || (share_ == Share::Offline && load_ > .25f)) crew_.wake();
    if (share_ == Share::Offline && load_ < .04f) crew_.rest();
  }

  std::size_t done = 0;
  while (done < frames) {
    if (blockPos_ == kBlockSize) {
      renderBlock();
      blockPos_ = 0;
    }
    const std::size_t n = std::min(frames - done, kBlockSize - blockPos_);
    for (std::size_t i = 0; i < n; ++i) {
      out[2 * (done + i)] = left_[blockPos_ + i];
      out[2 * (done + i) + 1] = right_[blockPos_ + i];
    }
    blockPos_ += n;
    done += n;
  }
  if (share_ != Share::Always && share_ != Share::Offline) crew_.rest();
  monitor_.apply(out, frames);
  outFrame_ += static_cast<int64_t>(frames);

  const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
  const float period = static_cast<float>(frames) / static_cast<float>(kSampleRate);
  const float load = period > 0 ? elapsed.count() / period : 0.0f;
  load_ += 0.05f * (load - load_);
  status_.dspLoad.store(load_, std::memory_order_relaxed);
  if (load > status_.dspLoadPeak.load(std::memory_order_relaxed))
    status_.dspLoadPeak.store(load, std::memory_order_relaxed);
  status_.callbackFrames.store(static_cast<uint32_t>(frames), std::memory_order_relaxed);
}

void Module::drainCommands() noexcept {
  uint64_t applied = 0;
  while (auto c = commandQueue_.pop()) {
    handleCommand(*c);
    ++applied;
  }
  if (applied) applied_.fetch_add(applied, std::memory_order_release);
}

void Module::renderBlock() noexcept {
  beatGuide_.begin(frames_);
  midiOut_.begin(frames_);
  drainCommands();
  clock_.update(frames_);
  seq_.prepare();
  if (!clock_.present()) takeClockStopped();
  FmEngine::setClock(static_cast<uint64_t>(frames_));

  for (int t = 0; t < tracks_; ++t)
    if (Engine* e = engines_[t]) e->setTempo(seq_.tempo());
  sounds_.tempo(seq_.tempo());
  // Modulation (D-58): move the sources on a block, then put the routes on their targets.
  const double bpm = seq_.tempo();
  for (int t = 0; t < tracks_; ++t) {
    const auto ti = static_cast<std::size_t>(t);
    mod_[ti].advance(&values_[ti][kModBase], bpm, kBlockSize);
    modulate(t);
    for (int s = 0; s < kLfos + kModEnvs; ++s)
      status_.modSources[ti][static_cast<std::size_t>(s)].store(mod_[ti].source(kSrcLfo1 + s), std::memory_order_relaxed);
  }

  for (int t = 0; t < tracks_; ++t) {
    std::memset(trackLeft_[t], 0, sizeof trackLeft_[t]);
    std::memset(trackRight_[t], 0, sizeof trackRight_[t]);
  }

  // Render engines, splitting the block at each MIDI event so it lands on its frame.
  const int64_t blockEnd = frames_ + static_cast<int64_t>(kBlockSize);
  std::size_t pos = 0;
  while (pendingCount_ > 0) {
    const Pending& p = pending_[pendingHead_];
    if (p.frame >= blockEnd) break;
    std::size_t offset = p.frame < 0 ? 0 : static_cast<std::size_t>(std::max<int64_t>(0, p.frame - frames_));
    offset = std::max(offset, pos);  // late events play now, never out of order
    if (offset > pos) {
      seq_.render(pos, offset);
      pos = offset;
    }
    dispatch(p.msg, frames_ + static_cast<int64_t>(offset));
    pendingHead_ = (pendingHead_ + 1) % pending_.size();
    --pendingCount_;
  }
  if (pos < kBlockSize) seq_.render(pos, kBlockSize);
  if (offlineInput_ && !offlineInput_->instrumentOnly) {
    const int t = offlineInput_->track;
    for (std::size_t i = 0; i < kBlockSize; ++i) {
      offlineInput_->stereo[2*i] = trackLeft_[t][i];
      offlineInput_->stereo[2*i+1] = trackRight_[t][i];
    }
  }
  for (int t = 0; t < tracks_; ++t)
    if (Engine* e = engines_[t])
      for (const Sample* s; e->popReleased(s);) releaseSample(s);

  mix();
  // Clicks have the same delay as the limiter, after meters and all recorders.
  beatGuide_.render(left_, right_, kBlockSize, frames_);

  seq_.update();
  frames_ = blockEnd;
  status_.framesRendered.store(static_cast<uint64_t>(frames_), std::memory_order_relaxed);
  status_.bpm.store(static_cast<float>(clock_.bpm()), std::memory_order_relaxed);
  status_.clockPresent.store(clock_.present(), std::memory_order_relaxed);
  status_.running.store(clock_.running(), std::memory_order_relaxed);
  status_.bar.store(clock_.bar(), std::memory_order_relaxed);
  status_.beat.store(clock_.beat(), std::memory_order_relaxed);
}

void Module::renderEngines(std::size_t from, std::size_t to) noexcept {
  auto play = [&](int t) {
    if (Engine* e = engines_[static_cast<std::size_t>(t)]) e->render(trackLeft_[t] + from, trackRight_[t] + from, to - from);
    if (sounds_.blending(t)) sounds_.render(t, trackLeft_[t]+from, trackRight_[t]+from, to-from);
  };
  // A sliver between two notes isn't worth handing out.
  if (to - from >= 16)
    crew_.each(tracks_, play);
  else
    for (int t = 0; t < tracks_; ++t) play(t);
  // The sequencer adds clips to this slice after the instruments.
  if (offlineInput_ && offlineInput_->instrumentOnly) {
    const int t = offlineInput_->track;
    for (std::size_t i = from; i < to; ++i) {
      offlineInput_->stereo[2*i] = trackLeft_[t][i];
      offlineInput_->stereo[2*i+1] = trackRight_[t][i];
    }
  }
}

void Module::runInserts(int scope, float* l, float* r) noexcept {
  const auto si = static_cast<std::size_t>(scope);
  for (int slot = 0; slot < kInsertSlots; ++slot) {
    const auto k = static_cast<std::size_t>(slot);
    Effect* e = fx_[si][k];
    if (!e) continue;
    // A return's own effect is the return: it can't be bypassed.
    const bool fixed = isReturn(scope) && slot == 0;
    const float target = fixed || values_[si][insertOnRef(scope, slot).index] >= 0.5f ? 1.0f : 0.0f;
    float& m = fxMix_[si][k];
    if (m == 0 && target == 0) {
      status_.reduction[si][k].store(0, std::memory_order_relaxed);
      status_.dynamics[si][k].publish({});
      continue;  // bypassed: costs nothing
    }
    if (m == 0) e->reset();  // coming back in: no stale tail
    const int key=e->keyTrack();
    const bool external=key>=0 && key<kMaxTracks;
    const bool monitor=insertMonitor_.matches(scope,slot,e->type());
    auto* tap=monitor?insertMonitor_.before(l,r):nullptr;
    auto run=[&](float* left,float* right) {
      e->processKeyed(left,right,kBlockSize,external?keyLeft_[key]:nullptr,external?keyRight_[key]:nullptr,tap);
    };
    if (m == 1 && target == 1) {
      run(l,r);
    } else {
      // Switching in or out: crossfade over this block.
      float scratchLeft_[kBlockSize], scratchRight_[kBlockSize];
      std::memcpy(scratchLeft_, l, sizeof scratchLeft_);
      std::memcpy(scratchRight_, r, sizeof scratchRight_);
      run(scratchLeft_,scratchRight_);
      const float step = (target - m) / static_cast<float>(kBlockSize);
      for (std::size_t i = 0; i < kBlockSize; ++i) {
        const float w = m + step * static_cast<float>(i + 1);
        l[i] += (scratchLeft_[i] - l[i]) * w;
        r[i] += (scratchRight_[i] - r[i]) * w;
      }
      m = target;
    }
    if (monitor) insertMonitor_.after(l,r);
    if (e->type()>=EffectType::DynamicEq) status_.dynamics[si][k].publish(e->activity());
    status_.reduction[si][k].store(e->reduction(), std::memory_order_relaxed);
  }
}

namespace {
constexpr int kSleepAfter = 8;          // blocks of silence (about 10 ms)
constexpr float kSilence = 1e-7f;       // −140 dB
float blockPeak(const float* l, const float* r) {
  float p = 0;
  for (std::size_t i = 0; i < kBlockSize; ++i) p = std::max(p, std::max(std::fabs(l[i]), std::fabs(r[i])));
  return p;
}
}  // namespace

// True when the scope's EQ and inserts can be skipped for this block: nothing
// coming in, and what came out has died away. Anything arriving wakes it.
bool Module::asleep(int scope, const float* l, const float* r) noexcept {
  int& q = quiet_[static_cast<std::size_t>(scope)];
  if (blockPeak(l, r) > 0) {
    q = 0;
    return false;
  }
  int needed = kSleepAfter;
  for (int slot=0;slot<kInsertSlots;++slot) {
    const Effect* e=fx_[scope][slot];
    if (!e || (fxMix_[scope][slot]==0.f && values_[scope][insertOnRef(scope,slot).index]<.5f)) continue;
    if (e->type()==EffectType::Compressor && e->reduction()>.001f) return false;
    needed = std::max(needed, kSleepAfter + e->memoryBlocks());
  }
  return q >= needed;
}

// After processing: count a block that went out (near) silent.
void Module::settle(int scope, const float* l, const float* r) noexcept {
  int& q = quiet_[static_cast<std::size_t>(scope)];
  q = blockPeak(l, r) < kSilence ? std::min(q + 1, 1 << 20) : 0;
}

void Module::strip(int scope, float* l, float* r, float gainScale, float* outL, float* outR) noexcept {
  const auto si = static_cast<std::size_t>(scope);
  const auto& v = values_[si];
  StripState& s = strips_[si];
  const float gain = gainScale * faderGain(v[kFader]);
  const PanGains pan = panGains(v[kPan]);
  constexpr float kInvBlock = 1.0f / static_cast<float>(kBlockSize);
  const float targetL = gain * pan.left, targetR = gain * pan.right;
  const float stepL = (targetL - s.gainLeft) * kInvBlock, stepR = (targetR - s.gainRight) * kInvBlock;
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    l[i] *= s.gainLeft + stepL * static_cast<float>(i + 1);
    r[i] *= s.gainRight + stepR * static_cast<float>(i + 1);
    outL[i] += l[i];
    outR[i] += r[i];
  }
  s.gainLeft = targetL;
  s.gainRight = targetR;
}

void Module::copyStem(int scope, float* interleaved) const noexcept {
  if (scope < 0 || scope >= kScopeCount || scope == kMasterScope) return;
  const float* l = scope < kMaxTracks ? trackLeft_[scope] : isGroup(scope) ?
      routing_.input(scope-kFirstGroup).left.data() : busLeft_[scope-kDelayScope];
  const float* r = scope < kMaxTracks ? trackRight_[scope] : isGroup(scope) ?
      routing_.input(scope-kFirstGroup).right.data() : busRight_[scope-kDelayScope];
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    interleaved[2*i] = l[i];
    interleaved[2*i+1] = r[i];
  }
}

void Module::copyMixStem(int scope, float* interleaved) const noexcept {
  copyStem(scope, interleaved);
  if (scope >= 0 && scope < kMaxTracks) routing_.directOnly(scope, interleaved);
}

// One bad sample must not stay in a filter, delay or reverb and silence it for
// good: drop the block and start the scope's processing afresh.
void Module::heal(int scope, float* l, float* r) noexcept {
  float sum = 0;
  for (std::size_t i = 0; i < kBlockSize; ++i) sum += (l[i] + r[i]) * 0.f;
  if (sum == 0.f) return;
  std::memset(l, 0, kBlockSize * sizeof(float));
  std::memset(r, 0, kBlockSize * sizeof(float));
  eq_[scope].reset(EqSettings::fromParams(values_[scope].data()));
  stereo_[scope] = {};
  for (Effect* e : fx_[scope])
    if (e) e->reset();
  status_.healed.fetch_add(1, std::memory_order_relaxed);
}

void Module::mix() noexcept {
  insertMonitor_.begin();
  for (int t = 0; t < tracks_; ++t) heal(t, trackLeft_[t], trackRight_[t]);
  const auto source = spectrum_.request();
  auto inspect = [&](int scope, SpectrumPoint point, const float* l, const float* r) {
    if (source.matches(scope, point)) spectrum_.capture(source, l, r, values_[scope].data());
  };
  std::memset(left_, 0, sizeof left_);
  std::memset(right_, 0, sizeof right_);
  std::memset(busLeft_, 0, sizeof busLeft_);
  std::memset(busRight_, 0, sizeof busRight_);

  // Tempo for synced effects: the OXI's clock, or 120 BPM without one.
  const double bpm = seq_.tempo();
  eachScope([&](int scope) {
    for (Effect* e : fx_[scope])
      if (e) e->setTempo(bpm);
  });

  // Take the detector feeds before any track is processed. A later slot
  // can use a muted track or an earlier track without forming a feedback path.
  std::memcpy(keyLeft_, trackLeft_, static_cast<std::size_t>(tracks_) * sizeof keyLeft_[0]);
  std::memcpy(keyRight_, trackRight_, static_cast<std::size_t>(tracks_) * sizeof keyRight_[0]);
  for (int t = 0; t < tracks_; ++t)
    for (std::size_t i = 0; i < kBlockSize; ++i)
      keyPeaks_[t][i] = std::max(std::abs(trackLeft_[t][i]), std::abs(trackRight_[t][i]));
  auto studio = [&](int scope, float* l, float* r) {
    stereo_[scope].process(values_[scope].data(), l, r, keyPeaks_);
    status_.duck[scope].store(stereo_[scope].reduction(), std::memory_order_relaxed);
  };
  routing_.prepare(values_, tracks_);

  int voices = 0;
  constexpr float kInvBlock = 1.0f / static_cast<float>(kBlockSize);
  // Tracks and submixes share the same gain ramps and pre/post send
  // points. Sum each faded signal into its destination exactly once.
  auto faderAndSends = [&](int index, float* l, float* r, bool audible, bool allowSends) {
    const auto& v = values_[index];
    auto& s = strips_[index];
    const float gain = audible ? faderGain(v[kFader]) : 0.0f;
    const PanGains pan = panGains(v[kPan]);
    const float targetL = gain * pan.left, targetR = gain * pan.right;
    const float stepL = (targetL - s.gainLeft) * kInvBlock, stepR = (targetR - s.gainRight) * kInvBlock;
    const float sendA = allowSends ? faderGain(v[kSendA]) : 0.0f, sendB = allowSends ? faderGain(v[kSendB]) : 0.0f;
    const float stepA = (sendA - s.sendA) * kInvBlock, stepB = (sendB - s.sendB) * kInvBlock;
    const bool pre = v[kSendPre] >= 0.5f;
    const bool sends = sendA > 0 || sendB > 0 || s.sendA > 0 || s.sendB > 0;
    for (std::size_t i = 0; i < kBlockSize; ++i) {
      const float k = static_cast<float>(i + 1);
      const float dryL = l[i], dryR = r[i];
      l[i] *= s.gainLeft + stepL * k;
      r[i] *= s.gainRight + stepR * k;
      if (sends) {
        const float srcL = pre ? dryL : l[i], srcR = pre ? dryR : r[i];
        const float ga = s.sendA + stepA * k, gb = s.sendB + stepB * k;
        busLeft_[0][i] += srcL * ga;
        busRight_[0][i] += srcR * ga;
        busLeft_[1][i] += srcL * gb;
        busRight_[1][i] += srcR * gb;
      }
    }
    s.gainLeft = targetL;
    s.gainRight = targetR;
    s.sendA = sendA;
    s.sendB = sendB;
  };
  const bool recording = capturing();
  const auto inputFrames = input_.read(inputL_,inputR_);
  const uint32_t dropped = input_.dropped();
  if (recording && take_->source == RecSource::Input) {
    // Only missing frames inside the captured window affect a punch.
    if (take_->stream) {
      const auto start = takeStart_ + input_.delay();
      const auto begin = std::max(start, frames_);
      const auto end = std::min(takeEnd_ + input_.delay(), frames_ + static_cast<int64_t>(kBlockSize));
      if (end > begin)
        take_->inputGaps += static_cast<uint64_t>(std::max<int64_t>(0,end - std::max(begin,frames_ + static_cast<int64_t>(inputFrames)))) + (dropped-inputDropped_);
    } else {
      take_->inputGaps += (kBlockSize-inputFrames) + (dropped-inputDropped_);
    }
  }
  inputDropped_ = dropped;
  if (recording) {
    std::memset(recLeft_, 0, sizeof recLeft_);
    std::memset(recRight_, 0, sizeof recRight_);
  }
  for (int t = 0; t < tracks_; ++t) {
    const auto ti = static_cast<std::size_t>(t);
    float* l = trackLeft_[t];
    float* r = trackRight_[t];
    const bool rec = recording && take_->source == RecSource::Tracks && take_->tracks[ti];
    if (rec && take_->tap == RecTap::Pre)
      for (std::size_t i = 0; i < kBlockSize; ++i) {
        recLeft_[i] += l[i];
        recRight_[i] += r[i];
      }
  }
  // Each track's own EQ and inserts can run side by side: they read other
  // tracks only through the detector feeds copied above.
  crew_.each(tracks_, [&](int t) {
    float* l = trackLeft_[t];
    float* r = trackRight_[t];
    studio(t, l, r);
    const bool awake = !asleep(t, l, r);
    inspect(t, SpectrumPoint::BeforeEq, l, r);
    if (awake) eq_[t].process(l, r, kBlockSize, EqSettings::fromParams(values_[t].data()));
    inspect(t, SpectrumPoint::AfterEq, l, r);
    if (awake) {
      runInserts(t, l, r);
      heal(t, l, r);
      settle(t, l, r);
    }
  });
  // Summing is in track order, so the mix is the same bit for bit however the work was shared.
  for (int t = 0; t < tracks_; ++t) {
    const auto ti = static_cast<std::size_t>(t);
    const auto& v = values_[ti];
    StripState& s = strips_[ti];
    float* l = trackLeft_[t];
    float* r = trackRight_[t];
    const bool rec = recording && take_->source == RecSource::Tracks && take_->tracks[ti];

    if (rec && take_->tap == RecTap::Post) {
      // What the track sends to the master, but heard even when muted or soloed out.
      const PanGains rp = panGains(v[kPan]);
      const float g = faderGain(v[kFader]);
      float& gl = recGainLeft_[ti];
      float& gr = recGainRight_[ti];
      const float sl = (g * rp.left - gl) * kInvBlock, sr = (g * rp.right - gr) * kInvBlock;
      for (std::size_t i = 0; i < kBlockSize; ++i) {
        const float k = static_cast<float>(i + 1);
        recLeft_[i] += l[i] * (gl + sl * k);
        recRight_[i] += r[i] * (gr + sr * k);
      }
      gl = g * rp.left;
      gr = g * rp.right;
    }

    const auto& route = routing_.track(t);
    status_.outputs[ti].store(route.to, std::memory_order_relaxed);
    faderAndSends(t, l, r, route.audible, route.sends);
    routing_.sum(t, l, r, left_, right_);
    inspect(t, SpectrumPoint::Output, l, r);
    meter(l, r, kBlockSize, s.peakLeft, s.peakRight, s.msLeft, s.msRight, status_.track[ti]);

    auto* voice = sounds_.engine(t);
    if (!voice) voice = engines_[ti];
    const int tv = voice ? voice->voiceCount() : 0;
    status_.trackVoices[ti].store(tv, std::memory_order_relaxed);
    voices += tv;
  }
  status_.voices.store(voices, std::memory_order_relaxed);

  // Groups process the summed post-fader signals before the two shared
  // returns. Their EQ, inserts and dynamics match a regular track.
  for (int g = 0; g < kGroupCount; ++g) {
    const int scope = kFirstGroup + g;
    auto& input = routing_.input(g);
    float* l = input.left.data();
    float* r = input.right.data();
    studio(scope, l, r);
    const bool active = !asleep(scope, l, r);
    inspect(scope, SpectrumPoint::BeforeEq, l, r);
    if (active) eq_[scope].process(l, r, kBlockSize, EqSettings::fromParams(values_[scope].data()));
    inspect(scope, SpectrumPoint::AfterEq, l, r);
    if (active) {
      runInserts(scope, l, r);
      heal(scope, l, r);
      settle(scope, l, r);
    }
    const bool audible = routing_.audible(g);
    faderAndSends(scope, l, r, audible, audible);
    for (std::size_t i = 0; i < kBlockSize; ++i) {
      left_[i] += l[i];
      right_[i] += r[i];
    }
    inspect(scope, SpectrumPoint::Output, l, r);
    auto& stripState = strips_[scope];
    meter(l, r, kBlockSize, stripState.peakLeft, stripState.peakRight, stripState.msLeft, stripState.msRight,
          status_.groups[g]);
  }

  // The returns. Solo doesn't silence them (they're solo-safe); mute does.
  // The delay return can feed the reverb (its Send B, after its fader).
  for (int bus = 0; bus < 2; ++bus) {
    const int scope = bus == 0 ? kDelayScope : kReverbScope;
    const auto si = static_cast<std::size_t>(scope);
    float* l = busLeft_[bus];
    float* r = busRight_[bus];
    const bool awake = !asleep(scope, l, r);
    if (awake) runInserts(scope, l, r);
    inspect(scope, SpectrumPoint::BeforeEq, l, r);
    if (awake) eq_[si].process(l, r, kBlockSize, EqSettings::fromParams(values_[si].data()));
    inspect(scope, SpectrumPoint::AfterEq, l, r);
    if (awake) {
      heal(scope, l, r);
      settle(scope, l, r);
    }
    studio(scope, l, r);
    StripState& s = strips_[si];
    strip(scope, l, r, values_[si][kMute] >= 0.5f ? 0.0f : 1.0f, left_, right_);
    inspect(scope, SpectrumPoint::Output, l, r);
    if (bus == 0) {
      const float sendB = values_[si][kMute] >= 0.5f ? 0.0f : faderGain(values_[si][kSendB]);
      const float step = (sendB - s.sendB) * kInvBlock;
      for (std::size_t i = 0; i < kBlockSize; ++i) {
        const float g = s.sendB + step * static_cast<float>(i + 1);
        busLeft_[1][i] += l[i] * g;
        busRight_[1][i] += r[i] * g;
      }
      s.sendB = sendB;
    }
    meter(l, r, kBlockSize, s.peakLeft, s.peakRight, s.msLeft, s.msRight, status_.returns[static_cast<std::size_t>(bus)]);
  }

  studio(kMasterScope, left_, right_);
  // Master: EQ → inserts (the glue compressor) → fader → limiter.
  const bool awake = !asleep(kMasterScope, left_, right_);
  inspect(kMasterScope, SpectrumPoint::BeforeEq, left_, right_);
  if (awake)
    eq_[kMasterScope].process(left_, right_, kBlockSize, EqSettings::fromParams(values_[kMasterScope].data()));
  inspect(kMasterScope, SpectrumPoint::AfterEq, left_, right_);
  if (awake) {
    runInserts(kMasterScope, left_, right_);
    heal(kMasterScope, left_, right_);
    settle(kMasterScope, left_, right_);
  }
  // The browser's preview isn't part of a recording of the master: it waits.
  if (!(recording && take_->source == RecSource::Master)) renderPreview();
  const float mg = faderGain(values_[kMasterScope][kFader]);
  const float step = (mg - master_.gainLeft) * kInvBlock;
  limiter_.configure(values_[kMasterScope][kLimitCeiling], values_[kMasterScope][kLimitRelease]);
  const float ceiling = limiter_.ceiling();
  bool clipped = false;
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    const float g = master_.gainLeft + step * static_cast<float>(i + 1);
    float& l = left_[i];
    float& r = right_[i];
    l *= g;
    r *= g;
    if (!std::isfinite(l)) l = 0;  // never let a NaN reach the limiter or the speakers
    if (!std::isfinite(r)) r = 0;
    if (std::fabs(l) > ceiling || std::fabs(r) > ceiling) clipped = true;
  }
  master_.gainLeft = master_.gainRight = mg;
  limiter_.process(left_, right_, kBlockSize);
  inspect(kMasterScope, SpectrumPoint::Output, left_, right_);
  for (std::size_t i = 0; i < kBlockSize; ++i) programme_.push(left_[i], right_[i]);
  programme_.publish(status_.programme);
  status_.limiter.store(limiter_.reduction(), std::memory_order_relaxed);
  status_.limiterPeak.store(limiter_.peakReduction(), std::memory_order_relaxed);
  status_.limiterPeakOffset.store(limiter_.peakOffset(), std::memory_order_relaxed);
  if (clipped) status_.clippedBlocks.fetch_add(1, std::memory_order_relaxed);
  meter(left_, right_, kBlockSize, master_.peakLeft, master_.peakRight, master_.msLeft, master_.msRight,
        status_.master);

  if (recording) {
    // The master comes out of the limiter 1 ms late: read it that much later, so
    // a take of the master lines up with the bar exactly as a take of tracks does.
    if (take_->source == RecSource::Master) captureTake(left_, right_, Limiter::kLookahead);
    else if (take_->source == RecSource::Input) captureTake(inputL_, inputR_, input_.delay());
    else captureTake(recLeft_, recRight_, 0);
  }
  insertMonitor_.listen(left_,right_);
}

// ---------------------------------------------------------------------------
// recording (DECISIONS D-51)

namespace {
// A synced take records this far past its last downbeat, so the control thread
// can trim to the length the clock measured over the whole take.
constexpr int64_t kTakeTail = 2048;
}  // namespace

void Module::startTake(Take* t) noexcept {
  if (take_) endTake(Take::State::Cancelled);
  take_ = t;
  takeEnd_ = -1;
  takeTicks_ = 0;
  recGainLeft_.fill(0);
  recGainRight_.fill(0);
  for (int tr = 0; tr < tracks_; ++tr) {
    // Start the post-fx tap at the track's gain, not ramping up from zero.
    const auto& v = values_[static_cast<std::size_t>(tr)];
    const PanGains p = panGains(v[kPan]);
    recGainLeft_[static_cast<std::size_t>(tr)] = faderGain(v[kFader]) * p.left;
    recGainRight_[static_cast<std::size_t>(tr)] = faderGain(v[kFader]) * p.right;
  }
  t->frames.store(0, std::memory_order_relaxed);
  t->tickCount.store(0, std::memory_order_relaxed);
  t->cutShort = false;
  if (t->passFrames > 0 || t->stream) {
    takeStart_ = frames_ + seq_.countFrames() + (t->stream ? t->leadFrames : t->leadCycles * t->passFrames);
    takeEnd_ = takeStart_ + t->capacity;
    t->startFrame = takeStart_;
    t->trackerClock = true;
    t->state.store(Take::State::Recording, std::memory_order_release);
    return;
  }
  if (seq_.playing() || (clock_.present() && clock_.bpm() > 0) || t->bpm <= 0) t->bpm = seq_.tempo();
  t->bpm = std::clamp(t->bpm, 20., 400.);
  if (t->synced) {
    // Bars it may run to; a free synced take stops on the downbeat after "stop".
    const int room = static_cast<int>(std::max<std::size_t>(t->ticks.size(), 1) - 1) / t->ticksPerBar();
    t->targetBars.store(t->bars > 0 ? std::min(t->bars, room) : room, std::memory_order_relaxed);
    t->state.store(Take::State::Armed, std::memory_order_release);
    return;
  }
  // Now: from this block. A length in bars is counted at the current tempo.
  takeStart_ = frames_;
  t->startFrame = frames_;
  t->startBar = 0;
  t->targetBars.store(t->bars, std::memory_order_relaxed);
  if (t->bars > 0) takeEnd_ = frames_ + std::llround(t->bars * t->beatsPerBar * 60.0 / t->bpm * kSampleRate);
  t->state.store(Take::State::Recording, std::memory_order_release);
}

void Module::downbeat(int bar) noexcept {
  for (int t = 0; t < tracks_; ++t)
    mod_[static_cast<std::size_t>(t)].downbeat(&values_[static_cast<std::size_t>(t)][kModBase], bar, seq_.beatsPerBar());
}

void Module::takeTick(int64_t frame, int64_t tick, bool tracker, double bpm) noexcept {
  Take* t = take_;
  if (!t || !t->synced) return;
  const Take::State st = t->state.load(std::memory_order_relaxed);
  if (st == Take::State::Armed) {
    if (tick % t->ticksPerBar() != 0 || (!tracker && seq_.internal())) return;
    t->trackerClock = tracker;
    takeStart_ = frame;
    takeTicks_ = 0;
    t->startFrame = frame;
    t->startBar = static_cast<int>(tick / t->ticksPerBar());
    if (bpm > 0) t->bpm = std::clamp(bpm, 20., 400.);
    if (!t->ticks.empty()) t->ticks[0] = 0;
    t->tickCount.store(1, std::memory_order_relaxed);
    t->state.store(Take::State::Recording, std::memory_order_release);
    return;
  }
  if (st != Take::State::Recording || takeEnd_ >= 0 || tracker != t->trackerClock) return;
  ++takeTicks_;
  if (static_cast<std::size_t>(takeTicks_) < t->ticks.size()) {
    t->ticks[static_cast<std::size_t>(takeTicks_)] = frame - takeStart_;
    t->tickCount.store(takeTicks_ + 1, std::memory_order_release);
  }
  if (takeTicks_ >= t->targetBars.load(std::memory_order_relaxed) * t->ticksPerBar()) takeEnd_ = frame + kTakeTail;
}

// The transport stopped or the clock went away: a synced take keeps the whole
// bars it has (the control thread drops it if there are none).
void Module::takeClockStopped(bool tracker, int64_t frame) noexcept {
  if (tracker && take_ && take_->stream) {
    if (frame < takeEnd_) {
      takeEnd_ = std::max(frame, frames_);
      take_->cutShort = true;
    }
    return;
  }
  if (tracker && take_ && take_->passFrames > 0) {
    if (frame < takeEnd_) {
      // A hard stop keeps only completed cycles. Let late input and the
      // master's lookahead drain for any still-unwritten boundary samples.
      const auto n = std::max<int64_t>(0, frame - takeStart_) / take_->passFrames;
      takeEnd_ = n > 0 ? takeStart_ + n * take_->passFrames : frame;
      take_->passCount.store(static_cast<int>(n), std::memory_order_relaxed);
      take_->cutShort = true;
    }
    return;
  }
  if (!take_ || !take_->synced || take_->trackerClock != tracker) return;
  const Take::State st = take_->state.load(std::memory_order_relaxed);
  if (st != Take::State::Recording || takeEnd_ >= 0) return;
  take_->targetBars.store(takeTicks_ / take_->ticksPerBar(), std::memory_order_relaxed);
  take_->cutShort = true;
  takeEnd_ = std::max(frame, frames_);  // the capture ends it
}

void Module::captureTake(const float* l, const float* r, int64_t delay) noexcept {
  Take* t = take_;
  const int64_t blockEnd = frames_ + static_cast<int64_t>(kBlockSize);
  const int64_t start = takeStart_ + delay, end = takeEnd_ >= 0 ? takeEnd_ + delay : -1;
  const int64_t from = std::max(start, frames_);
  int64_t to = end >= 0 ? std::min(end, blockEnd) : blockEnd;
  bool full = false;
  if (to - start > t->capacity) {
    to = start + t->capacity;
    full = true;
  }
  if (t->stream) {
    if (to > from && !t->stream->push(l + (from - frames_), r + (from - frames_), static_cast<std::size_t>(to - from))) {
      t->diskOverrun = true;
      t->cutShort = true;
      endTake(Take::State::Done);
      seq_.stop();
      return;
    }
  } else for (int64_t f = from; f < to; ++f) {
    const auto i = static_cast<std::size_t>(f - start);
    const auto k = static_cast<std::size_t>(f - frames_);
    t->left[i] = l[k];
    t->right[i] = r[k];
  }
  if (to > from) t->frames.store(to - start, std::memory_order_release);
  if (full && end < 0) t->cutShort = true;
  if (full || (end >= 0 && blockEnd >= end)) endTake(Take::State::Done);
}

void Module::endTake(Take::State state) noexcept {
  Take* t = std::exchange(take_, nullptr);
  if (!t) return;
  takeEnd_ = -1;
  t->state.store(state, std::memory_order_release);
  Notification n{Notification::Type::TakeDone};
  n.take = t;
  notify(n);
}

void Module::renderPreview() noexcept {
  constexpr float kFadeStep = 1.0f / 240.0f;  // 5 ms
  bool any = false;
  for (PreviewVoice& p : preview_) {
    if (!p.sample) continue;
    const Sample& s = *p.sample;
    const float* l = s.channel(0);
    const float* r = s.channel(s.channels > 1 ? 1 : 0);
    std::size_t i = 0;
    for (; i < kBlockSize && p.pos < s.frames; ++i, ++p.pos) {
      if (p.fading) p.fade = std::max(0.0f, p.fade - kFadeStep);
      left_[i] += l[p.pos] * p.gain * p.fade;
      right_[i] += r[p.pos] * p.gain * p.fade;
    }
    if (p.pos >= s.frames || (p.fading && p.fade <= 0)) {
      releaseSample(p.sample);
      p = {};
    } else {
      any = true;
    }
  }
  status_.previewing.store(any, std::memory_order_relaxed);
}

void Module::dispatch(const MidiMessage& m, int64_t frame) noexcept {
  midiOut_.at(frame);
  status_.midiReceived.fetch_add(1, std::memory_order_relaxed);

  switch (m.status) {
    case 0xF8: {
      const auto tick = clock_.ticks();
      if (clock_.tick(frame) && clock_.running()) {
        seq_.clockTick(frame, tick);
        takeTick(frame, tick, false, clock_.bpm());
        if (const int bar = seq_.beatsPerBar() * 24; tick % bar == 0 && !seq_.internal()) downbeat(static_cast<int>(tick / bar));
      }
      return;
    }
    case 0xFA: clock_.start(frame); seq_.clockRun(); return;
    case 0xFB: clock_.cont(frame); seq_.clockRun(); return;
    case 0xFC:
      clock_.stop(frame);
      seq_.clockStop();
      takeClockStopped(false, frame);
      return;
    case 0xF2: clock_.songPosition(m.data1 | (m.data2 << 7)); return;
    default: break;
  }
  status_.lastMidi.store(m.status | (m.data1 << 8) | (m.data2 << 16), std::memory_order_relaxed);
  if (m.status < 0x80 || m.status >= 0xF0 || m.data1 > 127 || m.data2 > 127) return;

  seq_.capture(m, frame);
  if (m.type()==0x80 || m.type()==0x90) padKey(m);
  if (seq_.consumes(m)) return;
  const uint8_t type = m.type();
  const uint8_t ch = m.channel();

  if (type == 0xB0) {
    if (learn_) {
      notify({Notification::Type::CcLearned, nullptr, ch, m.data1, *learn_});
      learn_.reset();
      status_.learning.store(false, std::memory_order_relaxed);
      return;
    }
    bool mapped = false;
    for (const CcMapping& map : ccMap_) {
      if (!map.used || map.cc != m.data1 || (map.channel != kAnyChannel && map.channel != ch)) continue;
      if (const ParamInfo* pi = info(map.target)) {
        const float n = map.lo + (map.hi - map.lo) * (static_cast<float>(m.data2) / 127.0f);
        const float value = (pi->curve == Curve::Toggle) ? (m.data2 >= 64 ? 1.0f : 0.0f) : fromNormalized(*pi, n);
        if (!seq_.writeControl(m, frame, map.target, value)) applyParam(map.target, value);
        mapped = true;
      }
    }
    if (mapped && m.data1 != kCcAllNotesOff) return;
  }

  for (int t = 0; t < tracks_; ++t) {
    const auto ti = static_cast<std::size_t>(t);
    if (channels_[ti]!=ch) continue;
    if (const auto input = expressionEvent(m)) {
      midiOut_.controller(t,m);
      const auto ref = expressionRef(t, input->param);
      const float value = static_cast<float>(input->value);
      if (seq_.playing() && seq_.writeControl(m, frame, ref, value)) continue;
      // A new gesture can be heard immediately even during automation.
      // The lane takes control again after a short touch interval.
      expression_[ti][input->param] = {input->value, frame + kSampleRate / 10, seq_.status().run.load()};
      applyEffective(ref, value);
      continue;
    }
    if (t==pads_.track && type==0xB0 && m.data1==64) {
      padPedal(m.data2>=64);
      continue;
    }
    if (t==pads_.track && type==0xB0 && (m.data1==120 || m.data1==kCcAllNotesOff)) releasePads();
    dispatchTrack(t, m, Source::Controller);
  }
}

void Module::dispatchTrack(int t, const MidiMessage& m, Source source) noexcept {
  // External tracks work without allocating a local synth.
  if (midiOut_.active()) midiOut_.dispatch(t,m,source);
  const auto ti = static_cast<std::size_t>(t);
  Engine* e = engines_[ti];
  Engine* extra = sounds_.engine(t);
  if (!e) {
    e = extra;
    extra = nullptr;
  }
  if (!e || m.data1>127 || m.data2>127) return;
  const uint8_t type = m.type();
  if (type==0x90 || type==0x80) {
    const auto bit=static_cast<uint8_t>(source);
    auto& owners=gateSources_[ti][m.data1];
    if (type==0x90 && m.data2) {
      gateVelocity_[ti][m.data1] = m.data2;
      if (sounds_.track() == t) sounds_.cancelStrike(m.data1);
      if (owners && (owners!=bit || source==Source::Audition)) {
        mod_[ti].noteOff(m.data1);
        e->noteOff(m.data1);
        if (extra) extra->noteOff(m.data1);
      }
      owners |= bit;
    } else {
      if (!(owners & bit)) return;
      owners &= static_cast<uint8_t>(~bit);
      if (owners) return;
      if (!sustained_[ti]) gateVelocity_[ti][m.data1] = 0;
    }
  } else if (type==0xb0) {
    if (m.data1==64 || m.data1==121 || m.data1==120 || m.data1==kCcAllNotesOff) {
      sustained_[ti]=m.data1==64 && m.data2>=64;
      if (!sustained_[ti])
        for (int n=0;n<128;++n)
          if (!gateSources_[ti][n]) gateVelocity_[ti][n]=0;
    }
    if (m.data1==120 || m.data1==kCcAllNotesOff) {
      for (uint8_t n=0;n<128;++n) {
        if (gateSources_[ti][n]) {
          mod_[ti].noteOff(n);
          e->noteOff(n);
          if (extra) extra->noteOff(n);
        }
      }
      gateSources_[ti].fill(0);
      gateVelocity_[ti].fill(0);
    }
  }
  // The track's modulation hears its notes and controllers first, so a note
  // starts with its envelope's value already on the targets.
  TrackModulation& md = mod_[ti];
  if (type == 0x90 && m.data2 > 0) {
    md.noteOn(&values_[ti][kModBase], m.data1, m.data2);
    modulate(t);
  } else if (type == 0x80 || type == 0x90) {
    md.noteOff(m.data1);
  } else if (type == 0xB0 && m.data1 == 1) {
    md.modWheel(m.data2);
  } else if (type == 0xD0) {
    md.aftertouch(m.data1);
  }
  switch (type) {
    case 0x90:
      if (m.data2 > 0) {
        e->noteOn(m.data1, m.data2);
        if (extra) extra->noteOn(m.data1, m.data2);
        status_.trackNotes[ti].fetch_add(1, std::memory_order_relaxed);
        if (e->type() == EngineType::Drum)
          for (uint16_t pads = static_cast<DrumEngine*>(e)->padsForNote(m.data1 & 127); pads;) {
            const int pad = __builtin_ctz(pads);
            pads &= static_cast<uint16_t>(pads - 1);
            status_.padHits[ti][static_cast<std::size_t>(pad)].fetch_add(1, std::memory_order_relaxed);
          }
      } else {
        e->noteOff(m.data1);
        if (extra) extra->noteOff(m.data1);
      }
      break;
    case 0x80:
      e->noteOff(m.data1);
      if (extra) extra->noteOff(m.data1);
      break;
    case 0xB0:
      e->controlChange(m.data1, m.data2);
      if (extra) extra->controlChange(m.data1, m.data2);
      break;
    case 0xE0:
      e->pitchBend(((m.data2 << 7) | m.data1) - 8192);
      if (extra) extra->pitchBend(((m.data2 << 7) | m.data1) - 8192);
      break;
    case 0xC0:
      if (sounds_.track() != t && programs_ && m.data1 < programs_->count && e->type() == EngineType::Fm) {
        static_cast<FmEngine*>(e)->loadVoice(programs_->voices[m.data1]);
        Notification n{Notification::Type::ProgramChanged};
        n.track = static_cast<uint16_t>(t);
        n.program = m.data1;
        notify(n);
      }
      break;
    default: break;
  }
}

const ParamInfo* Module::info(ParamRef ref) const noexcept {
  if (ref.scope >= ParamStore::kScopes) return nullptr;
  if (ref.isInsert()) {
    if (ref.slotIndex() == 0) return &insertOnInfo();
    const Effect* e = fx_[ref.scope][static_cast<std::size_t>(ref.slot())];
    if (!e) return nullptr;
    const auto table = effectParams(e->type());
    const std::size_t i = static_cast<std::size_t>(ref.slotIndex() - 1);
    return i < table.size() ? &table[i] : nullptr;
  }
  if (ref.isMod()) {
    const std::size_t i = ref.index - kModBase;
    return ref.scope < kMaxTracks && i < static_cast<std::size_t>(kModParamCount) ? &modParams()[i] : nullptr;
  }
  if (ref.index == kOutput && ref.scope >= kMaxTracks) return nullptr;
  if (ref.index >= kLimitCeiling && ref.index < kMixerParamCount && ref.scope != kMasterScope) return nullptr;
  if (!ref.isEngine()) return ref.index < kMixerParamCount ? &mixerParams()[ref.index] : nullptr;
  if (ref.scope >= kMaxTracks) return nullptr;
  const Engine* e = engines_[ref.scope];
  if (!e) return nullptr;
  const auto table = engineParams(e->type());
  const std::size_t i = ref.index - kEngineParamBase;
  return i < table.size() ? &table[i] : nullptr;
}

void Module::applyParam(ParamRef ref, float value) noexcept {
  const ParamInfo* pi = info(ref);
  if (!pi) return;
  value = clampValue(*pi, value);
  if (ref.isExpression()) expression_[ref.scope][ref.index - kExpressionBase] = {};
  store_.publish(ref, value);
  applyEffective(ref, seq_.base(ref));
  // A value modulation is moving: modulate from its new setting now, not a block later.
  if (ref.scope < kMaxTracks)
    for (int16_t was : modApplied_[ref.scope])
      if (was == ref.index) {
        modulate(ref.scope);
        break;
      }
}

float Module::liveValue(ParamRef ref) const noexcept {
  if (ref.isExpression()) {
    const auto& live = expression_[ref.scope][ref.index - kExpressionBase];
    if (live.value) return static_cast<float>(*live.value);
  }
  const float value = store_.get(ref);
  const auto* preview = audition_.current();
  if (preview && ref.index < kEngineParamBase) {
    const float target = preview->targets[ref.scope][ref.index];
    if (std::isfinite(target))
      if (const auto* pi = info(ref)) return mixValue(*pi, value, target, preview->amount);
  }
  return value;
}

void Module::auditionSound(SoundPreview* next) noexcept {
  if (next && !next->synth) {
    sounds_.select(next);  // A local hit on the current audition instrument.
    return;
  }
  const int previous = sounds_.track();
  sounds_.select(next);
  const int current = sounds_.track();
  if (previous >= 0 && previous != current && !engines_[previous]) {
    gateSources_[previous].fill(0);
    gateVelocity_[previous].fill(0);
    sustained_[previous] = false;
    mod_[previous].reset();
  }
  if (current >= 0)
    sounds_.start(gateSources_[current], gateVelocity_[current], sustained_[current],
                  static_cast<int>(values_[current][kExpressionBase+kMidiBend]),
                  static_cast<int>(values_[current][kExpressionBase+kMidiWheel]));
}

void Module::auditionMix(MixPreview* next) noexcept {
  auto* old = audition_.exchange(next);
  for (uint16_t scope = 0; scope < kScopeCount; ++scope) {
    for (uint16_t k = 0; k < kEngineParamBase; ++k) {
      if ((!old || !std::isfinite(old->targets[scope][k])) &&
          (!next || !std::isfinite(next->targets[scope][k])))
        continue;
      ParamRef ref{scope, k};
      if (!info(ref)) continue;
      const float desired = seq_.base(ref);
      if (values_[scope][k] != desired) applyEffective(ref, desired);
    }
  }
  audition_.retire(old);
}

void Module::applyEffective(ParamRef ref, float value) noexcept {
  if (ref.isExpression()) {
    auto& before = values_[ref.scope][ref.index];
    const float next = std::round(value);
    if (before == next) return;
    before = next;
    dispatchTrack(ref.scope, expressionMessage(ref.index - kExpressionBase, channels_[ref.scope], next));
    return;
  }
  auto& current = values_[ref.scope][ref.index];
  if (current == value) return;  // a held lane repeats itself every block
  current = value;
  if (ref.isEngine()) {
    if (Engine* e = engines_[ref.scope]) e->setParam(ref.index - kEngineParamBase, value);
  } else if (ref.isInsert() && ref.slotIndex() > 0) {
    if (Effect* e = fx_[ref.scope][static_cast<std::size_t>(ref.slot())]) e->setParam(ref.slotIndex() - 1, value);
  }
}

void Module::resetExpression(int track) noexcept {
  expression_[track] = {};
  for (int p = 0; p < kExpressionCount; ++p) {
    const auto ref = expressionRef(track, p);
    const float value = std::round(seq_.base(ref));
    // A new engine needs the active value even when it matches the old one.
    values_[track][ref.index] = value;
    dispatchTrack(track, expressionMessage(p, channels_[track], value));
  }
}

// Each route adds depth × source to its target's value, in the target's own
// 0…1 range, over the value set (which stays in the ParamStore: what's
// saved, undone and shown). Routes onto one target add up. A target no route
// moves any more goes back to the value set.
void Module::modulate(int t) noexcept {
  const auto ti = static_cast<std::size_t>(t);
  const auto& v = values_[ti];
  std::array<int16_t, kModRoutes> targets{};
  std::array<float, kModRoutes> offsets{};
  int n = 0;
  for (int r = 0; r < kModRoutes; ++r) {
    const int target = modTarget_[ti][static_cast<std::size_t>(r)];
    const ParamRef src = routeRef(t, r, kRouteSource), dep = routeRef(t, r, kRouteDepth);
    const int source = static_cast<int>(std::lround(v[src.index]));
    const float depth = v[dep.index];
    status_.modLive[ti][static_cast<std::size_t>(r)].store(-1.0f, std::memory_order_relaxed);
    if (target < 0 || source == kSrcNone || depth == 0.0f) continue;
    int k = 0;
    while (k < n && targets[static_cast<std::size_t>(k)] != target) ++k;
    if (k == n) {
      targets[static_cast<std::size_t>(n)] = static_cast<int16_t>(target);
      offsets[static_cast<std::size_t>(n)] = 0;
      ++n;
    }
    offsets[static_cast<std::size_t>(k)] += depth * mod_[ti].source(source);
  }
  // Put back what isn't moved any more.
  for (int16_t& was : modApplied_[ti]) {
    if (was < 0) continue;
    bool still = false;
    for (int k = 0; k < n; ++k) still |= targets[static_cast<std::size_t>(k)] == was;
    if (!still) {
      const ParamRef ref{static_cast<uint16_t>(t), static_cast<uint16_t>(was)};
      if (info(ref)) applyEffective(ref, seq_.base(ref));
      was = -1;
    }
  }
  for (int k = 0; k < n; ++k) {
    const ParamRef ref{static_cast<uint16_t>(t), static_cast<uint16_t>(targets[static_cast<std::size_t>(k)])};
    const ParamInfo* pi = info(ref);
    if (!pi || pi->curve == Curve::Toggle || pi->curve == Curve::Choice || ref.isMod()) continue;
    const float norm = std::clamp(toNormalized(*pi, seq_.base(ref)) + offsets[static_cast<std::size_t>(k)], 0.0f, 1.0f);
    applyEffective(ref, fromNormalized(*pi, norm));
    for (int r = 0; r < kModRoutes; ++r)
      if (modTarget_[ti][static_cast<std::size_t>(r)] == targets[static_cast<std::size_t>(k)])
        status_.modLive[ti][static_cast<std::size_t>(r)].store(norm, std::memory_order_relaxed);
    bool known = false;
    for (int16_t was : modApplied_[ti]) known |= was == targets[static_cast<std::size_t>(k)];
    if (!known)
      for (int16_t& slot : modApplied_[ti])
        if (slot < 0) {
          slot = targets[static_cast<std::size_t>(k)];
          break;
        }
  }
}

void Module::handleCommand(const Command& c) noexcept {
  if (c.track >= kMaxTracks) {  // nothing a well-behaved caller sends; give back what it carries
    if (c.type == Command::Type::SetEngine && c.engine) notify({Notification::Type::EngineRetired, c.engine, 0, 0, {}});
    return;
  }
  const auto track = static_cast<std::size_t>(c.track);
  switch (c.type) {
    case Command::Type::SetTracks: tracks_ = std::clamp(c.slot, 1, kMaxTracks); break;
    case Command::Type::MidiRouting: {
      midiOut_.configure(*c.midiRouting);
      Notification n{Notification::Type::RoutingRetired};
      n.midiRouting = c.midiRouting;
      notify(n);
      break;
    }
    case Command::Type::Midi:
      dispatch(c.midi, frames_);
      break;
    case Command::Type::ResetMeter: programme_.reset(); break;
    case Command::Type::SetTimeline:
      if (take_ && (take_->passFrames > 0 || take_->stream) && frames_ < takeEnd_) seq_.stop();
      seq_.publish(c.timeline);
      break;
    case Command::Type::MixPreview: auditionMix(c.mix); break;
    case Command::Type::SoundPreview: auditionSound(c.sound); break;
    case Command::Type::FollowClock:
      if (take_ && (take_->passFrames > 0 || take_->stream) && frames_ < takeEnd_ && c.value > 0) seq_.stop();
      seq_.followClock(c.value > 0);
      break;
    case Command::Type::Play: seq_.start(c.play); break;
    case Command::Type::Stop: seq_.stop(); beatGuide_.clear(); break;
    case Command::Type::Capture:
      releasePads();
      pads_.track = -1;
      seq_.setCapture(c.token, c.slot, c.automation);
      break;
    case Command::Type::SetChordPads: setChordPads(c); break;
    case Command::Type::TrackMidi: dispatchTrack(static_cast<int>(track), c.midi, Source::Audition); break;
    case Command::Type::Panic:
      seq_.stop();
      beatGuide_.clear();
      midiOut_.panic();
      releasePads();
      for (auto& mod:mod_) mod.reset();
      gateSources_.fill({});
      gateVelocity_.fill({});
      sustained_.fill(false);
      sounds_.panic();
      for (Engine* e : engines_)
        if (e) e->allNotesOff();
      for (int t = 0; t < tracks_; ++t) resetExpression(t);
      for (PreviewVoice& p : preview_) {
        releaseSample(p.sample);
        p = {};
      }
      // Silence means the tails too.
      for (auto& scope : fx_)
        for (Effect* e : scope)
          if (e) e->reset();
      stereo_.fill({});
      routing_.reset();
      limiter_.reset();
      break;
    case Command::Type::LoadVoice:
      if (Engine* e = engines_[track]; e && e->type() == EngineType::Fm) static_cast<FmEngine*>(e)->loadVoice(c.voice);
      break;
    case Command::Type::SetParam:
      applyParam(c.param, c.value);
      break;
    case Command::Type::SetEngine: {
      if (sounds_.track() == static_cast<int>(track)) auditionSound(nullptr);
      seq_.invalidateDevice(static_cast<int>(track), kEngineParamBase, kMaxEngineParams);
      if (pads_.track==static_cast<int>(track)) releasePads();
      Engine* old = engines_[track];
      engines_[track] = c.engine;
      if (c.engine) c.engine->seed(static_cast<uint32_t>(track));
      gateSources_[track].fill(0);
      gateVelocity_[track].fill(0);
      sustained_[track]=false;
      status_.trackEngine[track].store(static_cast<uint8_t>(c.engine ? c.engine->type() : EngineType::None),
                                       std::memory_order_relaxed);
      // A new engine starts at its defaults; the control thread follows up
      // with SetParam for any saved values.
      if (c.engine) {
        const auto table = engineParams(c.engine->type());
        for (std::size_t i = 0; i < table.size(); ++i) {
          const ParamRef ref{static_cast<uint16_t>(track), static_cast<uint16_t>(kEngineParamBase + i)};
          values_[track][ref.index] = table[i].def;
          store_.publish(ref, table[i].def);
        }
      }
      resetExpression(static_cast<int>(track));
      if (old) notify({Notification::Type::EngineRetired, old, 0, 0, {}});
      break;
    }
    case Command::Type::SetChannel: {
      const int next=std::clamp(static_cast<int>(c.value), -1, 15);
      if(channels_[track]!=next && pads_.track==static_cast<int>(track)){
        releasePads();
        pads_.track=-1;
      }
      if (channels_[track]!=next && (engines_[track] || sounds_.engine(static_cast<int>(track)))) {
        if (sustained_[track]) dispatchTrack(static_cast<int>(track),{0xb0,64,0},Source::Controller);
        for (uint8_t n=0;n<128;++n)
          if (gateSources_[track][n] & static_cast<uint8_t>(Source::Controller))
            dispatchTrack(static_cast<int>(track),{0x80,n,0},Source::Controller);
      }
      if (channels_[track] != next) {
        if(midiOut_.active())midiOut_.release(static_cast<int>(track),static_cast<uint8_t>(Source::Controller));
        channels_[track] = next;
        resetExpression(static_cast<int>(track));
      }
      break;
    }
    case Command::Type::SetCcMapping:
      if (c.slot >= 0 && c.slot < kMaxCcMappings) ccMap_[static_cast<std::size_t>(c.slot)] = c.mapping;
      break;
    case Command::Type::LearnCc:
      learn_ = c.param;
      status_.learning.store(true, std::memory_order_relaxed);
      break;
    case Command::Type::CancelLearn:
      learn_.reset();
      status_.learning.store(false, std::memory_order_relaxed);
      break;
    case Command::Type::SetTiming:
      timing_ = c.value >= 0.5f ? MidiTiming::Immediate : MidiTiming::Tight;
      break;
    case Command::Type::SetSample:
      if (Engine* e = engines_[track]; e && (e->type() == EngineType::Drum || e->type() == EngineType::Sampler)) {
        e->setZoneRoot(c.slot, static_cast<int>(c.value) - 1);
        e->setSample(c.slot, c.sample);
      } else
        releaseSample(c.sample);  // the track changed engine meanwhile: never used
      break;
    case Command::Type::Preview: {
      // The one playing fades out; one already fading is cut (it's nearly silent).
      for (PreviewVoice& p : preview_) {
        if (!p.sample) continue;
        if (p.fading) {
          releaseSample(p.sample);
          p = {};
        } else {
          p.fading = true;
        }
      }
      if (c.sample) {
        PreviewVoice& slot = preview_[0].sample ? preview_[1] : preview_[0];
        if (slot.sample) releaseSample(slot.sample);
        slot = {c.sample, 0, c.value, 1, false};
      }
      break;
    }
    case Command::Type::SetInsert: {
      const auto scope = static_cast<std::size_t>(c.scope);
      const bool fixed = isReturn(c.scope) && c.slot == 0;  // the returns' own effects stay
      if (scope >= kScopeCount || c.slot < 0 || c.slot >= kInsertSlots || fixed) {
        if (c.effect) {
          Notification n{Notification::Type::EffectRetired};
          n.effect = c.effect;
          notify(n);
        }
        break;
      }
      const auto slot = static_cast<std::size_t>(c.slot);
      seq_.invalidateDevice(c.scope, kInsertBase + kInsertStride * c.slot, kInsertStride);
      Effect* old = fx_[scope][slot];
      fx_[scope][slot] = c.effect;
      // A new insert starts at its defaults, switched in, and fades in over a block.
      fxMix_[scope][slot] = 0;
      status_.reduction[scope][slot].store(0, std::memory_order_relaxed);
      status_.dynamics[scope][slot].publish({});
      const ParamRef on = insertOnRef(c.scope, c.slot);
      values_[scope][on.index] = 1;
      store_.publish(on, 1);
      if (c.effect) {
        const auto table = effectParams(c.effect->type());
        for (std::size_t i = 0; i < table.size(); ++i) {
          const ParamRef ref = insertParamRef(c.scope, c.slot, static_cast<int>(i));
          values_[scope][ref.index] = table[i].def;
          store_.publish(ref, table[i].def);
        }
      }
      if (old) {
        Notification n{Notification::Type::EffectRetired};
        n.effect = old;
        notify(n);
      }
      break;
    }
    case Command::Type::Record:
      if (c.take) {
        if (c.take->passFrames > 0 || c.take->stream) seq_.start(c.play, true);
        startTake(c.take);
      }
      break;
    case Command::Type::StopRecord:
      if (take_) {
        const Take::State st = take_->state.load(std::memory_order_relaxed);
        if (st == Take::State::Armed) {
          endTake(Take::State::Cancelled);
        } else if (take_->stream) {
          seq_.stop();
          if (take_ && frames_ <= takeStart_) endTake(Take::State::Cancelled);
        } else if (take_->passFrames > 0) {
          if (frames_ < takeStart_) {
            seq_.stop();
            endTake(Take::State::Cancelled);
          } else if (frames_ < takeEnd_) {
            int n = static_cast<int>((frames_ - takeStart_) / take_->passFrames) + 1;
            take_->passCount.store(n, std::memory_order_relaxed);
            takeEnd_ = takeStart_ + n * take_->passFrames;
            seq_.limitCycles(take_->leadCycles + n);
          }
        } else if (take_->synced) {
          // On the next downbeat: the bar under way is the last.
          const int bars = takeTicks_ / take_->ticksPerBar() + 1;
          if (bars < take_->targetBars.load(std::memory_order_relaxed)) take_->targetBars.store(bars, std::memory_order_relaxed);
        } else if (takeEnd_ < 0 || takeEnd_ > frames_) {
          take_->cutShort = take_->bars > 0;  // short of the bars it was asked for
          takeEnd_ = frames_;                 // the capture ends it
        }
      }
      break;
    case Command::Type::CancelRecord:
      if (take_ && (take_->passFrames > 0 || take_->stream) && frames_ < takeEnd_) seq_.stop();
      endTake(Take::State::Cancelled);
      break;
    case Command::Type::SetModTarget:
      if (c.slot >= 0 && c.slot < kModRoutes) modTarget_[track][static_cast<std::size_t>(c.slot)] = static_cast<int16_t>(std::clamp(static_cast<int>(c.value), -1, ParamStore::kPerScope - 1));
      break;
    case Command::Type::SetPlaitsBank: {
      PlaitsBank* old = c.plaitsBank;  // no Plaits on the track: the bank goes straight back
      if (Engine* e = engines_[track]; e && e->type() == EngineType::Plaits) old = static_cast<PlaitsEngine*>(e)->setBank(c.plaitsBank);
      if (old) {
        Notification n{Notification::Type::BankRetired};
        n.plaitsBank = old;
        notify(n);
      }
      break;
    }
    case Command::Type::SetPrograms: {
      ProgramTable* old = programs_;
      programs_ = c.programs;
      if (old) {
        Notification n{Notification::Type::ProgramsRetired};
        n.programs = old;
        notify(n);
      }
      break;
    }
  }
}

}  // namespace ion
