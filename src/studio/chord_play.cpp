#include "studio/chord_play.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace ion {
namespace {
void countCheck(int n) {
  if (n < 1 || n > kMaxPlayVoices) throw std::invalid_argument("Chord play requires 1..13 pitches");
}
}  // namespace
void validatePlay(const ChordPlay& p) {
  if (std::find(kPlayModes.begin(), kPlayModes.end(), p.mode) == kPlayModes.end())
    throw std::invalid_argument("Unknown chord play mode: " + p.mode);
  if (p.stepRows < 1 || p.stepRows > 32) throw std::invalid_argument("play.step_rows must be 1..32");
  if (p.mode != "custom") {
    if (!p.steps.empty()) throw std::invalid_argument("Only custom play mode accepts steps");
    return;
  }
  if (p.steps.empty() || p.steps.size() > kMaxPlaySteps) throw std::invalid_argument("Custom play needs 1..32 steps");
  if (p.steps.front().pick == "tie") throw std::invalid_argument("The first step cannot be a tie");
  for (const auto& s : p.steps) {
    if (std::find(kPlayPicks.begin(), kPlayPicks.end(), s.pick) == kPlayPicks.end())
      throw std::invalid_argument("Unknown play step pick: " + s.pick);
    if (s.accent < -126 || s.accent > 126 || !(s.gate == 0 || (s.gate >= .05 && s.gate <= 1)))
      throw std::invalid_argument("Use step accent -126..126 and gate 0 (inherit) or .05..1");
    if ((s.pick == "rest" || s.pick == "tie") && (s.accent != 0 || s.gate != 0))
      throw std::invalid_argument("A rest or tie cannot set accent or gate");
    if ((s.pick == "voices") != !s.voices.empty() || s.voices.size() > kMaxPlayVoices)
      throw std::invalid_argument("Supply 1..13 voice positions only with pick voices");
    int last = 0;
    for (int i : s.voices) {
      if (i <= last || i > kMaxPlayVoices)
        throw std::invalid_argument("Use increasing, distinct voice numbers from 1..13");
      last = i;
    }
  }
}

std::string_view playLabel(std::string_view mode) {
  constexpr std::array<std::string_view, kPlayModes.size()> labels{
      "Stack", "Repeat", "Up", "Down", "Up & back", "Outside in", "Inside out", "Bass + upper", "Custom"};
  const auto i = std::find(kPlayModes.begin(), kPlayModes.end(), mode);
  return i == kPlayModes.end() ? "?" : labels[static_cast<std::size_t>(i - kPlayModes.begin())];
}

std::vector<PlayStep> playCycle(const ChordPlay& p, int count) {
  countCheck(count);
  validatePlay(p);
  if (p.mode == "custom") return p.steps;
  if (p.mode == "stack" || p.mode == "pulse") return {PlayStep{}};
  if (p.mode == "bass_upper") return {PlayStep{"low"}, PlayStep{"upper"}};
  std::vector<PlayStep> cycle;
  const auto add = [&](int n) { cycle.push_back(PlayStep{"voices", {n}}); };
  if (p.mode == "outside" || p.mode == "inside") {
    for (int i = 0; i < count; ++i) add(i % 2 ? count - i / 2 : 1 + i / 2);
    if (p.mode == "inside") std::reverse(cycle.begin(), cycle.end());
  } else {
    for (int i = 1; i <= count; ++i) add(i);
    if (p.mode == "down") std::reverse(cycle.begin(), cycle.end());
    if (p.mode == "bounce")
      for (int i = count - 1; i > 1; --i) add(i);
  }
  return cycle;
}

// Relative positions above the top key fold onto it when reusing a step on
// a smaller voicing. Coalesce them so they cannot retrigger the same key.
std::vector<int> playVoices(const PlayStep& s, int count) {
  countCheck(count);
  if (s.pick == "tie" || s.pick == "rest") return {};
  if (s.pick == "low" || count == 1) return {1};
  if (s.pick == "high") return {count};
  if (s.pick == "edges") return {1, count};
  std::vector<int> result;
  if (s.pick == "voices") {
    for (int n : s.voices) {
      if (n < 1 || n > kMaxPlayVoices) throw std::invalid_argument("Voice number must be 1..13");
      if (result.empty() || result.back() != std::min(n, count)) result.push_back(std::min(n, count));
    }
  } else {
    for (int i = s.pick == "upper" ? 2 : 1; i <= count; ++i) result.push_back(i);
  }
  return result;
}

int playPolyphony(const Chord& chord, int count) {
  if (chord.play.mode == "stack" || chord.play.mode == "pulse") return count;
  int peak = 0;
  int row = 0;
  for (const auto& step : playCycle(chord.play, count)) {
    if (row >= chord.rows) break;
    peak = std::max(peak, static_cast<int>(playVoices(step, count).size()));
    row += chord.play.stepRows;
  }
  return peak;
}

std::vector<ChordHit> playChord(const Chord& chord, const Voiced& voice) {
  const int count = static_cast<int>(voice.pitches.size());
  const auto& p = chord.play;
  const auto cycle = playCycle(p, count);
  if (chord.rows < 1 || chord.rows > 512) throw std::invalid_argument("Chord length must be 1..512 rows");
  const int unit = p.mode == "stack" ? chord.rows : p.stepRows;
  std::vector<ChordHit> hits;
  for (int row = 0; row < chord.rows; row += unit) {
    const auto pos = static_cast<std::size_t>(row / unit) % cycle.size();
    const auto& step = cycle[pos];
    const auto voices = playVoices(step, count);
    if (voices.empty()) continue;
    const int velocity = std::clamp(chord.velocity + step.accent, 1, 127);
    const double factor = step.gate == 0 ? chord.gate : step.gate;
    int end = std::min(row + unit, chord.rows);
    auto next = pos + 1;
    // A tie sustains until the last step in the run. The gate only
    // shortens that last step, including a partial step at the slot edge.
    int tail = row;
    while (next < cycle.size() && cycle[next].pick == "tie" && end < chord.rows) {
      tail = end;
      end = std::min(end + unit, chord.rows);
      ++next;
    }
    for (std::size_t j = 0; j < voices.size(); ++j) {
      const auto n = chord.strum < 0 ? voices.size() - 1 - j : j;
      const auto steps = std::max<std::size_t>(1, voices.size() - 1);
      const double delay = std::abs(chord.strum) * static_cast<double>(n) / static_cast<double>(steps);
      const double gate = tail == row ? (end - row - delay) * factor : tail - row - delay + (end - tail) * factor;
      const int pitch = voice.pitches.at(static_cast<std::size_t>(voices[j] - 1));
      hits.push_back({row, pitch, velocity, gate, delay});
    }
  }
  return hits;
}
}  // namespace ion
