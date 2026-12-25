#pragma once

#include <cstdint>

#include "studio/song.h"

namespace ion {
// Stateless variation: seeking or looping doesn't depend on prior RNG consumption.
inline bool passesChance(int seed, int first, const Note& n) {
  if (n.chance >= 100) return true;
  const int row = first + n.row, track = n.track, note = n.note;
  const double delay = n.delay;
  uint32_t x = static_cast<uint32_t>(seed) ^ (static_cast<uint32_t>(row) * 0x9e3779b9u) ^
               static_cast<uint32_t>(track * 128 + note + 1) ^ static_cast<uint32_t>(delay * 65536);
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x % 100 < static_cast<unsigned>(n.chance);
}

}  // namespace ion
