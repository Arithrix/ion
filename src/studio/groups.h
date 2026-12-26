#pragma once

#include <array>

#include "core/param_store.h"
#include "engine/engine.h"

namespace ion {

// One destination per instrument strip, plus two independent FX sends.
// Zero means direct to master. Group inputs accept tracks only. This leaves
// the signal graph acyclic and makes every path exactly one block pass.
class GroupRouting {
 public:
  using Controls = std::array<std::array<float, ParamStore::kPerScope>, ParamStore::kScopes>;
  struct Audio {
    std::array<float, kBlockSize> left{}, right{};
  };
  struct Track {
    int from = 0, to = 0;
    bool audible = true, sends = true;
  };
  void reset() noexcept { first_ = true; }
  void prepare(const Controls& values, int tracks) noexcept;
  const Track& track(int index) const noexcept { return routes_[index]; }
  bool audible(int group) const noexcept { return audible_[group]; }
  Audio& input(int group) noexcept { return inputs_[group]; }
  const Audio& input(int group) const noexcept { return inputs_[group]; }
  // Called once per track, after processing the track fader.
  void sum(int index, const float* l, const float* r, float* masterL, float* masterR) noexcept;
  // Reduce a copy of a track to its contribution excluding group stems.
  void directOnly(int index, float* stereo) const noexcept;

 private:
  bool first_ = true;
  std::array<Track, kMaxTracks> routes_{};
  std::array<bool, kGroupCount> audible_{};
  std::array<Audio, kGroupCount> inputs_{};
};

}  // namespace ion
