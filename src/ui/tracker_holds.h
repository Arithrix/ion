#pragma once
#include <algorithm>
#include <array>
#include <vector>
#include <cmath>
#include <string>

#include "studio/song.h"

namespace ion::ui {
// The editor shows written gates inside this pattern. Chance is not rolled
// here. The playback timeline handles the actual pass and any carry-in.
struct TrackerHold {
  int head = -1;
  int voices = 0, ending = 0;
  std::string mark() const {
    std::string out;
    for (int i = 0; i < std::min(voices, 5); ++i) out += i < voices - ending ? "│" : "╵";
    if (voices > 5) out += "+";
    return out;
  }
};
using TrackerHolds = std::vector<std::array<TrackerHold, kMaxRows>>;  // one per track

inline void mapHolds(const Pattern& pattern, int tracks, TrackerHolds& result) {
  result.resize(static_cast<std::size_t>(tracks));
  for (auto& track : result) std::fill_n(track.begin(), pattern.rows, TrackerHold{});
  // In reverse onset order the first visible source is the most recent.
  // The next cut or onset bounds each pitch's lookahead to disjoint spans.
  std::vector<std::array<double, 128>> next(result.size());
  for (auto& strip : next) strip.fill(kMaxRows * 2.);
  for (int i = static_cast<int>(pattern.notes.size()) - 1; i >= 0; --i) {
    const auto& note = pattern.notes[i];
    if (!note.chance) continue;
    const double start = note.row + note.delay;
    auto& strip = next[note.track];
    if (note.note < 0) {
      strip.fill(start);
      continue;
    }
    const double until = std::min(strip[note.note], start + note.gate);
    strip[note.note] = start;
    if (note.ratchet > 1) continue;  // every sub-gate ends inside the onset cell
    for (int row = note.row + 1; row < pattern.rows && row + 1e-9 < until; ++row) {
      auto& hold = result[note.track][row];
      if (hold.head < 0 || (pattern.notes[hold.head].row == note.row && pattern.notes[hold.head].delay == note.delay))
        hold.head = i;
      ++hold.voices;
      if (until <= row + 1 + 1e-9) ++hold.ending;
    }
  }
}
}  // namespace ion::ui
