#include "studio/curves.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace ion {
namespace {
void require(bool ok, const std::string& why) {
  if (!ok) throw std::invalid_argument(why);
}
template <typename Document>
auto& checkRange(Document& s, const LaneAddress& ref, double from, double through) {
  int index = ref.pattern.empty() ? -1 : s.index(ref.pattern);
  require(ref.pattern.empty() || index >= 0, "No such pattern · " + ref.pattern);
  const int end = index < 0 ? s.totalRows() : s.patterns[index].rows;
  require(!ref.target.empty(), "Missing automation target");
  require(from >= 0 && through >= from && through <= end, "Curve must fit within rows 0…" + std::to_string(end));
  return index < 0 ? s.lanes : s.patterns[index].lanes;
}

template <typename Lanes>
auto find(Lanes& lanes, const LaneAddress& ref) {
  return std::find_if(lanes.begin(), lanes.end(), [&](const Lane& l) { return l.target == ref.target; });
}

template <typename Points>
auto bounds(Points& points, double from, double through) {
  auto begin =
      std::lower_bound(points.begin(), points.end(), from, [](const Point& p, double row) { return p.row < row; });
  auto end = std::upper_bound(begin, points.end(), through, [](double row, const Point& p) { return row < p.row; });
  return std::pair{begin, end};
}

// Linear-time, bounded-error simplification. From each retained anchor, narrow
// the range of slopes consistent with all intervening samples. If a prospective
// endpoint falls outside the range, retain its predecessor and start again.
// For two linear pieces the maximum error is at one of the original vertices.
std::vector<Point> thin(const std::vector<Point>& points, double tolerance) {
  require(std::isfinite(tolerance) && tolerance >= 0, "Tolerance must be nonnegative");
  if (points.size() < 3) return points;
  std::vector<Point> kept;
  kept.reserve(points.size());
  const double inf = std::numeric_limits<double>::infinity();
  double lo = -inf, hi = inf;
  kept.push_back(points.front());
  for (std::size_t i = 1; i < points.size(); ++i) {
    const auto& prev = points[i - 1];
    const auto& point = points[i];
    if (prev.shape != Shape::Linear) {
      // A non-linear segment locks its endpoints. Equal holds need only their
      // first point, except at a boundary or when followed by another shape.
      if (prev.shape == Shape::Hold && point.shape == Shape::Hold && prev.value == point.value && i + 1 < points.size())
        continue;
      kept.push_back(point);
      lo = -inf;
      hi = inf;
      continue;
    }
    const double slope = (double(point.value) - kept.back().value) / (point.row - kept.back().row);
    if (slope < lo || slope > hi || !std::isfinite(slope)) {
      if (kept.back().row != prev.row) kept.push_back(prev);
      lo = -inf;
      hi = inf;
    }
    if (i + 1 == points.size() || point.shape != Shape::Linear) {
      kept.push_back(point);
      lo = -inf;
      hi = inf;
      continue;
    }
    const auto dx = point.row - kept.back().row;
    auto dy = double(point.value) - kept.back().value;
    lo = std::max(lo, (dy - tolerance) / dx);
    hi = std::min(hi, (dy + tolerance) / dx);
  }
  return kept;
}

bool discrete(const ParamInfo* info) {
  return info && (info->curve == Curve::Choice || info->curve == Curve::Toggle);
}
}  // namespace

CurveBlock copyCurve(const Song& song, const LaneAddress& lane, double from, double through, const ParamInfo* info) {
  auto& lanes = checkRange(song, lane, from, through);
  auto it = find(lanes, lane);
  require(it != lanes.end(), "No lane for " + lane.target);
  auto [begin, end] = bounds(it->points, from, through);
  require(begin != end, "No points in this selection");
  CurveBlock result;
  result.source = lane;
  if (info) result.info = *info;
  result.span = through - from;
  result.points.assign(begin, end);
  for (auto& p : result.points) p.row -= from;
  result.enabled = it->enabled;
  return result;
}
void pasteCurve(Song& song, const LaneAddress& dest, const ParamInfo* info, double at, const CurveBlock& block,
                bool replace, std::optional<double> span) {
  require(!block.points.empty(), "Copy automation points first");
  double length = span.value_or(block.span);
  require(std::isfinite(length) && length >= 0 && (length > 0 || block.span == 0), "Invalid curve length");
  const double through = at + length;
  auto& lanes = checkRange(song, dest, at, through);
  auto it = find(lanes, dest);
  const bool convert = block.source.target != dest.target;
  require(!convert || (block.info && info), "Both controls must be available to convert units");
  std::vector<Point> next;
  if (it != lanes.end()) {
    auto [begin, end] = bounds(it->points, at, through);
    require(replace || begin == end, "Destination contains points");
    next.reserve(it->points.size() + block.points.size());
    next.assign(it->points.begin(), begin);
  } else
    require(lanes.size() < kMaxLanes, "Too many automation lanes");
  for (auto p : block.points) {
    p.row = block.span == 0 ? at : std::lerp(at, through, p.row / block.span);
    require(next.empty() || next.back().row < p.row, "Pasted points would occupy the same row");
    if (convert) p.value = fromNormalized(*info, toNormalized(*block.info, clampValue(*block.info, p.value)));
    if (discrete(info)) p.shape = Shape::Hold;
    next.push_back(p);
  }
  if (it == lanes.end())
    lanes.push_back({dest.target, std::move(next), block.enabled});
  else {
    const auto [_, end] = bounds(it->points, at, through);
    next.insert(next.end(), end, it->points.end());
    it->points = std::move(next);
  }
}

int editCurve(Song& song, const LaneAddress& lane, const ParamInfo* info, double from, double through,
              CurveOptions options) {
  auto& lanes = checkRange(song, lane, from, through);
  auto it = find(lanes, lane);
  require(it != lanes.end(), "No lane for " + lane.target);
  auto& points = it->points;
  auto [begin, end] = bounds(points, from, through);
  require(begin != end, "No points in this selection");
  int count = static_cast<int>(end - begin);
  if (options.action == CurveEdit::Remove) {
    points.erase(begin, end);
    if (points.empty()) lanes.erase(it);
    return count;
  }
  std::vector<Point> edited(begin, end);
  switch (options.action) {
    case CurveEdit::Thin: {
      if (discrete(info))
        for (auto& p : edited) p.shape = Shape::Hold;
      edited = thin(edited, options.tolerance);
      count -= static_cast<int>(edited.size());
      break;
    }
    case CurveEdit::Reverse: {
      // Reflect points and the segment connecting each pair. Preserve the
      // outgoing interpolation of the last point into the unselected region.
      std::reverse(edited.begin(), edited.end());
      auto after = edited.front().shape;
      for (std::size_t i = 0; i < edited.size(); ++i) {
        auto& p = edited[i];
        p.row = from + (through - p.row);
        p.shape = i + 1 < edited.size() ? edited[i + 1].shape : after;
        require(i == 0 || p.row > edited[i - 1].row, "Reversed points would coincide");
      }
      break;
    }
    case CurveEdit::Shape:
      require(!discrete(info) || options.shape == Shape::Hold, "This control needs a hold curve");
      for (auto& p : edited) p.shape = options.shape;
      break;
    case CurveEdit::Scale:
      require(info, "No control available for scaling");
      require(std::isfinite(options.factor) && std::isfinite(options.offset), "Use finite factor and offset");
      for (auto& p : edited) {
        const auto value = static_cast<float>(p.value * options.factor + options.offset);
        require(std::isfinite(value) && clampValue(*info, value) == value,
                "Scaled value outside control range or invalid choice");
        p.value = value;
      }
      break;
    case CurveEdit::Remove:
      break;
  }
  auto last = std::copy(edited.begin(), edited.end(), begin);
  points.erase(last, end);
  return count;
}
}  // namespace ion
