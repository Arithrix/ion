#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "studio/song.h"

namespace ion {
// Compact tracker input is interchange only. The project always stores
// ordinary individual notes, including a gate, delay and chance per voice.
enum class StepMode { Empty, Overlay, Replace, Hit };
inline constexpr size_t kMaxStepText = 1 << 20;
struct StepLine {
  std::string text;
  int track = 0, from = 0, stride = 1, repeat = 1, hit = 60, velocity = 96;
  std::optional<double> gate;  // if omitted, 90% of one stride
  double delay = 0;
  int chance = 100, ratchet = 1;
  StepMode mode = StepMode::Empty;
  bool operator==(const StepLine&) const = default;
};

struct StepEdit {
  std::vector<Note> notes;    // complete pattern after the edit
  std::vector<Note> written;  // individual attacks and cuts from the text
  int end = 0;                // exclusive
  int removed = 0, steps = 0;
};

int stepPitch(std::string_view word);
StepEdit expandSteps(const Harmony& harmony, const StepLine& line, int patternRows);
StepEdit applySteps(const Pattern& pattern, const Harmony& harmony, const StepLine& line);
StepLine readSteps(const Pattern& pattern, int track, int from, int end, int beat, int pitch = -1, bool midi = false);
}  // namespace ion
