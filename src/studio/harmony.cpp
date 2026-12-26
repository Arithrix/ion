#include "studio/harmony.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

#include "studio/chord_play.h"
#include "studio/pads.h"
#include "studio/tones.h"

namespace ion {

std::span<const Scale> scales() {
  static constexpr Scale list[] = {
      {"major", "Major", "clear & open", {0, 2, 4, 5, 7, 9, 11}},
      {"minor", "Natural minor", "dark & familiar", {0, 2, 3, 5, 7, 8, 10}},
      {"dorian", "Dorian", "minor with a bright lift", {0, 2, 3, 5, 7, 9, 10}},
      {"phrygian", "Phrygian", "close & tense", {0, 1, 3, 5, 7, 8, 10}},
      {"lydian", "Lydian", "bright & floating", {0, 2, 4, 6, 7, 9, 11}},
      {"mixolydian", "Mixolydian", "major with a softer edge", {0, 2, 4, 5, 7, 9, 10}},
      {"locrian", "Locrian", "restless & unstable", {0, 1, 3, 5, 6, 8, 10}},
      {"harmonic_minor", "Harmonic minor", "dramatic pull", {0, 2, 3, 5, 7, 8, 11}},
      {"melodic_minor", "Melodic minor ↑", "minor with a bright top", {0, 2, 3, 5, 7, 9, 11}},
      {"harmonic_major", "Harmonic major", "major with a dark turn", {0, 2, 4, 5, 7, 8, 11}},
      {"lydian_dom", "Lydian dominant", "open & bluesy", {0, 2, 4, 6, 7, 9, 10}},
      {"phrygian_dom", "Phrygian dominant", "intense & bright", {0, 1, 4, 5, 7, 8, 10}},
      {"double_harmonic", "Double harmonic", "vivid contrasts", {0, 1, 4, 5, 7, 8, 11}},
      {"altered", "Altered", "unsettled & chromatic", {0, 1, 3, 4, 6, 8, 10}},
  };
  return list;
}

std::span<const Quality> qualities() {
  static const Quality list[] = {{"triad", "", "in key · simple", {}, 3},
                                 {"seventh", "7", "in key · deeper", {}, 4},
                                 {"ninth", "9", "in key · spacious", {}, 5},
                                 {"eleventh", "11", "in key · layered", {}, 6},
                                 {"thirteenth", "13", "in key · full colour", {}, 7},
                                 {"major", "", "clear", {0, 4, 7}},
                                 {"minor", "m", "pensive", {0, 3, 7}},
                                 {"dim", "dim", "unstable", {0, 3, 6}},
                                 {"aug", "aug", "dreamlike", {0, 4, 8}},
                                 {"sus2", "sus2", "open", {0, 2, 7}},
                                 {"sus4", "sus4", "waiting", {0, 5, 7}},
                                 {"5", "5", "bare fifth", {0, 7}},
                                 {"6", "6", "warm", {0, 4, 7, 9}},
                                 {"m6", "m6", "wistful", {0, 3, 7, 9}},
                                 {"add9", "add9", "sparkle", {0, 4, 7, 14}},
                                 {"madd9", "m(add9)", "bittersweet", {0, 3, 7, 14}},
                                 {"add11", "add11", "crunch", {0, 4, 7, 17}},
                                 {"madd11", "m(add11)", "hazy", {0, 3, 7, 17}},
                                 {"6/9", "6/9", "sunlit", {0, 4, 7, 9, 14}},
                                 {"m6/9", "m6/9", "moody", {0, 3, 7, 9, 14}},
                                 {"maj7", "maj7", "soft glow", {0, 4, 7, 11}},
                                 {"m7", "m7", "mellow", {0, 3, 7, 10}},
                                 {"7", "7", "pull", {0, 4, 7, 10}},
                                 {"mMaj7", "m(maj7)", "mystery", {0, 3, 7, 11}},
                                 {"dim7", "dim7", "suspense", {0, 3, 6, 9}},
                                 {"m7b5", "m7♭5", "fragile", {0, 3, 6, 10}},
                                 {"augMaj7", "aug(maj7)", "shimmer", {0, 4, 8, 11}},
                                 {"7sus4", "7sus4", "hanging", {0, 5, 7, 10}},
                                 {"7sus2", "7sus2", "airy pull", {0, 2, 7, 10}},
                                 {"7b5", "7♭5", "edgy", {0, 4, 6, 10}},
                                 {"7#5", "7♯5", "rising tension", {0, 4, 8, 10}},
                                 {"maj7b5", "maj7♭5", "weightless", {0, 4, 6, 11}},
                                 {"maj9", "maj9", "lush", {0, 4, 7, 11, 14}},
                                 {"m9", "m9", "velvet", {0, 3, 7, 10, 14}},
                                 {"9", "9", "bluesy", {0, 4, 7, 10, 14}},
                                 {"mMaj9", "m(maj9)", "cinematic", {0, 3, 7, 11, 14}},
                                 {"9sus4", "9sus4", "floating", {0, 5, 7, 10, 14}},
                                 {"7b9", "7♭9", "urgent", {0, 4, 7, 10, 13}},
                                 {"7#9", "7♯9", "gritty", {0, 4, 7, 10, 15}},
                                 {"7b5b9", "7♭5♭9", "angular", {0, 4, 6, 10, 13}},
                                 {"7#5#9", "7♯5♯9", "heated", {0, 4, 8, 10, 15}},
                                 {"7#5b9", "7♯5♭9", "dramatic", {0, 4, 8, 10, 13}},
                                 {"9#5", "9♯5", "winding", {0, 4, 8, 10, 14}},
                                 {"m9b5", "m9♭5", "smoky", {0, 3, 6, 10, 14}},
                                 {"maj11", "maj11", "dense", {0, 4, 7, 11, 14, 17}},
                                 {"m11", "m11", "wide", {0, 3, 7, 10, 14, 17}},
                                 {"11", "11", "rich pull", {0, 4, 7, 10, 14, 17}},
                                 {"maj7#11", "maj7♯11", "luminous", {0, 4, 7, 11, 18}},
                                 {"maj9#11", "maj9♯11", "glassy", {0, 4, 7, 11, 14, 18}},
                                 {"7#11", "7♯11", "bright tension", {0, 4, 7, 10, 18}},
                                 {"9#11", "9♯11", "shining", {0, 4, 7, 10, 14, 18}},
                                 {"mMaj11", "m(maj11)", "deep shadow", {0, 3, 7, 11, 14, 17}},
                                 {"maj13", "maj13", "silky", {0, 4, 7, 11, 14, 21}},
                                 {"m13", "m13", "cool", {0, 3, 7, 10, 14, 17, 21}},
                                 {"13", "13", "soulful", {0, 4, 7, 10, 14, 21}},
                                 {"13sus4", "13sus4", "soft suspension", {0, 5, 7, 10, 14, 21}},
                                 {"13b9", "13♭9", "bright friction", {0, 4, 7, 10, 13, 21}},
                                 {"13#11", "13♯11", "radiant pull", {0, 4, 7, 10, 14, 18, 21}},
                                 {"maj13#11", "maj13♯11", "expansive", {0, 4, 7, 11, 14, 18, 21}},
                                 {"7b13", "7♭13", "dark pull", {0, 4, 7, 10, 20}},
                                 {"7b9b13", "7♭9♭13", "strong pull", {0, 4, 7, 10, 13, 20}},
                                 {"maj13full", "maj13(11)", "all seven tones", {0, 4, 7, 11, 14, 17, 21}},
                                 {"13full", "13(11)", "dense pull", {0, 4, 7, 10, 14, 17, 21}},
                                 {"quartal", "(4ths)", "modern", {0, 5, 10, 15}},
                                 {"cluster", "(cluster)", "close friction", {0, 2, 4, 7}},
                                 {"madd2", "m(add2)", "close shadow", {0, 2, 3, 7}},
                                 {"add4", "add4", "warm crunch", {0, 4, 5, 7}},
                                 {"madd4", "m(add4)", "gentle friction", {0, 3, 5, 7}},
                                 {"add#11", "add♯11", "airy light", {0, 4, 7, 18}},
                                 {"sus2sus4", "sus2/4", "hollow", {0, 2, 5, 7}},
                                 {"6sus4", "6sus4", "warm suspension", {0, 5, 7, 9}},
                                 {"maj7sus4", "maj7sus4", "wistful air", {0, 5, 7, 11}},
                                 {"maj7sus2", "maj7sus2", "floating light", {0, 2, 7, 11}},
                                 {"7sus4b9", "7sus4♭9", "suspended tension", {0, 5, 7, 10, 13}},
                                 {"7sus4b13", "7sus4♭13", "dusky", {0, 5, 7, 10, 20}},
                                 {"maj9sus4", "maj9sus4", "weightless", {0, 5, 7, 11, 14}},
                                 {"mMaj13", "m(maj13)", "noir", {0, 3, 7, 11, 14, 17, 21}},
                                 {"dimMaj7", "dim(maj7)", "sharp edge", {0, 3, 6, 11}},
                                 {"dim9", "dim9", "unstable glow", {0, 3, 6, 9, 14}},
                                 {"dim7b9", "dim7♭9", "heavy tension", {0, 3, 6, 9, 13}},
                                 {"m7b9", "m7♭9", "dark friction", {0, 3, 7, 10, 13}},
                                 {"m7#11", "m7♯11", "restless minor", {0, 3, 7, 10, 18}},
                                 {"m7b13", "m7♭13", "velvet dusk", {0, 3, 7, 10, 20}},
                                 {"m9#11", "m9♯11", "glowing minor", {0, 3, 7, 10, 14, 18}},
                                 {"m11b5", "m11♭5", "overcast", {0, 3, 6, 10, 14, 17}},
                                 {"m11b9", "m11♭9", "deep tension", {0, 3, 7, 10, 13, 17}},
                                 {"m11b13", "m11♭13", "smoky dusk", {0, 3, 7, 10, 14, 17, 20}},
                                 {"m7b5b9", "m7♭5♭9", "brittle", {0, 3, 6, 10, 13}},
                                 {"maj9b5", "maj9♭5", "glass", {0, 4, 6, 11, 14}},
                                 {"maj9#5", "maj9♯5", "dreamy rise", {0, 4, 8, 11, 14}},
                                 {"maj9#5#11", "maj9♯5♯11", "luminous tension", {0, 4, 8, 11, 14, 18}},
                                 {"maj13#5#11", "maj13♯5♯11", "bright unrest", {0, 4, 8, 11, 14, 18, 21}},
                                 {"6/9#11", "6/9♯11", "wide sun", {0, 4, 7, 9, 14, 18}},
                                 {"7b5#9", "7♭5♯9", "cutting", {0, 4, 6, 10, 15}},
                                 {"7b9#11", "7♭9♯11", "sharp pull", {0, 4, 7, 10, 13, 18}},
                                 {"7#9#11", "7♯9♯11", "electric", {0, 4, 7, 10, 15, 18}},
                                 {"7#9b13", "7♯9♭13", "burnished", {0, 4, 7, 10, 15, 20}},
                                 {"7b9#11b13", "7♭9♯11♭13", "tense and dense", {0, 4, 7, 10, 13, 18, 20}},
                                 {"7alt", "7alt", "fully altered", {0, 4, 10, 13, 15, 18, 20}},
                                 {"9b5", "9♭5", "bluesy bite", {0, 4, 6, 10, 14}},
                                 {"9b13", "9♭13", "dusk", {0, 4, 7, 10, 14, 20}},
                                 {"9#5#11", "9♯5♯11", "hanging fire", {0, 4, 8, 10, 14, 18}},
                                 {"13#9", "13♯9", "full edge", {0, 4, 7, 10, 15, 21}},
                                 {"13b5", "13♭5", "sharp warmth", {0, 4, 6, 10, 14, 21}},
                                 {"13b9#11", "13♭9♯11", "strong lift", {0, 4, 7, 10, 13, 18, 21}},
                                 {"13#9#11", "13♯9♯11", "dense sparkle", {0, 4, 7, 10, 15, 18, 21}},
                                 {"13sus4b9", "13sus4♭9", "veiled tension", {0, 5, 7, 10, 13, 21}},
                                 {"quartal5", "(4ths ×5)", "open layers", {0, 5, 10, 15, 20}},
                                 {"quintal", "(5ths)", "spacious", {0, 7, 14, 21}},
                                 {"custom", "*", "your intervals", {}}};
  return list;
}

std::string_view qualityFamily(const Quality& q) {
  if (q.stack) return "In key";
  if (q.id == "custom") return "Custom";
  if (q.id.find("sus") != std::string_view::npos) return "Suspended";
  if (q.id == "cluster" || q.id == "quintal" || q.id.starts_with("quartal")) return "Textures";
  if (q.intervals.size() <= 3) return "Simple";
  if (q.id.find("add") != std::string_view::npos || q.id.starts_with("6") || q.id.starts_with("m6"))
    return "Added tones";
  if (q.id.find_first_of("#b") != std::string_view::npos || q.id == "7alt") return "Altered";
  if (q.intervals.back() >= 21) return "Thirteenths";
  if (q.intervals.back() >= 17) return "Elevenths";
  if (q.intervals.back() >= 14) return "Ninths";
  return "Sevenths";
}

std::span<const std::string_view> voicings() {
  static constexpr std::string_view list[]{"close", "open", "drop2", "drop3", "wide", "shell", "rootless", "drop24"};
  return list;
}

const Scale& scaleFor(std::string_view id) {
  for (const auto& s : scales())
    if (s.id == id) return s;
  throw std::invalid_argument("unknown scale: " + std::string(id));
}
const Quality& qualityFor(std::string_view id) {
  for (const auto& q : qualities())
    if (q.id == id) return q;
  throw std::invalid_argument("unknown quality: " + std::string(id));
}
std::string pitchClass(int note) {
  static const char* names[] = {"C", "C♯", "D", "E♭", "E", "F", "F♯", "G", "A♭", "A", "B♭", "B"};
  return names[(note % 12 + 12) % 12];
}

namespace {
int pitch(int n) {
  return (n % 12 + 12) % 12;
}

int step(const Scale& sc, int i) {
  return sc.steps.at(static_cast<std::size_t>(i % 7)) + 12 * (i / 7);
}

std::string accidental(int n) {
  std::string result;
  for (int i = 0; i < std::abs(n); ++i) result += n < 0 ? "♭" : "♯";
  return result;
}

// Prefer a different letter for each scale degree. Choose the tonic spelling
// with the fewest accidentals, penalizing double accidentals and a sharp B/E.
constexpr int kNatural[] = {0, 2, 4, 5, 7, 9, 11};
int alteration(int note, int letter) {
  return pitch(note - kNatural[letter % 7] + 6) - 6;
}
int tonicLetter(int root, const Scale& scale) {
  int letter = 0, score = 10000;
  for (int k = 0; k < 7; ++k) {
    int a = alteration(root, k);
    if (std::abs(a) > 1) continue;
    int penalty = 3 * std::abs(a);
    for (int d = 0; d < 7; ++d) {
      a = alteration(root + scale.steps[d], k + d);
      penalty += a * a;
    }
    if (penalty < score) {
      score = penalty;
      letter = k;
    }
  }
  return letter;
}

std::string stackName(const std::vector<int>& notes) {
  // An unusual scale can produce a combination outside the quality catalog.
  // Describe the actual alterations instead of guessing a conventional chord.
  if (notes.size() < 3 || (notes[1] != 3 && notes[1] != 4) || notes[2] < 6 || notes[2] > 8 ||
      (notes.size() >= 4 && (notes[3] < 9 || notes[3] > 11))) {
    std::string name = "(";
    for (int n : notes) name += (name.size() == 1 ? "" : ",") + std::to_string(n);
    return name + ")";
  }
  const bool minor = notes[1] == 3;
  const bool majorSeven = notes.size() >= 4 && notes[3] == 11;
  const bool diminished = minor && notes[2] == 6 && (notes.size() == 3 || notes[3] == 9);
  std::string symbol = diminished ? "dim" : minor ? "m" : "";
  if (majorSeven) symbol += "maj";
  if (notes.size() >= 4) symbol += std::to_string(2 * notes.size() - 1);
  if (notes[2] != 7 && !diminished) symbol += accidental(notes[2] - 7) + "5";
  if (notes.size() >= 4 && notes[3] == 9 && !diminished) symbol += "(♭♭7)";
  constexpr int expected[] = {0, 4, 7, 10, 14, 17, 21};
  for (std::size_t i = 4; i < notes.size(); ++i)
    if (notes[i] != expected[i]) symbol += accidental(notes[i] - expected[i]) + std::to_string(2 * i + 1);
  return symbol;
}

void fitMidi(std::vector<int>& notes) {
  if (notes.empty()) throw std::invalid_argument("a chord needs at least one note");
  while (notes.front() < 0)
    for (int& n : notes) n += 12;
  while (notes.back() > 127)
    for (int& n : notes) n -= 12;
  if (notes.front() < 0) throw std::invalid_argument("voicing exceeds the MIDI range");
}

void moveOctave(std::vector<int>& notes, std::size_t index, int direction) {
  int dest = notes[index];
  do dest += direction * 12;
  while (std::find(notes.begin(), notes.end(), dest) != notes.end());
  notes[index] = dest;
}

bool applyRegisters(const Chord& c, std::vector<int>& notes) {
  if (c.octaves.empty()) return true;
  if (c.octaves.size() != notes.size()) return false;
  auto adjusted = notes;
  for (std::size_t i = 0; i < adjusted.size(); ++i) {
    if (c.octaves[i] < -10 || c.octaves[i] > 10) return false;
    adjusted[i] += 12 * c.octaves[i];
  }
  std::sort(adjusted.begin(), adjusted.end());
  if (std::adjacent_find(adjusted.begin(), adjusted.end()) != adjusted.end() ||
      (c.bass >= 0 && pitch(adjusted.front()) != c.bass))
    return false;
  // Transposing a progression can push the whole shape against a MIDI rail.
  // Preserve the distances by moving the complete shape back into range.
  try {
    fitMidi(adjusted);
  } catch (const std::invalid_argument&) {
    return false;
  }
  notes = std::move(adjusted);
  return true;
}

// Compare low voices to low voices and high to high, even for unequal chord
// sizes. Squaring long jumps discourages large leaps by a single voice.
int motion(std::span<const int> from, std::span<const int> to) {
  int total = 0;
  const auto size = std::max(from.size(), to.size());
  for (std::size_t i = 0; i < size; ++i) {
    const int delta = std::abs(from[i * from.size() / size] - to[i * to.size() / size]);
    total += 4 * delta + delta * delta;
  }
  return total + 2 * std::abs(from.front() - to.front()) + 2 * std::abs(from.back() - to.back());
}
}  // namespace

std::string scaleNote(const Harmony& h, int degree, int offset) {
  const auto& sc = scaleFor(h.scale);
  if (degree < 1 || degree > 7) throw std::invalid_argument("degree must be 1..7");
  const int letter = (tonicLetter(h.key, sc) + degree - 1) % 7;
  const int n = h.key + sc.steps[degree - 1] + offset;
  const auto a = alteration(n, letter);
  if (std::abs(a) > 2) return pitchClass(n);
  return std::string(1, "CDEFGAB"[letter]) + accidental(a);
}

std::vector<int> chordIntervals(const Harmony& h, const Chord& c) {
  if (c.degree < 1 || c.degree > 7) throw std::invalid_argument("degree must be 1..7");
  const auto& sc = scaleFor(h.scale);
  const auto& q = qualityFor(c.quality);
  const int degree = c.degree - 1;
  auto intervals = c.quality == "custom" ? c.custom : q.intervals;
  for (int i = 0; i < q.stack; ++i) intervals.push_back(step(sc, degree + 2 * i) - step(sc, degree));
  if (intervals.empty()) throw std::invalid_argument("custom chord needs intervals");
  std::sort(intervals.begin(), intervals.end());
  if (std::adjacent_find(intervals.begin(), intervals.end()) != intervals.end())
    throw std::invalid_argument("custom intervals must be distinct");
  return intervals;
}

Voiced voiceChord(const Harmony& h, const Chord& c, std::span<const int> previous) {
  auto intervals = chordIntervals(h, c);
  const auto& sc = scaleFor(h.scale);
  const int degree = c.degree - 1;
  const int root = 12 * (h.octave + c.octave + 2) + h.key + sc.steps[degree] + c.accidental;
  const auto* q = &qualityFor(c.quality);
  if (q->stack || c.quality == "custom") {
    for (const auto& match : qualities())
      if (match.intervals == intervals) {
        q = &match;
        break;
      }
  }
  static const char* roman[] = {"I", "II", "III", "IV", "V", "VI", "VII"};
  static const char* minor[] = {"i", "ii", "iii", "iv", "v", "vi", "vii"};
  std::string numeral = accidental(c.accidental);
  numeral += (intervals.size() >= 2 && intervals[1] == 3 ? minor : roman)[degree];
  if (intervals.size() >= 3 && intervals[1] == 3 && intervals[2] == 6)
    numeral += intervals.size() >= 4 && intervals[3] == 10 ? "ø" : "°";
  else if (intervals.size() >= 3 && intervals[1] == 4 && intervals[2] == 8)
    numeral += "+";
  const auto symbol = q->stack            ? stackName(intervals)
                      : q->id == "custom" ? customSymbol(intervals)
                                          : std::string(q->symbol);
  if (c.voicing == "shell" && intervals.size() >= 4) intervals = {intervals[0], intervals[1], intervals[3]};
  if (c.voicing == "rootless" && intervals.size() > 1 && intervals.front() == 0) intervals.erase(intervals.begin());
  for (auto& n : intervals) n += root;
  const int count = static_cast<int>(intervals.size());
  auto variant = [&](int inv) {
    auto v = intervals;
    // Raise only as far as needed to put the requested tone in the bass.
    // For ninths and larger stacks the original top spans several octaves.
    for (int i = 0; i < inv; ++i)
      while (v[i] < v[inv]) moveOctave(v, static_cast<std::size_t>(i), 1);
    std::sort(v.begin(), v.end());
    if (c.voicing == "open") {
      for (std::size_t i = 1; i < v.size(); i += 2) moveOctave(v, i, 1);
    } else if (c.voicing == "drop2" && count >= 3)
      moveOctave(v, v.size() - 2, -1);
    else if (c.voicing == "drop3" && count >= 4)
      moveOctave(v, v.size() - 3, -1);
    else if (c.voicing == "drop24" && count >= 4) {
      moveOctave(v, v.size() - 2, -1);
      moveOctave(v, v.size() - 4, -1);
    } else if (c.voicing == "wide" && count >= 2) {
      v.front() -= 12;
      v.back() += 12;
    }
    std::sort(v.begin(), v.end());
    if (c.bass >= 0) v.insert(v.begin(), v.front() - 1 - pitch(v.front() - 1 - c.bass));
    fitMidi(v);
    return v;
  };
  auto best = variant(c.inversion % count);
  if (!c.octaves.empty()) {
    // A partly edited palette can briefly have an incompatible mapping.
    // Stored chords have already passed the strict validation below.
    applyRegisters(c, best);
  } else if (h.smooth && !previous.empty() && c.inversion == 0 && c.octave == 0 && c.quality != "custom") {
    int score = 1000000;
    for (int i = 0; i < count; ++i) {
      auto v = variant(i);
      const int center = (previous.front() + previous.back() - v.front() - v.back()) / 24;
      for (int shift : {center, center - 1, center + 1, center - 2, center + 2, 0}) {
        auto candidate = v;
        for (int& n : candidate) n += 12 * shift;
        if (candidate.front() < 0 || candidate.back() > 127) continue;
        const int distance = motion(previous, candidate) + std::abs(candidate.front() - root);
        if (distance < score) {
          best = std::move(candidate);
          score = distance;
        }
      }
    }
  }
  std::string name = scaleNote(h, c.degree, c.accidental) + symbol;
  if (pitch(best.front()) != pitch(root) || c.bass >= 0) {
    auto bass = pitchClass(best.front());
    for (int i = 0; i < 7; ++i)
      if (pitch(h.key + sc.steps[i]) == pitch(best.front())) bass = scaleNote(h, i + 1);
    name += "/" + bass;
  }
  return {name, numeral, std::string(q->feel), best};
}

std::vector<Voiced> voiceDraft(const Harmony& h) {
  std::vector<Voiced> out;
  for (const auto& c : h.draft) {
    std::span<const int> prev;
    if (!out.empty()) prev = out.back().pitches;
    out.push_back(voiceChord(h, c, prev));
  }
  return out;
}

void validateHarmony(const Harmony& h) {
  scaleFor(h.scale);
  if (h.key < 0 || h.key > 11 || h.octave < 0 || h.octave > 6 || h.draft.size() > kMaxDraftSlots)
    throw std::invalid_argument("harmony: key 0..11, octave 0..6, up to 128 slots");
  if (h.favorites.size() > 32) throw std::invalid_argument("harmony: up to 32 favorites");
  if (h.ideas.size() > kMaxChordIdeas) throw std::invalid_argument("harmony: up to 16 saved drafts");
  if (!h.pads.empty()) {
    Harmony assigned;
    assigned.key = h.key;
    assigned.scale = h.scale;
    assigned.octave = h.octave;
    for (const auto& entry : padPage(h))
      if (entry.chord) assigned.draft.push_back(*entry.chord);
    validateHarmony(assigned);
  }
  std::set<std::string> names;
  for (const auto& idea : h.ideas) {
    if (idea.name.find_first_not_of(' ') == std::string::npos || idea.name.size() > 48 ||
        std::any_of(idea.name.begin(), idea.name.end(), [](unsigned char c) { return c < 32 || c == 127; }) ||
        !names.insert(idea.name).second)
      throw std::invalid_argument("Saved drafts need unique names of 1..48 bytes");
    if (idea.draft.empty()) throw std::invalid_argument("A saved draft must have at least one slot");
    Harmony saved;
    recallIdea(saved, idea);
    validateHarmony(saved);
  }
  for (const auto* list : {&h.draft, &h.favorites})
    for (const auto& c : *list) {
      qualityFor(c.quality);
      validatePlay(c.play);
      if (c.degree < 1 || c.degree > 7 || std::abs(static_cast<double>(c.accidental)) > 1 || c.inversion < 0 ||
          c.inversion > 11 || c.octave < -10 || c.octave > 10 || c.bass < -1 || c.bass > 11 || c.rows < 1 ||
          c.rows > 512 || c.velocity < 1 || c.velocity > 127 || !(c.gate >= 0.05 && c.gate <= 1) ||
          !(std::abs(c.strum) <= 0.95))
        throw std::invalid_argument("harmony: chord settings out of range");
      if (std::find(voicings().begin(), voicings().end(), c.voicing) == voicings().end())
        throw std::invalid_argument("unknown voicing: " + c.voicing);
      auto sorted = c.custom;
      std::sort(sorted.begin(), sorted.end());
      if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end())
        throw std::invalid_argument("custom intervals must be distinct");
      if (c.custom.size() > 12 || (c.quality == "custom" && c.custom.empty()) ||
          std::any_of(c.custom.begin(), c.custom.end(), [](int i) { return i < 0 || i > 36; }))
        throw std::invalid_argument("harmony: custom needs 1..12 intervals in 0..36");
      if (!c.octaves.empty()) {
        auto base = c;
        base.octaves.clear();
        auto keys = voiceChord(h, base).pitches;
        if (!applyRegisters(c, keys))
          throw std::invalid_argument(
              "harmony: octave shifts must match the voice count, keep distinct MIDI keys and preserve slash bass");
      }
    }
}
}  // namespace ion
