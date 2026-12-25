#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>

#include "core/spsc_queue.h"
#include "engine/midi_types.h"
#include "studio/groups.h"
#include "studio/midi_routing.h"

namespace ion {
class Module;
class Sequencer;
struct Timeline;

enum class GateSource : uint8_t { Tracker = 1, Controller = 2, Audition = 4, Pad = 8 };

struct OutgoingMidi {
  int64_t frame;  // absolute audio sample, before user output compensation
  int64_t dueNs;  // CLOCK_MONOTONIC
  uint32_t generation;
  MidiMessage message;
};

// One audio producer, one device writer. Never perform device I/O, sleep,
// allocate or wait for a reader in the render callback. A lost packet
// invalidates the queue, so an old note-on cannot follow a recovery panic.
class MidiOutput {
 public:
  void arm() noexcept;
  void disarm() noexcept;
  void invalidate() noexcept;
  uint32_t generation() const noexcept { return generation_.load(std::memory_order_acquire); }
  bool armed() const noexcept { return (generation() & 1) != 0; }
  std::optional<OutgoingMidi> pop() noexcept { return queue_.pop(); }
  uint32_t overflows() const noexcept { return overflows_.load(std::memory_order_relaxed); }
  uint32_t clipped() const noexcept { return clipped_.load(std::memory_order_relaxed); }
  uint32_t activity(int track) const noexcept { return notes_[track].load(std::memory_order_relaxed); }

 private:
  friend class Module;
  friend class Sequencer;

  void cycle(int64_t frame, int64_t timeNs) noexcept;
  void begin(int64_t frame) noexcept;
  void at(int64_t frame) noexcept { at_ = frame; }
  void reset() noexcept;
  void panic() noexcept;
  void configure(const MidiRouting& routing) noexcept;
  void prepare(const Module& module, bool playing, bool preview, bool external, uint32_t run,
               double positionTick) noexcept;
  void pulse(const Timeline& time, int64_t position, int64_t count) noexcept;
  void finish() noexcept;
  void dispatch(int track, MidiMessage msg, GateSource source) noexcept;
  void expression(int track, int param, int value) noexcept;
  void controller(int track, MidiMessage msg) noexcept;
  void release(int track, uint8_t mask = 255) noexcept;
  void clearRoute(int track) noexcept;
  void send(MidiMessage msg, int64_t frame) noexcept;
  void voice(int track, uint8_t type, int a, int b = 0) noexcept;
  bool active() const noexcept { return local_ & 1; }
  bool route(int track) const noexcept { return active() && config_.tracks[track].channel; }
  bool enabled(int track) const noexcept { return route(track) && states_[track].audible; }

  struct State {
    std::array<uint8_t, 128> owners{};
    std::array<int, kExpressionCount> expression{};
    std::array<int, kMidiOutSlots> values{};
    bool audible = true, pedal = false, initialized = false;
    int64_t sampleAt = 0;
  };
  std::array<State, kTrackCount> states_{};
  MidiRouting config_{};
  GroupRouting routing_;
  bool playing_ = false, preview_ = false;
  ClockSend clock_ = ClockSend::Off;
  uint32_t local_ = 0, run_ = 0;
  int64_t at_ = 0, frame_ = 0, time_ = 0, lastDue_ = 0;
  double nextPulse_ = 0, lastTick_ = 0;
  int64_t lastPosition_ = -1;
  std::atomic<uint32_t> generation_{0}, overflows_{0}, clipped_{0};
  std::array<std::atomic<uint32_t>, kTrackCount> notes_{};
  SpscQueue<OutgoingMidi, 4096> queue_;
};
}  // namespace ion
