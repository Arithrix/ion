#pragma once

#include "engine/midi_output.h"

namespace ion {
// Runs entirely on the device thread. Unit tests use this exact scheduler
// with a deterministic time source and a capture sink.
class MidiDelivery {
 public:
  using Send = bool (*)(void*, MidiMessage);
  MidiDelivery(MidiOutput& input, Send send, void* context) : input_(input), send_(send), context_(context) {}
  // Time until the next scheduled send, bounded so stop/panic can interrupt.
  int64_t pump(int64_t nowNs) noexcept;
  bool silence() noexcept;

 private:
  bool deliver(MidiMessage message) noexcept;
  MidiOutput& input_;
  Send send_;
  void* context_;
  uint32_t generation_ = 0;
  std::optional<OutgoingMidi> pending_;
  struct Channel {
    std::array<bool, 128> held{};
    bool used = false, bend = false, wheel = false, pressure = false, pedal = false;
  };
  std::array<Channel, 16> channels_{};
  bool transport_ = false;
};
}  // namespace ion
