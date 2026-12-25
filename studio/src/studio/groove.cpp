#include "studio/groove.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <stdexcept>
#include <tuple>

namespace ion {
namespace {
void check(bool ok, const std::string& why) {
  if (!ok) throw std::invalid_argument("Groove · " + why);
}

double onset(const Note& n) {
  return n.row + n.delay;
}

struct Attack {
  double at;
  int loudest;
  double longest;
  std::vector<int> members;
};

// Work from the original sorted pattern. Close pitches share displacement
// and velocity delta. A repeated key, release or new track starts a new group.
std::vector<Attack> collect(const Pattern& pattern, const GrooveRange& range, int rowsPerBeat, int divisions,
                            double group) {
  check(divisions >= 1 && divisions <= 24 && rowsPerBeat >= 1 && rowsPerBeat <= 24, "Use 1–24 divisions per beat");
  check(range.end <= pattern.rows && range.end > range.from && range.from >= 0, "Invalid row range");
  check(range.track >= 0 && range.lastTrack >= range.track && range.lastTrack < kTrackCount, "Invalid track range");
  check(group >= 0 && group <= 50, "Group close notes within 0–50%");
  std::bitset<128> mask;
  for (int pitch : range.pitches) {
    check(pitch >= 0 && pitch < 128 && !mask.test(pitch), "Expected different MIDI keys in 0–127");
    mask.set(pitch);
  }
  const double width = .01 * group * rowsPerBeat / divisions;
  std::array<std::bitset<128>, kTrackCount> used{};
  std::array<int, kTrackCount> last;
  last.fill(-1);
  std::vector<Attack> attacks;
  for (size_t i = 0; i < pattern.notes.size(); ++i) {
    const auto& n = pattern.notes[i];
    const int t = n.track;
    if (n.row < range.from || n.row >= range.end || t < range.track || t > range.lastTrack) continue;
    if (n.note < 0) {
      last[t] = -1;
      continue;
    }
    if (mask.any() && !mask.test(n.note)) continue;
    const auto at = onset(n);
    if (last[t] < 0 || used[t].test(n.note) || at - attacks[last[t]].at > width + (width > 0 ? 1e-12 : 0)) {
      last[t] = static_cast<int>(attacks.size());
      attacks.push_back({at, n.velocity, n.gate, {}});
      used[t].reset();
    }
    used[t].set(n.note);
    auto& a = attacks[last[t]];
    a.loudest = std::max(a.loudest, n.velocity);
    a.longest = std::max(a.longest, n.gate);
    a.members.push_back(static_cast<int>(i));
  }
  check(!attacks.empty(), "No note attacks in this selection");
  return attacks;
}

double median(std::vector<double>& v) {
  std::sort(v.begin(), v.end());
  return (v[v.size() / 2] + v[(v.size() - 1) / 2]) * .5;
}

// Independent of the order of unrelated events in the pattern. The seed,
// track and original attack time identify the pair of random values.
double variation(int seed, int track, double at, uint32_t stream) {
  uint32_t x = stream ^ static_cast<uint32_t>(seed) ^ (static_cast<uint32_t>(track + 3) * 0x9e3779b9U);
  x ^= static_cast<uint32_t>(std::llround(at * 1048576.));
  x ^= x >> 16;
  x *= 0x7feb352dU;
  x ^= x >> 15;
  x *= 0x846ca68bU;
  x ^= x >> 16;
  return x / 2147483647.5 - 1.;
}

void validate(const Groove& spec) {
  auto percent = [](double v) { return v >= 0 && v <= 100; };
  check(percent(spec.strength) && percent(spec.accent) && percent(spec.length), "Use strengths of 0–100%");
  check(spec.swing >= 0 && spec.swing <= 75, "Swing must be 0–75%");
  check(spec.offset >= -100 && spec.offset <= 100, "Offset must be within one division");
  check(spec.jitter >= 0 && spec.jitter <= 50, "Jitter must be 0–50%");
  check(spec.dynamics >= 0 && spec.dynamics <= 64, "Velocity variation must be 0–64");
  check(spec.seed >= 0 && spec.seed <= 65535, "Seed must be 0–65535");
  check(spec.steps.size() <= kGrooveSteps, "Template too long");
  for (const auto& s : spec.steps) {
    check(s.shift >= -50 && s.shift <= 50, "Step shift must be within half a division");
    check(s.velocity == 0 || (s.velocity >= 1 && s.velocity <= 127), "Step velocity must be 1–127");
    check(s.gate == 0 || (s.gate >= .001 && s.gate <= kMaxRows), "Step gate must be .001–512 rows");
  }
}

void checkOrdering(const std::vector<Note>& notes, int rows) {
  // Notes are still in original order. Preserve attack order per key, and
  // preserve which notes each explicit track cut can silence.
  std::array<std::array<double, 128>, kTrackCount> keys{};
  for (auto& t : keys) t.fill(-1.);
  std::array<double, kTrackCount> last{}, cut{};
  last.fill(-1.);
  cut.fill(-1.);
  std::vector<int> count(rows * kTrackCount);
  for (const auto& n : notes) {
    const int t = n.track;
    double now = onset(n);
    if (++count[n.row * kTrackCount + t] > kMaxPoly)
      throw std::invalid_argument("Groove · More than 16 events at row " + std::to_string(n.row) +
                                  " · try a finer grid");
    if (n.note < 0) {
      check(last[t] < now, "An attack would cross a track release at row " + std::to_string(n.row));
      cut[t] = now;
    } else {
      check(now >= cut[t], "An attack would cross a track release at row " + std::to_string(n.row));
      if (keys[t][n.note] >= now)
        throw std::invalid_argument("Groove · Key " + std::to_string(n.note) + " would overlap itself at row " +
                                    std::to_string(n.row) + " · reduce strength or jitter");
      keys[t][n.note] = now;
      last[t] = std::max(last[t], now);
    }
  }
}
}  // namespace

std::vector<GrooveStep> learnGroove(const Pattern& pattern, const GrooveRange& range, int rowsPerBeat, int divisions,
                                    int cycle, double group) {
  check(cycle >= 1 && cycle <= kGrooveSteps, "Use a cycle of 1–384 steps");
  struct Observations {
    std::vector<double> shifts, velocities, gates;
  };
  std::vector<Observations> buckets(cycle);
  for (const auto& attack : collect(pattern, range, rowsPerBeat, divisions, group)) {
    double grid = (attack.at - range.from) * divisions / rowsPerBeat;
    int index = static_cast<int>(std::floor(grid + .5));
    auto& bucket = buckets[index % cycle];
    bucket.shifts.push_back(std::clamp((grid - index) * 100., -50., 50.));
    bucket.velocities.push_back(attack.loudest);
    bucket.gates.push_back(attack.longest);
  }
  std::vector<GrooveStep> steps(cycle);
  for (int i = 0; i < cycle; ++i) {
    auto& b = buckets[i];
    auto& s = steps[i];
    s.observations = static_cast<int>(b.shifts.size());
    s.present = s.observations > 0;
    if (!s.present) continue;
    s.shift = median(b.shifts);
    s.velocity = median(b.velocities);
    s.gate = median(b.gates);
  }
  return steps;
}

GrooveResult applyGroove(const Pattern& pattern, const GrooveRange& range, int rowsPerBeat, const Groove& spec) {
  validate(spec);
  const auto attacks = collect(pattern, range, rowsPerBeat, spec.divisions, spec.group);
  const double step = double(rowsPerBeat) / spec.divisions;
  GrooveResult result;
  result.notes = pattern.notes;
  for (const auto& a : attacks) {
    const int track = pattern.notes[a.members.front()].track;
    const int index = static_cast<int>(std::floor((a.at - range.from) * spec.divisions / rowsPerBeat + .5));
    const auto slot = spec.steps.empty() ? GrooveStep{} : spec.steps[index % spec.steps.size()];
    const double goal = range.from + (index + .01 * (slot.shift + (index % 2 ? spec.swing : 0))) * step;
    const double pull = slot.present ? (goal - a.at) * (spec.strength * .01) : 0;
    const double drift = spec.jitter * variation(spec.seed, track, a.at, 0x342319cdU);
    const double move = pull + (spec.offset + drift) * .01 * step;
    // Never wrap an early first chord or a late pickup through the loop.
    // Leave a small margin at the far end when limiting positive moves.
    const double last = onset(pattern.notes[a.members.back()]);
    const double delta = std::clamp(move, range.from - a.at, std::max(0., range.end - step / 128. - last));
    if (std::abs(delta - move) > 1e-10) ++result.limited;
    double gain = spec.dynamics * variation(spec.seed, track, a.at, 0xcd7445b7U);
    if (slot.present && slot.velocity > 0) gain += (slot.velocity - a.loudest) * spec.accent * .01;
    ++result.attacks;
    for (const auto i : a.members) {
      auto& n = result.notes[i];
      if (std::abs(delta) > 1e-11) {
        double at = std::round((onset(n) + delta) * 1e9) / 1e9;
        at = std::clamp(at, double(range.from), double(range.end) - 1e-9);
        n.row = static_cast<int>(at);
        n.delay = at - n.row;
      }
      n.velocity = std::clamp(n.velocity + static_cast<int>(std::lround(gain)), 1, 127);
      if (slot.present && slot.gate > 0 && spec.length > 0) {
        // Scale voices together to retain the note-off spread inside a chord.
        const double scale = std::lerp(1., slot.gate / a.longest, spec.length * .01);
        n.gate = std::clamp(n.gate * scale, .001, double(kMaxRows));
      }
      const auto& before = pattern.notes[i];
      result.preview.push_back({before, n});
      result.changed += before != n;
    }
  }
  checkOrdering(result.notes, pattern.rows);
  std::sort(result.notes.begin(), result.notes.end(), [](const Note& a, const Note& b) {
    return std::tie(a.row, a.track, a.delay, a.note) < std::tie(b.row, b.track, b.delay, b.note);
  });
  return result;
}
}  // namespace ion
