#pragma once

#include "studio/chord_search.h"

namespace ion {

// The directions are listening prompts. The ranks come from the pitches in
// the user's own key, draft and optional following chord, without song data.
enum class Direction { Mix, Settle, Bright, Dark, Float, Tension, Surprise, Count };
std::string_view directionKey(Direction direction);
std::string_view directionName(Direction direction);

struct NextRequest {
  int index = 0;  // insert before this slot, including after the draft
  bool replace = false;
  bool loop = false;  // include the return to the start
  bool borrow = false;
  bool keepTop = false;
  bool keepBass = false;
  int maxVoices = 0;
  Direction direction = Direction::Mix;
  ChordColor color = ChordColor::Any;
  bool operator==(const NextRequest&) const = default;
};
struct NextChoice {
  ChordResult result;
  Direction direction = Direction::Mix;
  std::string why;
  int shared = 0;  // shared pitch classes with the preceding chord
  int common = 0;  // shared MIDI keys
  int travel = 0;  // semitones in matched voices
  int need = 0;
  bool operator==(const NextChoice&) const = default;
};
struct NextList {
  int left = -1, right = -1, rows = 0;
  std::vector<Voiced> source;
  std::vector<NextChoice> choices;
};

NextList nextChords(const Harmony& h, const NextRequest& request, int rowsPerBeat);
void placeChoice(Harmony& h, const NextRequest& request, const NextChoice& choice);
}  // namespace ion
