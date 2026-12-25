#pragma once
#include "studio/timeline.h"

namespace ion {
// Derive bar, section and frame positions without expanding notes, reading
// media or resolving automation. Uses the same timing as live playback.
std::unique_ptr<Timeline> compileTiming(const Song& song);
}  // namespace ion
