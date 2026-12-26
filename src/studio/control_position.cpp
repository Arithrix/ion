#include "studio/control_position.h"

#include <cmath>
#include <limits>
#include <nlohmann/json.hpp>

#include "project/session.h"

namespace ion {
namespace {
std::optional<float> read(ParamRef ref, const std::vector<PlaybackLane>& lanes, double x) {
  for (const auto& lane : lanes) {
    if (lane.ref != ref) continue;
    auto v = laneValue(lane.points, x, std::numeric_limits<float>::quiet_NaN());
    if (std::isfinite(v)) return v;
  }
  return {};
}
}  // namespace

float ControlPosition::get(ParamRef ref, nlohmann::json* report) const {
  auto base = session.param(ref);
  auto song = read(ref, timeline.lanes, row);
  auto pattern = read(ref, timeline.local[here.pattern], row - here.first);
  auto effective = pattern.value_or(song.value_or(base));
  if (report) {
    *report = {{"base", base},
               {"value", effective},
               {"source", pattern ? "pattern"
                          : song  ? "song"
                                  : "base"},
               {"display", formatValue(*session.paramInfo(ref), effective)}};
    if (song) (*report)["song"] = *song;
    if (pattern) (*report)["pattern"] = *pattern;
  }
  return effective;
}

bool ControlPosition::on(int scope, MixerParam param) const {
  return get({static_cast<uint16_t>(scope), static_cast<uint16_t>(param)}) >= .5f;
}

void ControlPosition::route(GroupRouting& routing, GroupRouting::Controls& values) const {
  for (uint16_t scope = 0; scope < kScopeCount; ++scope) {
    if (!canSolo(scope)) continue;
    values[scope][kSolo] = get({scope, kSolo});
    values[scope][kMute] = get({scope, kMute});
    if (scope < kMaxTracks) values[scope][kOutput] = get({scope, kOutput});
  }
  routing.prepare(values, session.trackCount());
}
}  // namespace ion
