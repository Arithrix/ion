#pragma once

#include <bitset>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "studio/harmony.h"

namespace ion {

class Session;
// Keys down at the given row, using the same scheduled gates as playback.
// Omit drum strips. -1 collects all remaining tracks.
std::vector<int> trackerKeysAt(const Session& session, double row, int track = -1);

enum class ChordColor { Any, Simple, Color, Rich, Airy, Tense, Count };
std::string_view colorKey(ChordColor group);

struct ChordFilter {
  // Pitch classes except topMidi, which pins an exact register.
  std::bitset<12> keep, avoid;
  int root = -1, bass = -1, top = -1, topMidi = -1;
  ChordColor color = ChordColor::Any;
  bool inKey = true;
  int maxVoices = 0;  // zero = any
  std::string spacing = "auto", text;
  bool operator==(const ChordFilter&) const = default;
};
struct ChordResult {
  Chord chord;
  Voiced voice;
  int root = 0, outside = 0;
  bool operator==(const ChordResult&) const = default;
};

// Search single shapes. All tests, including scale and voice count, refer to
// the notes that will actually sound. The picker and CLI share the same code.
std::vector<ChordResult> findChords(const Harmony& harmony, const ChordFilter& filter, const Chord& timing = {},
                                    std::span<const int> previous = {});
}  // namespace ion
