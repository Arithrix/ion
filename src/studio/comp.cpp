#include "studio/comp.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "engine/engine.h"
#include "studio/clip_edit.h"
#include "studio/timeline.h"

namespace ion {
namespace {
void check(bool ok, const char* message) {
  if (!ok) throw std::invalid_argument(message);
}
void validGrid(const PassSet& source, const CompGrid& grid) {
  validatePasses(source);
  check(grid.track >= 0 && grid.track < kTrackCount && grid.row >= 0 && grid.row <= kMaxRows - source.rows,
        "Invalid comp destination");
  check(grid.at.size() == static_cast<size_t>(source.rows + 1) && grid.at.front() == 0 &&
            grid.at.back() <= int64_t{kMaxRows} * 6 * kSampleRate &&
            std::adjacent_find(grid.at.begin(), grid.at.end(), std::greater_equal<>()) == grid.at.end(),
        "Expected increasing comp frame boundaries");
}
bool overlaps(const Clip& clip, const CompGrid& g) {
  return clip.track == g.track && clip.row < g.end() && clip.row + clip.length > g.row;
}
bool same(const Clip& a, const Clip& b) {
  auto near = [](double x, double y) { return std::abs(x - y) < 1.e-8; };
  return a.file == b.file && a.track == b.track && near(a.row, b.row) && near(a.length, b.length) &&
         near(a.offset, b.offset) && a.gain == b.gain && a.fadeIn == b.fadeIn && a.fadeOut == b.fadeOut &&
         a.inCurve == b.inCurve && a.outCurve == b.outCurve && a.pitch == b.pitch && a.reverse == b.reverse &&
         a.mode == b.mode && near(a.span, b.span) && near(a.trimIn, b.trimIn) && near(a.trimOut, b.trimOut) &&
         a.carryIn == b.carryIn && a.carryOut == b.carryOut;
}
struct Edge {
  double in = 0, out = 0;  // crossfade starts and ends in local rows
  float fade = 0;
};
}  // namespace

void validatePasses(const PassSet& source) {
  check(!source.file.empty() && !source.pattern.empty(), "A take needs a file and an original pattern");
  check(source.track >= 0 && source.track < kTrackCount, "Invalid take track");
  check(source.count >= 1 && source.count <= kMaxPasses, "Take count must be in 1..16");
  check(source.rows >= 1 && source.rows <= kMaxRows && source.first >= 0 && source.first <= kMaxRows - source.rows,
        "Invalid take range");
  check(source.framesPerPass >= source.rows && source.framesPerPass <= kMaxPassSeconds * kSampleRate / source.count,
        "Invalid take duration");
}

CompGrid compGrid(const Timeline& t, int absolute, int track, int rows) {
  check(
      rows >= 1 && rows <= kMaxRows && absolute >= 0 && absolute < t.count() && rows <= t.rows[absolute].end - absolute,
      "The take must fit in one pattern occurrence");
  check(track >= 0 && track < kTrackCount, "Invalid comp track");
  CompGrid grid{track, t.rows[absolute].row, {}};
  grid.at.reserve(rows + 1);
  const auto first = t.rows[absolute].frame;
  for (int i = 0; i <= rows; ++i) grid.at.push_back(t.rows[absolute + i].frame - first);
  return grid;
}

std::vector<Clip> compClips(const PassSet& source, const CompGrid& g, const CompPick& picks) {
  validGrid(source, g);
  check(static_cast<int>(picks.rows.size()) == source.rows, "Choose exactly one take or gap per row");
  check(picks.fadeMs >= 0 && picks.fadeMs <= 100, "Comp fades use 0..100 milliseconds");
  check(std::all_of(picks.rows.begin(), picks.rows.end(), [&](int n) { return n >= 0 && n <= source.count; }),
        "A selected take is outside this recording");
  const int64_t fade = picks.fadeMs * (kSampleRate / 1000);
  auto edge = [&](int i) {
    Edge e{static_cast<double>(g.row + i), static_cast<double>(g.row + i), 0.f};
    if (!fade) return e;
    const auto left = i > 0 ? g.at[i] - g.at[i - 1] : 0;
    const auto right = i < source.rows ? g.at[i + 1] - g.at[i] : 0;
    const bool hasLeft = i > 0 && picks.rows[i - 1];
    const bool hasRight = i < source.rows && picks.rows[i];
    if (hasLeft && hasRight) {
      // Keep the center of each row unambiguous, even at very fast tempi.
      // The clip envelope goes to zero on its final sample. An overlap of
      // N frames therefore needs an N-1 sample ramp for unity total gain.
      const auto half = std::min({fade / 2, left / 3, right / 3});
      if (half > 0) {
        e.in -= static_cast<double>(half) / static_cast<double>(left);
        e.out += static_cast<double>(half) / static_cast<double>(right);
        e.fade = static_cast<float>(2 * half - 1) * 1000.f / kSampleRate;
      }
    } else {
      const auto n = std::min(fade, (hasLeft ? left : right) / 3);
      e.fade = static_cast<float>(n) * 1000.f / kSampleRate;
    }
    return e;
  };
  std::vector<Clip> result;
  for (int i = 0; i < source.rows;) {
    const int take = picks.rows[i];
    int end = i + 1;
    while (end < source.rows && picks.rows[end] == take) ++end;
    if (take) {
      const auto startEdge = edge(i), endEdge = edge(end);
      Clip clip;
      clip.track = g.track;
      clip.file = source.file;
      clip.mode = ClipMode::Fit;
      clip.row = startEdge.in;
      clip.length = endEdge.out - startEdge.in;
      clip.trimIn = clip.row - g.row;
      clip.trimOut = g.end() - endEdge.out;
      clip.span = static_cast<double>(source.framesPerPass) / kSampleRate;
      clip.offset = static_cast<double>((take - 1) * source.framesPerPass) / kSampleRate;
      clip.fadeIn = startEdge.fade;
      clip.fadeOut = endEdge.fade;
      result.push_back(std::move(clip));
    }
    i = end;
  }
  return result;
}

CompInspection inspectComp(const Pattern& pattern, const PassSet& source, const CompGrid& grid) {
  validGrid(source, grid);
  check(grid.end() <= pattern.rows, "Comp would cross the pattern boundary");
  CompInspection result;
  std::vector<const Clip*> found;
  for (const auto& c : pattern.clips)
    if (overlaps(c, grid)) found.push_back(&c);
  result.overlaps = static_cast<int>(found.size());
  if (found.empty()) return result;
  CompPick proposal;
  proposal.rows.assign(source.rows, 0);
  float longest = 0;
  for (const auto* c : found) {
    if (c->file != source.file || c->mode != ClipMode::Fit || !std::isfinite(c->offset) || c->offset < 0 ||
        c->offset > kMaxPassSeconds || c->fadeIn > 100 || c->fadeOut > 100)
      return result;
    const int take =
        static_cast<int>(std::lround(c->offset * kSampleRate / static_cast<double>(source.framesPerPass))) + 1;
    if (take < 1 || take > source.count) return result;
    longest = std::max({longest, c->fadeIn, c->fadeOut});
    for (int r = 0; r < source.rows; ++r) {
      double center = grid.row + r + .5;
      if (center < c->row || center >= c->row + c->length) continue;
      if (proposal.rows[r]) return result;
      proposal.rows[r] = take;
    }
  }
  // Some or all edges can be clamped on short rows. Recover the smallest
  // equivalent integer fade, then prove the entire set matches.
  for (int fade = static_cast<int>(std::floor(longest)); fade <= 100; ++fade) {
    proposal.fadeMs = fade;
    const auto expected = compClips(source, grid, proposal);
    if (expected.size() != found.size()) return result;
    if (std::equal(expected.begin(), expected.end(), found.begin(),
                   [](const auto& a, const auto* b) { return same(a, *b); })) {
      result.prior = std::move(proposal);
      break;
    }
  }
  return result;
}

void installComp(Pattern& p, const PassSet& source, const CompGrid& grid, const CompPick& picks, CompMode mode) {
  auto clips = compClips(source, grid, picks);
  check(!clips.empty(), "Choose at least one take to keep");
  const auto state = inspectComp(p, source, grid);
  if (mode == CompMode::Update)
    check(state.editable(), "This window no longer contains the original comp. Check the overlapping clips");
  else if (mode == CompMode::Place)
    check(!state.overlaps, "Audio already occupies this window. Choose a free track or explicitly replace the range");
  else
    check(mode == CompMode::Replace, "Unknown comp mode");
  std::vector<Clip> next;
  for (const auto& c : p.clips) {
    if (!overlaps(c, grid)) {
      next.push_back(c);
      continue;
    }
    if (c.row < grid.row) next.push_back(clipWindow(c, c.row, grid.row));
    if (c.row + c.length > grid.end()) next.push_back(clipWindow(c, grid.end(), c.row + c.length));
  }
  check(next.size() + clips.size() <= kMaxClips, "Too many clips in this pattern. Use fewer edits or a shorter range");
  next.insert(next.end(), clips.begin(), clips.end());
  p.clips = std::move(next);
}
}  // namespace ion
