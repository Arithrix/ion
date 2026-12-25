#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

#include "core/block.h"
#include "core/param_store.h"
#include "core/spsc_queue.h"
#include "engine/midi_types.h"
#include "studio/timeline.h"

namespace ion {
class Module;

enum class LoopMode : uint8_t { Once, Song, Pattern, Range };
struct PlayRequest {
  int row = 0;
  LoopMode mode = LoopMode::Once;
  int from = 0, end = 0;  // exclusive end, for range playback
  bool preview = false;
  bool holdEnd = false;  // leave final automation in place during an offline tail
  // Isolated audio previews can loop a sub-row selection. Ordinary playback
  // and overdub retain integral row boundaries.
  double previewFrom = 0, previewEnd = 0;
  int cycles = 0;      // finish after this many full range plays, zero loops indefinitely
  int preroll = 0;     // frames to play before `row`, for a bounce that starts mid-song
  int countBars = -1;  // negative follows live guide preferences, zero bypasses count-in
};

struct PlayStatus {
  std::atomic<bool> playing{false}, preview{false};
  std::atomic<bool> external{false}, clockLost{false};
  std::atomic<int> order{0}, repeat{0}, pattern{0}, row{0}, global{0};
  std::atomic<int> countLeft{0};  // count-in beats remaining
  std::atomic<int64_t> frame{0};
  std::atomic<double> bpm{120};
  std::atomic<uint32_t> loops{0}, droppedInput{0}, run{0};
  std::atomic<double> elapsedRows{0};
  std::atomic<double> position{0};  // the song row now, with its fraction
  std::atomic<LoopMode> mode{LoopMode::Once};
};

// A held automation knob changes the effective sound only. Its base value
// remains the user's underlying mix setting. A null info disables writing.
struct AutomationSink {
  ParamRef target{};
  int pattern = -1;  // -1 = song, otherwise all occurrences of this pattern
  const ParamInfo* info = nullptr;
};

struct InputEcho {
  MidiMessage msg;
  double row;
  int64_t frame;
  uint32_t loop;
  bool playing;
  uint32_t token;
  // Event-time transport state. A UI poll may come after another loop, edit,
  // or transport start, so consulting the live status cannot recover this.
  int first = 0, end = 0;
  uint32_t run = 0;
  bool looping = false, preview = false, stopping = false;
  float control = 0;  // actual mapped automation value at the time of the CC
  int patternStart = 0;
  double elapsed() const { return row + static_cast<double>(loop) * (end - first); }
};

// Owned by Module. All transport actions run on the audio thread. A separate
// intrusive retirement list keeps large arrangements off the notification queue.
class Sequencer {
 public:
  explicit Sequencer(Module& module);
  ~Sequencer();
  void publish(Timeline* t) noexcept;
  void reclaim() noexcept;  // control thread
  void start(PlayRequest request, bool recording = false) noexcept;
  int64_t countFrames() const noexcept { return leading_ ? countEnd_ - countStart_ : 0; }
  void limitCycles(int count) noexcept { request_.cycles = count; }
  void stop() noexcept;
  void prepare() noexcept;
  void followClock(bool enabled) noexcept;
  void clockRun() noexcept;
  void clockStop() noexcept;
  void clockTick(int64_t frame, int64_t tick) noexcept;
  void render(std::size_t from, std::size_t to) noexcept;
  void update() noexcept;
  void capture(const MidiMessage& msg, int64_t frame, bool stopping = false) noexcept;
  void setCapture(uint32_t token, int consumeChannel, AutomationSink sink) noexcept {
    token_ = token;
    consumeChannel_ = consumeChannel;
    sink_ = sink;
    writeUntil_ = 0;
  }
  bool writeControl(const MidiMessage& msg, int64_t frame, ParamRef ref, float value) noexcept;
  uint32_t captureToken() const { return token_; }
  bool consumes(const MidiMessage& m) const {
    // A note played before pad mode was armed still needs its release.
    // Module only forwards a release for a key owned by that input source.
    return token_ && consumeChannel_ == m.channel() && m.type() == 0x90 && m.data2;
  }
  std::optional<InputEcho> popInput() { return input_.pop(); }
  bool playing() const { return playing_; }
  bool internal() const { return playing_ && !clocked_ && !request_.preview; }
  double tempo() const;
  int beatsPerBar() const { return timeline_ ? timeline_->beatsPerBar : 4; }
  float base(ParamRef ref) const;
  void invalidateDevice(int scope, int first, int count) noexcept;
  const PlayStatus& status() const { return status_; }

 private:
  friend class MidiOutput;
  void prepareOutput() noexcept;
  void seek(int64_t frame) noexcept;
  void chaseNotes() noexcept;
  void finish(int64_t at) noexcept;
  void pulses(std::size_t from, std::size_t count) noexcept;
  void renderClocked(std::size_t from, std::size_t to) noexcept;
  void clockedClips(std::size_t from, std::size_t to) noexcept;
  double localTick(int64_t frame) const noexcept;
  int64_t dueFrame(double tick) const noexcept;
  void boundaries() noexcept;
  void release(int track) noexcept;
  void trigger(const Trigger& event) noexcept;
  // `midBlock`: the block's modulation has already been applied to its targets.
  void automate(bool midBlock = false) noexcept;
  void reachRow() noexcept;
  void engines(std::size_t from, std::size_t to) noexcept;
  void cutClips(int64_t frame) noexcept;
  // Auditioning a selection of a clip: hear its exact edges.
  bool exactPreview() const { return request_.preview && request_.previewEnd > request_.previewFrom; }
  void restore() noexcept;
  Module& m_;
  Timeline* timeline_ = nullptr;
  std::atomic<Timeline*> retired_{nullptr};
  PlayStatus status_;
  PlayRequest request_;
  bool playing_ = false, finished_ = false;
  bool leading_ = false;
  int64_t countStart_ = 0, countEnd_ = 0, countTick_ = 0, countNext_ = 0;
  double countPeriod_ = 0, countAnchor_ = 0;
  std::size_t countIn(std::size_t from, std::size_t to) noexcept;
  bool follow_ = false, waiting_ = false, clocked_ = false;
  double pulse_ = 0, period_ = 1000;
  int64_t pulseFrame_ = 0, lastTick_ = -1;
  int64_t nextPulse_ = 0, nextPulseFrame_ = 0;
  std::unique_ptr<ClipClock> clipClock_;
  // Keep a compact list of open regions. A long recording must not force
  // the callback to rescan all earlier repeats on every audio block.
  struct ClipCursor {
    std::size_t next = 0, count = 0;
    std::array<uint32_t, kMaxClips + kMaxSongClips> active{};
    template <class Regions, class T>
    void seek(const Regions& clips, const std::vector<uint32_t>& song, T first) noexcept {
      next = static_cast<std::size_t>(
          std::lower_bound(clips.begin(), clips.end(), first, [](const auto& clip, T at) { return clip.start < at; }) -
          clips.begin());
      count = 0;
      for (auto i : song) {
        if (i >= next) break;
        active[count++] = i;
      }
    }
    template <class Regions, class Fn>
    void each(const Regions& clips, Fn fn) const noexcept {
      for (std::size_t i = 0; i < count; ++i) fn(clips[active[i]]);
    }
    template <class Regions, class Due, class Mix>
    void render(const Regions& clips, Due due, Mix mix) noexcept {
      std::size_t kept = 0;
      for (std::size_t i = 0; i < count; ++i) {
        const auto index = active[i];
        if (mix(clips[index])) active[kept++] = index;
      }
      // A pattern clip never reaches beyond its own occurrence. At the
      // end of the block at most one pattern and all song clips can remain.
      while (next < clips.size() && due(clips[next])) {
        if (mix(clips[next]) && kept < active.size()) active[kept++] = static_cast<uint32_t>(next);
        ++next;
      }
      count = kept;
    }
  };
  ClipCursor regions_, clockRegions_;
  // Clips cut off by a stop, seek, loop or edit fade out over this many frames
  // instead of clicking, and one entered in the middle fades in.
  static constexpr int kDeclick = 96;
  std::array<std::array<float, kDeclick>, kMaxTracks> tailLeft_{}, tailRight_{}, cutLeft_{}, cutRight_{};
  int tail_ = kDeclick;     // frames of the fade out already played
  int entering_ = kDeclick; // frames of the fade in already played
  int64_t entered_ = 0;     // clips that began before here are entered midway
  double enteredTick_ = 0;
  struct ClipOut {
    float *left, *right;
  };
  std::array<float, kBlockSize> enterLeft_{}, enterRight_{};
  // Where to add a clip's next frames, then endClip() with the same arguments.
  ClipOut beginClip(int track, std::size_t at, bool midway) noexcept;
  void endClip(int track, std::size_t at, int count, bool midway) noexcept;
  int64_t position_ = 0, first_ = 0, end_ = 0;
  int64_t automatedAt_ = -1;
  int firstRow_ = 0, endRow_ = 0;
  uint32_t run_ = 0;
  std::size_t event_ = 0;
  bool pendingChase_ = false;
  Timeline::HeldAttacks prior_{};
  std::array<std::array<int64_t, 128>, kMaxTracks> held_{};
  std::array<float, ParamStore::kScopes * ParamStore::kPerScope> automated_{};
  std::array<ParamRef, 2 * kMaxLanes + 1> active_{};
  int activeCount_ = 0;
  uint32_t token_ = 0;
  int consumeChannel_ = -1;
  AutomationSink sink_{};
  float writeValue_ = 0;
  int64_t writeUntil_ = 0;
  SpscQueue<InputEcho, 1024> input_;
};
}  // namespace ion
