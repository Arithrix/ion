#pragma once

#include <array>
#include <cstdint>

#include "studio/timeline.h"

namespace ion {
// Match the sequencer's pitch ownership. A retrigger supersedes the old
// release for that pitch and a cut releases the strip's sequenced notes.
struct PlaybackKeys {
  std::array<std::array<int64_t, 128>, kTrackCount> gates{};
  std::array<int, kTrackCount> active{}, peak{}, peakRow{};

  PlaybackKeys() {
    for (auto& strip : gates) strip.fill(-1);
  }

  void visit(const Timeline& t, const Trigger& e) {
    int tr = e.track;
    if (e.note < 0) {
      gates[tr].fill(-1);
      active[tr] = 0;
      return;
    }
    auto& on = gates[tr][e.note];
    if (e.velocity) {
      if (on < 0) ++active[tr];
      on = e.frame;
      if (active[tr] > peak[tr]) {
        peak[tr] = active[tr];
        peakRow[tr] = t.rowIndex(e.frame);
      }
    } else if (on >= 0 && on == e.onset) {
      on = -1;
      --active[tr];
    }
  }
};
}  // namespace ion
