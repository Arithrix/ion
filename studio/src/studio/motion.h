#pragma once

#include <array>
#include <string_view>

#include "studio/curves.h"

namespace ion {

// Shapes are an editing tool. The stored lane and the real-time player
// continue to operate on ordinary linear, hold and smooth points.
enum class Wave { Ramp, Ease, Triangle, Swell, Pulse, Pump, Steps, Random, Drift };
struct WaveDetail {
  const char* key;
  const char* name;
  const char* description;
  bool repeats = false;
  bool split = false;
  bool random = false;
};
inline constexpr std::array<WaveDetail, 9> waves{{
    {"ramp", "Ramp", "A to B at a steady rate"},
    {"ease", "Ease", "A to B with a soft start and landing"},
    {"triangle", "Triangle", "Return to A after each straight climb", true, true},
    {"swell", "Swell", "Round each turn, then return to A", true, true},
    {"pulse", "Pulse", "Hold A, then switch to B", true, true},
    {"pump", "Pump", "Recover from A to B and stay until the next dip", true, true},
    {"steps", "Steps", "Walk from A to B in equal steps", true},
    {"random", "Random", "Hold one random value per step", true, false, true},
    {"drift", "Drift", "Smoothly join random values in a loop", true, false, true},
}};
Wave waveByKey(std::string_view id);
const WaveDetail& waveDetail(Wave shape);

struct Motion {
  Wave wave = Wave::Swell;
  float a = 0, b = 1;  // native parameter values
  int cycles = 1;      // number of complete repetitions or steps
  double split = .5;   // position of the turn within one cycle
  int seed = 1;
  bool knob = true;  // interpolate in knob position, including logarithmic frequencies
  bool operator==(const Motion&) const = default;
};

struct MotionResult {
  Lane lane;
  std::size_t added = 0, replaced = 0;
};
// Keeps points strictly outside the inclusive range. A bypassed lane
// stays bypassed. If a point exists exactly at through, its outgoing
// segment type is preserved. Otherwise the final point holds.
MotionResult drawMotion(const Lane* current, const std::string& target, const ParamInfo& info, int rows, double from,
                        double through, const Motion& spec, bool replace);
void applyMotion(Song& song, const LaneAddress& dest, const ParamInfo& info, double from, double through,
                 const Motion& spec, bool replace);
}  // namespace ion
