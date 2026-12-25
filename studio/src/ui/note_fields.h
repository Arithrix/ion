#pragma once

#include <algorithm>
#include <cmath>

#include "studio/song.h"

namespace ion::ui::notes {
inline constexpr const char* fields[] = {"Note", "Vel", "Gate", "Delay", "Chance", "Roll"};
inline constexpr double minimum[] = {-1, 1, 0.001, 0, 0, 1};
inline constexpr double maximum[] = {127, 127, 512, 0.999, 100, 16};
inline double fieldValue(const Note& n, int field) {
  switch (field) {
    case 0:
      return n.note;
    case 1:
      return n.velocity;
    case 2:
      return n.gate;
    case 3:
      return n.delay;
    case 4:
      return n.chance;
    default:
      return n.ratchet;
  }
}
inline void setField(Note& n, int field, double v) {
  v = std::clamp(v, minimum[field], maximum[field]);
  switch (field) {
    case 0:
      n.note = static_cast<int>(std::round(v));
      break;
    case 1:
      n.velocity = static_cast<int>(std::round(v));
      break;
    case 2:
      n.gate = v;
      break;
    case 3:
      n.delay = v;
      break;
    case 4:
      n.chance = static_cast<int>(std::round(v));
      break;
    default:
      n.ratchet = static_cast<int>(std::round(v));
      break;
  }
}
}  // namespace ion::ui::notes
