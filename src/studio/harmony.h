#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ion {

struct Scale {
  std::string_view id, label, feel;
  std::array<int, 7> steps;
};
struct Quality {
  std::string_view id, symbol, feel;
  std::vector<int> intervals;  // empty for stacks built from the selected scale
  int stack = 0;
};
std::span<const Scale> scales();
std::span<const Quality> qualities();
std::string_view qualityFamily(const Quality& quality);
std::span<const std::string_view> voicings();

// Positions count up from the lowest key in the finished voicing, so a
// rhythm can follow inversions, slash bass, voice leading and new chords.
inline constexpr int kMaxPlaySteps = 32;
inline constexpr int kMaxPlayVoices = 13;  // 12 intervals plus a slash bass
struct PlayStep {
  std::string pick = "all";
  std::vector<int> voices{};
  int accent = 0;   // velocity offset
  double gate = 0;  // 0 inherits the slot
  bool operator==(const PlayStep&) const = default;
};
struct ChordPlay {
  std::string mode = "stack";
  int stepRows = 1;
  std::vector<PlayStep> steps{};
  bool operator==(const ChordPlay&) const = default;
};

struct Chord {
  int degree = 1;      // in the selected scale, 1..7
  int accidental = 0;  // chromatic displacement of the entire shape
  std::string quality = "triad";
  int inversion = 0;
  int octave = 0;  // shift relative to the palette
  std::string voicing = "close";
  int bass = -1;            // explicit pitch class, -1 = none added
  std::vector<int> custom;  // intervals from root for quality "custom"
  int rows = 4;
  int velocity = 96;
  double gate = 0.95;  // fraction of the slot
  double strum = 0;    // signed row fraction, first to last attack
  ChordPlay play{};
  // Octave offsets on the sorted explicit voicing (including a slash bass).
  // A nonempty mapping fixes the registers ahead of automatic smoothing.
  std::vector<int> octaves{};
  bool operator==(const Chord&) const = default;
};

inline constexpr int kMaxChordIdeas = 16;
inline constexpr int kMaxDraftSlots = 128;
struct ChordIdea {
  std::string name;
  int key = 0, octave = 3;
  std::string scale = "major";
  bool smooth = false;
  std::vector<Chord> draft;
  bool operator==(const ChordIdea&) const = default;
};

// Sparse project assignments. Pads have a physical identity independent of
// their current sound, so clearing a chord keeps the learned controller key.
inline constexpr int kChordPadCount = 16;
inline constexpr int kChordPadBase = 36;
struct ChordPad {
  int pad = 1;
  int trigger = kChordPadBase;
  std::string label;
  std::optional<Chord> chord;
  bool operator==(const ChordPad&) const = default;
};

struct Harmony {
  int key = 0;     // C = 0
  int octave = 3;  // Ion numbering: C3 = 60
  std::string scale = "major";
  bool smooth = false;
  std::vector<Chord> draft;
  std::vector<Chord> favorites;  // individual shapes pinned by the user
  std::vector<ChordIdea> ideas;
  std::vector<ChordPad> pads{};
  bool padThru = false;  // unmapped keys can play individual notes on the strip
  bool operator==(const Harmony&) const = default;
};

// A named copy keeps its original scale, register and voice leading. Recalling
// one replaces the active draft but preserves pinned shapes and other ideas.
ChordIdea saveIdea(const Harmony& h, std::string name);
void recallIdea(Harmony& h, const ChordIdea& idea);
int parsePitchClass(std::string_view name);
Chord chordFromSymbol(const Harmony& h, std::string_view symbol);

struct Voiced {
  std::string name, degree, feel;
  std::vector<int> pitches;
  bool operator==(const Voiced&) const = default;
};

const Scale& scaleFor(std::string_view id);
const Quality& qualityFor(std::string_view id);
std::string pitchClass(int note);
std::string scaleNote(const Harmony& h, int degree, int accidental = 0);
std::vector<int> chordIntervals(const Harmony& h, const Chord& chord);

struct ChordMatch {
  std::string name, quality;
  int root = 0;
  int bass = 0;
  bool omitFifth = false;
};
struct ScaleMatch {
  int key = 0;
  std::string scale;
  int outside = 0;  // distinct pitch classes not in the scale
};
std::vector<ChordMatch> identifyChord(std::span<const int> pitches);
std::vector<ScaleMatch> identifyScales(std::span<const int> pitches);
Chord captureChord(const Harmony& h, std::span<const int> pitches);
Voiced voiceChord(const Harmony& h, const Chord& chord, std::span<const int> previous = {});
std::vector<Voiced> voiceDraft(const Harmony& h);
void validateHarmony(const Harmony& h);
}  // namespace ion
