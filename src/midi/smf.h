#pragma once

// Standard MIDI Files (format 0 and 1). Tick positions for Studio,
// and a seconds-based view for the original offline renderer.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "engine/midi_types.h"

namespace ion::smf {

struct TickEvent {
  uint64_t tick;
  int track;
  MidiMessage msg;
};
struct Tempo {
  uint64_t tick;
  uint32_t micros;
};
struct Meter {
  uint64_t tick;
  int numerator, denominator;
};
struct Marker {
  uint64_t tick;
  std::string label;
};
struct Sequence {
  int ppq = 960;
  std::vector<std::string> tracks;
  std::vector<TickEvent> events;
  std::vector<Tempo> tempos;
  std::vector<Meter> meters;
  std::vector<Marker> markers;
  uint64_t length = 0;
  std::vector<Marker> cuePoints{};  // 0x07, independent of section labels
};
// readSequence and writeSequence throw std::invalid_argument on invalid files
// or out-of-range data. Simultaneous channel events retain file order.
Sequence readSequence(std::span<const uint8_t> bytes);
std::vector<uint8_t> writeSequence(const Sequence& sequence);

struct Event {
  double seconds;
  MidiMessage msg;
};

struct File {
  std::vector<Event> events;  // channel messages, sorted by time
  double lengthSeconds = 0;   // time of the last event (incl. end-of-track)
};

// Parses an SMF. Honours tempo changes (applied across all tracks, as in
// format 1). SMPTE time division isn't supported. Never throws.
bool parse(std::span<const uint8_t> bytes, File& out, std::string& error);

// Writes a format-0 file at a fixed tempo, 480 ticks per quarter note.
std::vector<uint8_t> write(const std::vector<Event>& events, double bpm = 120.0);

}  // namespace ion::smf
