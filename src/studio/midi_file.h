#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "midi/smf.h"

namespace ion {
class Session;

struct MidiInOptions {
  // Negative means all source channels or automatic destination strips.
  int channel = -1, track = -1;
  int rowsPerBeat = 0, patternRows = 0;  // 0 inherits project defaults
  bool instruments = true;
  bool controllers = false;  // only CC assignments present in the project
  bool append = false;       // retain even a completely untouched blank grid
  bool expression = true;    // pitch bend, channel pressure and unmapped CC1
};
struct MidiOutOptions {
  int track = -1;
  int from = 0, end = 0;  // absolute rows, end exclusive or zero for the end
  bool controllers = false;
  bool expression = true;
};
struct MidiFileRoute {
  int channel, track, notes;
  bool installed = false;
};
struct MidiReport {
  int firstOrder = 0, patterns = 0, rows = 0, notes = 0, controls = 0;
  int bends = 0, pressure = 0;
  int ccEvents() const { return controls - bends - pressure; }
  std::vector<std::string> warnings;
  std::vector<MidiFileRoute> routes;
  void warn(const std::string& message);
};

// All validation is done before touching the open session. Import appends
// self-contained patterns, reusing a completely blank default grid.
MidiReport importMidi(Session& session, const smf::Sequence& source, const MidiInOptions& options = {});
MidiReport importMidiFile(Session& session, const std::filesystem::path& path, const MidiInOptions& options = {});
smf::Sequence exportMidi(const Session& session, const MidiOutOptions& options, MidiReport& report);
MidiReport exportMidiFile(const Session& session, const std::filesystem::path& path,
                          const MidiOutOptions& options = {});
}  // namespace ion
