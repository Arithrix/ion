#pragma once

#include <nlohmann/json_fwd.hpp>
#include <optional>

#include "studio/groups.h"
#include "studio/timeline.h"

namespace ion {
class Session;

// Nominal automation at one tracker position, before live modulation,
// controller overrides and DSP smoothing. Use the same lane precedence
// for timeline queries and project checks.
struct ControlPosition {
  const Session& session;
  const Timeline& timeline;
  const PlaybackRow& here;
  double row;
  float get(ParamRef ref, nlohmann::json* report = nullptr) const;
  bool on(int scope, MixerParam param) const;
  void route(GroupRouting& routing, GroupRouting::Controls& values) const;
};
}  // namespace ion
