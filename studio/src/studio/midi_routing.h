#pragma once

#include <array>
#include <cstdint>

#include "core/params.h"

namespace ion {
// Plain values travel through the same bounded command queue as a chord pad
// bank. Zero initialization leaves every hardware destination disconnected.
enum class ClockSend : uint8_t { Off, Pulse, Transport };
struct MidiRoute {
  uint8_t channel;  // 0 off, 1..16 channel on the output port
  uint8_t program;  // 0 unchanged, 1..128
  int8_t transpose;
  bool thru;
  bool notesOnly;                         // suppress bend, pressure and wheel
  std::array<uint8_t, kMidiOutSlots> cc;  // 0 unassigned
  bool operator==(const MidiRoute&) const = default;
};
struct MidiRouting {
  std::array<MidiRoute, kTrackCount> tracks;
  ClockSend clock;
  uint8_t delayMs;
  bool audition;
  bool operator==(const MidiRouting&) const = default;
};

inline constexpr bool validOutgoingCC(int cc) {
  // CC 0 changes banks. The expression and sustain paths own CC 1 and 64.
  return cc == 0 || (cc >= 2 && cc < 120 && cc != 64);
}
inline constexpr const char* sendClockName(ClockSend send) {
  return send == ClockSend::Off ? "off" : send == ClockSend::Pulse ? "pulse" : "transport";
}
inline const char* midiRoutingError(const MidiRouting& config) noexcept {
  if (config.delayMs > 200) return "MIDI output delay must be 0..200 ms";
  if (config.clock > ClockSend::Transport) return "choose clock off, pulse or transport";
  bool assigned[17]{};
  for (const auto& route : config.tracks) {
    if (route.channel > 16) return "MIDI output channel must be 0..16";
    if (route.channel && assigned[route.channel]) return "choose a different output channel for each active track";
    assigned[route.channel] = true;
    if (route.program > 128) return "MIDI program must be 0..128";
    if (route.transpose < -48 || route.transpose > 48) return "MIDI output transpose must be -48..48";
    bool used[120]{};
    for (auto cc : route.cc) {
      if (!validOutgoingCC(cc)) return "MIDI output CC must be 2..63, 65..119 or 0 to disable";
      if (cc && used[cc]) return "assign each output CC once per track";
      used[cc] = true;
    }
  }
  return nullptr;
}
}  // namespace ion
