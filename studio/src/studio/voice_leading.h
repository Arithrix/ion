#pragma once
#include <span>
#include <vector>

#include "studio/harmony.h"

namespace ion {
using Keys = std::vector<int>;
using RegisterPlan = std::vector<Keys>;

struct VoiceLink {
  int from = -1, to = -1;  // zero-based, -1 for an arrival or departure
};
struct Movement {
  int common = 0, travel = 0, largest = 0;
  std::vector<VoiceLink> links;
};
Movement movement(std::span<const int> before, std::span<const int> after);
RegisterPlan soundingKeys(const Harmony& h);
enum class LeadStyle { Flow, Compact, Open };
struct VoiceSettings {
  LeadStyle style = LeadStyle::Flow;
  bool loop = true, keepBass = false, keepTop = false;
  int low = 0, high = 127;
  std::vector<int> pins{0};
};
// A change of registers only. A proposal must keep each pitch class, the
// multiplicity of doubled tones, and the specified slash-bass pitch class.
Chord setRegisters(const Harmony& h, const Chord& shape, std::span<const int> notes);
Harmony withRegisters(const Harmony& original, const RegisterPlan& desired, bool freeze = false);
Keys liftKey(const Keys& before, int voice, int steps);
RegisterPlan leadVoices(const Harmony& h, const VoiceSettings& options);
}  // namespace ion
