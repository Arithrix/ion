#pragma once

#include "studio/harmony.h"

namespace ion {
// An interval before inversions, spacing or a separate bass are applied.
struct Tone {
  std::string_view label, feel;
};
std::string customSymbol(std::span<const int> tones);
const Tone& toneFor(int offset);
int tonePitch(const Harmony& h, const Chord& c, int offset);
bool toneInScale(const Harmony& h, const Chord& c, int offset);
std::string toneName(const Harmony& h, const Chord& c, int offset);
std::array<int, 7> tonePads(const Harmony& h, const Chord& chord);

// Use the exact source quality when possible, a named quality for a recognized
// shape, and custom intervals otherwise. Preserve timing, root and spacing.
Chord withTones(const Harmony& h, const Chord& base, std::vector<int> tones);
enum class ToneAction { Add, Remove, Toggle, Move };
Chord editTone(const Harmony& h, const Chord& c, ToneAction action, int offset, int to = -1);
}  // namespace ion
