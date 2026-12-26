#pragma once

#include <atomic>
#include <bitset>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/params.h"

namespace ion {
class StreamTake;
struct Song;
struct Punch {
  int first = 0, end = 0, track = 0;  // absolute song rows, end exclusive
  int leadBars = 1;
  bool replace = false;  // replace song clips on just this strip after a complete capture
};

// What a take records. Input is opt-in and has no monitor route.
enum class RecSource : uint8_t { Master, Tracks, Input };
// Where a track is tapped: after its EQ, inserts, fader and pan (mute and
// solo ignored, so a muted track still records), or the engine's dry output.
enum class RecTap : uint8_t { Post, Pre };

// One recording, made on the control thread and filled on the audio thread
// (DECISIONS D-51).
//
// The control thread allocates the buffers (zeroed, so no page faults on the
// audio thread), sends the take with Command::Record and keeps owning it. The
// audio thread writes samples, then publishes `frames` with release order, so
// the UI may read anything below `frames` while it records (the live
// waveform). When the take ends the audio thread drops its pointer and sends
// Notification::TakeDone; only then may the control thread change or free it.
struct Take {
  // ---- set before it's sent, never changed after ----
  RecSource source = RecSource::Master;
  std::bitset<kMaxTracks> tracks;  // RecSource::Tracks
  RecTap tap = RecTap::Post;
  bool synced = true;  // next tracker or MIDI downbeat, otherwise start immediately
  int bars = 4;        // 1-16; 0 = until stopped
  int beatsPerBar = 4;
  int ticksPerBar() const { return 24 * beatsPerBar; }
  int64_t capacity = 0;
  // Fixed tracker range. A lead cycle plays the range without recording.
  // Each captured cycle has exactly the same length, independent of block size.
  // A single fixed song range can record directly into a bounded disk queue.
  // Only the control thread owns the shared pointer. The callback borrows it.
  std::shared_ptr<StreamTake> stream;
  Punch punch;
  std::shared_ptr<const Song> punchSong;
  int64_t leadFrames = 0;
  bool diskOverrun = false;
  int64_t passFrames = 0;
  int leadCycles = 0;
  std::atomic<int> passCount{0};   // stopping on the next cycle can reduce this
  std::vector<float> left, right;  // capacity frames each
  std::vector<int64_t> ticks;      // synced: frame of each clock tick from the start (tick 0 is 0)

  enum class State : uint8_t { Armed, Recording, Done, Cancelled };
  std::atomic<State> state{State::Armed};
  std::atomic<int64_t> frames{0};  // captured so far
  std::atomic<int> tickCount{0};   // ticks stored in `ticks`
  std::atomic<int> targetBars{0};  // bars it will stop after (stopping early lowers it)

  // ---- written by the audio thread; read once `state` is Done ----
  int64_t startFrame = 0;  // the module frame the take starts on
  int startBar = 0;        // synced: the clock's bar it started on, 0-based
  double bpm = 0;          // the tempo when it started (clock, or 120 without one)
  bool trackerClock = false;
  uint64_t inputGaps = 0;
  bool cutShort = false;  // the clock stopped or went away mid-take, or it ran out of room
};

}  // namespace ion
