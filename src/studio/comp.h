#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "studio/song.h"

namespace ion {
struct Timeline;
inline constexpr int kMaxPasses = 16;
inline constexpr int kMaxPassSeconds = 180;

// Each pass occupies exactly framesPerPass samples in the same stereo WAV.
// The original pattern and track are hints for re-opening a recording.
struct PassSet {
  std::string file;
  std::string pattern;
  int first = 0, track = 0;
  int rows = 0, count = 0;
  int64_t framesPerPass = 0;
  bool operator==(const PassSet&) const = default;
};
void validatePasses(const PassSet& source);

struct CompPick {
  std::vector<int> rows;  // one selection per relative row, 1..count. 0 leaves a gap.
  int fadeMs = 5;
  bool operator==(const CompPick&) const = default;
};
struct CompGrid {
  int track = 0;
  int row = 0;              // pattern-local destination
  std::vector<int64_t> at;  // destination frame boundaries relative to row, including end
  int end() const { return row + static_cast<int>(at.size()) - 1; }
};
struct CompInspection {
  int overlaps = 0;
  // Full, unedited matches with a prior comp can be safely updated. The
  // clips themselves carry the decisions. No second arrangement is stored.
  CompPick prior;
  bool editable() const { return !prior.rows.empty(); }
};

CompGrid compGrid(const Timeline& timeline, int absolute, int track, int rows);
std::vector<Clip> compClips(const PassSet& source, const CompGrid& grid, const CompPick& picks);
CompInspection inspectComp(const Pattern& pattern, const PassSet& source, const CompGrid& grid);

enum class CompMode { Place, Update, Replace };
// Place only writes to open space. Update accepts a recognized previous edit
// of this pass set. Replace cuts out the punch window, preserving both sides
// of every clip that crosses an edge. These never alter source samples.
void installComp(Pattern& pattern, const PassSet& source, const CompGrid& grid, const CompPick& picks,
                 CompMode mode = CompMode::Place);
}  // namespace ion
