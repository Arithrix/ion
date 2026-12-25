#pragma once

#include "studio/harmony.h"

namespace ion {
inline constexpr std::array<std::string_view, 9> kPlayModes{"stack",   "pulse",  "up",         "down",  "bounce",
                                                            "outside", "inside", "bass_upper", "custom"};
inline constexpr std::array<std::string_view, 8> kPlayPicks{"all",   "low",    "high", "upper",
                                                            "edges", "voices", "rest", "tie"};

struct ChordHit {
  int row, pitch, velocity;
  double gate, delay;
  bool operator==(const ChordHit&) const = default;
};

void validatePlay(const ChordPlay& play);
std::string_view playLabel(std::string_view mode);
std::vector<PlayStep> playCycle(const ChordPlay& play, int count);
std::vector<int> playVoices(const PlayStep& step, int count);
int playPolyphony(const Chord& chord, int count);
std::vector<ChordHit> playChord(const Chord& chord, const Voiced& voice);
}  // namespace ion
