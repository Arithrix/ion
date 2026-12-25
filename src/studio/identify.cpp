#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "studio/harmony.h"

namespace ion {
namespace {
int pc(int n) {
  return (n % 12 + 12) % 12;
}

std::vector<int> clean(std::span<const int> notes) {
  std::vector<int> v(notes.begin(), notes.end());
  if (v.empty()) throw std::invalid_argument("Play one or more notes");
  std::sort(v.begin(), v.end());
  if (v.front() < 0 || v.back() > 127) throw std::invalid_argument("MIDI note outside 0..127");
  v.erase(std::unique(v.begin(), v.end()), v.end());
  return v;
}

unsigned mask(std::span<const int> notes, int root = 0) {
  unsigned result = 0;
  for (int n : notes) result |= 1U << pc(n + root);
  return result;
}

Chord relative(const Harmony& h, int root) {
  Chord chord;
  const auto& scale = scaleFor(h.scale);
  for (int shift : {0, -1, 1}) {
    for (int i = 0; i < 7; ++i) {
      const int target = h.key + scale.steps[i] + shift;
      if (pc(target) != pc(root)) continue;
      chord.degree = i + 1;
      chord.accidental = shift;
      chord.octave = (root - target) / 12 - h.octave - 2;
      return chord;
    }
  }
  throw std::invalid_argument("Cannot spell that root in this scale");
}
}  // namespace

std::vector<ChordMatch> identifyChord(std::span<const int> input) {
  const auto notes = clean(input);
  const auto played = mask(notes);
  const int bass = pc(notes.front());
  struct Candidate {
    int penalty;
    ChordMatch match;
  };
  std::vector<Candidate> candidates;
  for (int root = 0; root < 12; ++root) {
    if (!(played & (1U << root))) continue;
    for (const auto& q : qualities()) {
      if (q.intervals.empty()) continue;
      const auto shape = mask(q.intervals, root);
      const auto missing = shape & ~played;
      const auto extra = played & ~shape;
      // Third and seventh carry the quality. A perfect fifth is optional for
      // larger chords. One additional pitch class may be a separate bass.
      if (missing && (q.intervals.size() < 4 || missing != (1U << pc(root + 7)))) continue;
      if (extra && extra != (1U << bass)) continue;
      if (extra && notes.size() > 1 && pc(notes[1]) == bass) continue;
      int penalty = (root == bass ? 0 : 6) + (missing ? 30 : 0) + (extra ? 60 : 0);
      // Register separates add9 from a close pitch cluster with the same set.
      if (notes.size() == q.intervals.size() && root == bass)
        for (std::size_t i = 0; i < notes.size(); ++i)
          if (notes[i] != notes.front() + q.intervals[i]) ++penalty;
      // A complete catalogue voicing in the played register is stronger
      // evidence than pitch classes alone. Also recognize it over a distinct
      // bass, including a doubling of a tone already in the upper stack.
      if (!missing && notes.size() == q.intervals.size() && root == bass && penalty == 0)
        penalty = -20;
      else if (!missing && notes.size() == q.intervals.size() + 1 && notes[1] - notes.front() <= 12 && root != bass &&
               pc(notes[1]) == root &&
               std::equal(q.intervals.begin(), q.intervals.end(), notes.begin() + 1,
                          [&](int interval, int key) { return notes[1] + interval == key; }))
        penalty = -10;
      ChordMatch result{pitchClass(root) + std::string(q.symbol), std::string(q.id), root, bass, missing != 0};
      if (missing) result.name += "(no5)";
      if (root != bass) result.name += "/" + pitchClass(bass);
      candidates.push_back({penalty, std::move(result)});
    }
  }
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const auto& a, const auto& b) { return a.penalty < b.penalty; });
  std::vector<ChordMatch> result;
  for (auto& candidate : candidates) result.push_back(std::move(candidate.match));
  return result;
}

std::vector<ScaleMatch> identifyScales(std::span<const int> input) {
  const auto played = mask(clean(input));
  std::vector<ScaleMatch> matches;
  for (const auto& sc : scales())
    for (int root = 0; root < 12; ++root)
      matches.push_back({root, std::string(sc.id), std::popcount(played & ~mask(sc.steps, root))});
  auto cost = [&](const ScaleMatch& x) { return x.outside * 2 + (played & (1U << x.key) ? 0 : 1); };
  std::stable_sort(matches.begin(), matches.end(), [&](const auto& a, const auto& b) { return cost(a) < cost(b); });
  return matches;
}

Chord captureChord(const Harmony& h, std::span<const int> input) {
  const auto notes = clean(input);
  if (notes.size() > 12 || notes.back() - notes.front() > 36)
    throw std::invalid_argument("Capture up to 12 pitches spanning three octaves");
  const auto matches = identifyChord(notes);
  // Derive an editable shape only for an exact match, including the sounding
  // octave. Custom intervals retain the user's voicing in all other cases.
  if (!h.smooth && !matches.empty() && !matches.front().omitFifth) {
    const auto& match = matches.front();
    const auto& q = qualityFor(match.quality);
    const auto count = static_cast<int>(q.intervals.size());
    const bool slash = count + 1 == static_cast<int>(notes.size()) && match.bass != match.root;
    if (count == static_cast<int>(notes.size()) || slash) {
      for (int n : notes) {
        if (pc(n) != match.root) continue;
        for (int octave : {0, -12, -24}) {
          Chord chord = relative(h, n + octave);
          if (chord.octave < -10 || chord.octave > 10) continue;
          chord.quality = match.quality;
          if (slash) chord.bass = match.bass;
          for (int i = 0; i < count; ++i) {
            chord.inversion = i;
            if (voiceChord(h, chord).pitches == notes) return chord;
          }
        }
      }
    }
  }
  auto chord = relative(h, notes.front());
  chord.quality = "custom";
  for (int n : notes) chord.custom.push_back(n - notes.front());
  return chord;
}
}  // namespace ion
