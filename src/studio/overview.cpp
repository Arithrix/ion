#include "studio/overview.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ion {
namespace {
// Estimate a glyph from the source's precomputed peak envelope. Reversed
// reads, wraparound and fades use the same positions as AudioRegion::add.
float sourceLevel(const AudioRegion& c, int64_t from, int64_t end) {
  const auto& sample = *c.sample;
  if (end <= from || sample.frames <= 0) return 0.f;
  const double a = c.position(static_cast<double>(from)), b = c.position(static_cast<double>(end - 1));
  const bool wraps = c.loop && (static_cast<double>(end - from) * c.speed >= static_cast<double>(c.samples) ||
                                (c.reverse ? a < b : a > b));
  const auto bin = [&](double position) {
    return std::clamp(static_cast<int>((static_cast<double>(c.first) + position) * Sample::kOverview /
                                       static_cast<double>(sample.frames)),
                      0, Sample::kOverview - 1);
  };
  auto peak = [&](int lo, int hi) {
    return *std::max_element(sample.overview.begin() + lo, sample.overview.begin() + hi + 1);
  };
  const auto lo = bin(std::min(a, b)), hi = bin(std::max(a, b));
  const float top = wraps ? peak(bin(0), bin(static_cast<double>(c.samples - 1))) : peak(lo, hi);
  return top * c.level(.5 * static_cast<double>(from + end - 1));
}
}  // namespace

int PlaybackOverview::at(int row) const noexcept {
  if (row < first) return -1;
  if (row >= end) return static_cast<int>(columns.size());
  return static_cast<int>((static_cast<int64_t>(row - first + 1) * static_cast<int64_t>(columns.size()) - 1) /
                          (end - first));
}

PlaybackOverview playbackOverview(const Song& song, const Timeline& t, int first, int end, int width, bool waveforms) {
  if (first < 0 || end <= first || end > t.count() || width < 1 || width > 4096)
    throw std::invalid_argument("Overview requires a valid row range and a positive width");
  PlaybackOverview out;
  out.first = first;
  out.end = end;
  width = std::min(width, end - first);
  auto& bins = out.columns;
  bins.resize(width);
  auto boundary = [&](int i) { return first + static_cast<int>(static_cast<int64_t>(i) * (end - first) / width); };
  for (int i = 0; i < width; ++i) {
    auto& x = bins[i];
    x.row = boundary(i);
    x.end = boundary(i + 1);
    x.frame = t.rows[x.row].frame;
    x.stop = t.rows[x.end].frame;
  }
  for (const auto& c : song.cues) {
    if (c.row < first || c.row >= end) continue;
    auto& x = bins[out.at(c.row)];
    ++x.cues;
    if (c.status == "open") ++x.tasks;
  }
  std::array<int64_t, kMaxTracks> held{};
  // A small zoom window near the end can follow millions of triggers.
  // Seek by attack index as the audio thread would on a transport jump.
  Timeline::HeldAttacks active{};
  const auto start = bins.front().frame;
  const auto count = t.heldBefore(start, active);
  for (std::size_t i = 0; i < count; ++i) {
    const auto& e = t.events[active[i]];
    held[e.track] = std::max(held[e.track], e.until);
  }
  auto it = t.events.begin() + static_cast<std::ptrdiff_t>(t.eventIndex(start));
  for (auto& x : bins) {
    for (int i = 0; i < song.trackCount(); ++i) x.tracks[i].held = held[i] > x.frame;
    while (it != t.events.end() && it->frame < x.stop) {
      const auto& e = *it++;
      auto& lane = x.tracks[e.track];
      if (e.velocity > 0) {
        ++lane.attacks;
        lane.velocity = std::max(lane.velocity, e.velocity);
        held[e.track] = std::max(held[e.track], e.until);
      } else if (e.note < 0)
        ++lane.cuts;
    }
  }
  const auto from = bins.front().frame, last = bins.back().stop;
  for (const auto& region : t.regions) {
    if (region.start >= last) break;
    if (region.end <= from) continue;
    const int left = out.at(t.rowIndex(std::max(from, region.start)));
    const int right = out.at(t.rowIndex(std::min(last, region.end) - 1));
    for (int i = left; i <= right; ++i) {
      auto& x = bins[i];
      auto& lane = x.tracks[region.track];
      if (region.songClip)
        ++lane.songClips;
      else
        ++lane.patternClips;
      if (waveforms)
        lane.peak =
            std::max(lane.peak, sourceLevel(region, std::max(region.start, x.frame), std::min(region.end, x.stop)));
    }
  }

  // Project a reusable local curve once per pattern row. This keeps a
  // repeated dense pressure lane from multiplying into millions of points.
  using Counts = std::array<int, kMaxTracks + 1>;
  std::vector<std::vector<Counts>> local(t.local.size());
  for (int row = first; row < end; ++row) {
    const auto& r = t.rows[row];
    auto& x = bins[out.at(row)];
    if (r.row == 0) ++x.sections;
    if (t.local.empty() || t.local[r.pattern].empty()) continue;
    auto& density = local[r.pattern];
    if (density.empty()) {
      density.resize(r.end - r.first);
      for (const auto& lane : t.local[r.pattern]) {
        auto channel = std::min<int>(lane.ref.scope, kMaxTracks);
        for (const auto& point : lane.points)
          ++density[std::min(static_cast<int>(point.row), r.end - r.first - 1)][channel];
      }
    }
    for (int i = 0; i < song.trackCount(); ++i) x.tracks[i].patternPoints += density[r.row][i];
    x.busPoints += density[r.row][kMaxTracks];
  }
  for (const auto& lane : t.lanes) {
    auto pointIt = std::lower_bound(lane.points.begin(), lane.points.end(), first,
                                    [](const auto& p, int row) { return p.row < row; });
    for (; pointIt != lane.points.end(); ++pointIt) {
      const int row = std::min(static_cast<int>(pointIt->row), t.count() - 1);
      if (row >= end) break;
      auto& x = bins[out.at(row)];
      if (lane.ref.scope < kMaxTracks)
        ++x.tracks[lane.ref.scope].songPoints;
      else
        ++x.busPoints;
    }
  }
  return out;
}
}  // namespace ion
