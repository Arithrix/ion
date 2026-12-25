#pragma once
#include <array>
#include <vector>

#include "studio/timeline.h"

namespace ion {
// A compact, row-aligned view of scheduled playback before mix or solo.
// One column covers [row, end). Attacks include individual ratchet hits.
// Clip activity is based on the actual playable window after hidden trims.
struct TrackActivity {
  int attacks = 0, velocity = 0, cuts = 0;
  bool held = false;
  int patternClips = 0, songClips = 0;
  int patternPoints = 0, songPoints = 0;
  float peak = 0;  // quick source waveform for the display, not a level measurement
};
struct OverviewColumn {
  int row = 0, end = 0, sections = 0, cues = 0, tasks = 0, busPoints = 0;
  int64_t frame = 0, stop = 0;
  std::array<TrackActivity, kTrackCount> tracks{};
};
struct PlaybackOverview {
  int first = 0, end = 0;
  std::vector<OverviewColumn> columns;
  int at(int row) const noexcept;
};
PlaybackOverview playbackOverview(const Song& song, const Timeline& plan, int first, int end, int columns,
                                  bool waveforms = false);
}  // namespace ion
