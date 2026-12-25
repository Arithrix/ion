#pragma once

#include <optional>
#include <string>
#include <vector>

#include "studio/song.h"

namespace ion {

// An empty pattern addresses an absolute song lane. Automation has endpoints
// so both bounds are inclusive, including a point exactly on the final row.
struct LaneAddress {
  std::string pattern;
  std::string target;
  bool operator==(const LaneAddress&) const = default;
};
struct CurveBlock {
  LaneAddress source;
  std::optional<ParamInfo> info;
  double span = 0;
  std::vector<Point> points;  // relative to the selection start
  bool enabled = true;
};
enum class CurveEdit { Remove, Reverse, Thin, Shape, Scale };
struct CurveOptions {
  CurveEdit action;
  Shape shape = Shape::Linear;
  double tolerance = 0;  // native units
  double factor = 1, offset = 0;
};

CurveBlock copyCurve(const Song& song, const LaneAddress& lane, double from, double through, const ParamInfo* info);
void pasteCurve(Song& song, const LaneAddress& dest, const ParamInfo* info, double at, const CurveBlock& block,
                bool replace = false, std::optional<double> span = std::nullopt);
// Returns number of affected points, or the number removed when thinning.
int editCurve(Song& song, const LaneAddress& lane, const ParamInfo* info, double from, double through,
              CurveOptions options);

}  // namespace ion
