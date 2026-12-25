#pragma once

#include "studio/pattern_pool.h"

namespace ion {
inline constexpr int kMaxScenes = 32;
struct Scene {
  std::string label;
  PatternTracks tracks = ~PatternTracks{};
  int repeat = 1;
  std::string copy;  // explicit independent ID for follow-up edits
};
struct ScenePlan {
  int order = 0, occurrence = 0;
  bool after = false, link = false, ripple = false;
  std::vector<Scene> items;
};

// Build ordinary patterns, keeping the source in the pool. The first new
// section can take the place of exactly one occurrence of a linked pattern.
PlacedPattern buildScenes(const Song& before, const ScenePlan& plan);
}  // namespace ion
