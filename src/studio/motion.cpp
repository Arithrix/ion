#include "studio/motion.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "studio/expression.h"

namespace ion {
namespace {
void require(bool ok, const char* why) {
  if (!ok) throw std::invalid_argument(why);
}

struct Knot {
  double x, value;  // fractions of time and of the distance from A to B
  Shape outgoing;
};
std::vector<Knot> knots(const Motion& spec) {
  std::vector<Knot> plan;
  const auto n = spec.cycles;
  const auto w = spec.wave;
  auto state = static_cast<uint32_t>(spec.seed) + 1;
  // Stable over platforms. Discard the first draws to give adjacent
  // seeds independent-looking first positions.
  auto draw = [&]() {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return double(state >> 8) / 16777215.;
  };
  for (int i = 0; i < 5; ++i) draw();
  for (int i = 0; i < n; ++i) {
    const double start = double(i) / n;
    const double turn = (i + spec.split) / n;
    switch (w) {
      case Wave::Ramp:
      case Wave::Ease:
        plan.push_back({0, 0, w == Wave::Ramp ? Shape::Linear : Shape::Smooth});
        break;
      case Wave::Triangle:
      case Wave::Swell:
      case Wave::Pulse:
      case Wave::Pump: {
        Shape segment = w == Wave::Triangle ? Shape::Linear : w == Wave::Pulse ? Shape::Hold : Shape::Smooth;
        plan.push_back({start, 0, segment});
        plan.push_back({turn, 1, w == Wave::Pump ? Shape::Hold : segment});
        break;
      }
      case Wave::Steps:
        plan.push_back({start, n > 1 ? double(i) / (n - 1) : 0, Shape::Hold});
        break;
      case Wave::Random:
        plan.push_back({start, draw(), Shape::Hold});
        break;
      case Wave::Drift:
        plan.push_back({start, draw(), Shape::Smooth});
        plan.push_back({(i + .5) / n, draw(), Shape::Smooth});
        break;
    }
  }
  double last = 1;
  if (w == Wave::Triangle || w == Wave::Swell || w == Wave::Drift) last = plan.front().value;
  if (w == Wave::Random) last = plan.back().value;
  plan.push_back({1, last, Shape::Hold});
  return plan;
}
}  // namespace

Wave waveByKey(std::string_view id) {
  for (std::size_t i = 0; i < waves.size(); ++i)
    if (waves[i].key == id) return static_cast<Wave>(i);
  throw std::invalid_argument("Unknown automation shape");
}
const WaveDetail& waveDetail(Wave shape) {
  return waves.at(static_cast<std::size_t>(shape));
}

MotionResult drawMotion(const Lane* current, const std::string& target, const ParamInfo& info, int rows, double from,
                        double through, const Motion& spec, bool replace) {
  const auto& detail = waveDetail(spec.wave);
  require(!target.empty() && (!current || current->target == target), "Select an automation target");
  require(rows > 0 && rows <= kMaxSongRows && 0 <= from && from < through && through <= rows,
          "Select two distinct rows inside this lane");
  require(spec.cycles >= 1 && spec.cycles <= 128 && (detail.repeats || spec.cycles == 1),
          "Use 1–128 cycles, or one for a ramp or ease");
  require(spec.split >= .01 && spec.split <= .99, "Set the turn between 1% and 99%");
  require(spec.seed >= 0 && spec.seed <= 65535, "Choose a seed in 0–65535");
  for (const auto v : {spec.a, spec.b})
    require(std::isfinite(v) && clampValue(info, v) == v,
            "Both endpoints must be legal control values, with whole numbers for switches and choices");

  const std::vector<Point> empty;
  const auto& old = current ? current->points : empty;
  auto begin = std::lower_bound(old.begin(), old.end(), from, [](const Point& p, double row) { return p.row < row; });
  auto end = std::upper_bound(begin, old.end(), through, [](double row, const Point& p) { return row < p.row; });
  require(replace || begin == end, "There are points in the range · enable Replace to continue");
  auto remove = static_cast<std::size_t>(end - begin);
  const auto limit = expressionKey(target) ? expressionCapacity(rows) : static_cast<std::size_t>(rows * 8 + 1);
  const auto retained = old.size() - remove;
  const auto plan = knots(spec);
  require(retained + plan.size() <= limit, "Lane point limit · reduce cycles or remove other points");

  // Only subdivide if the mapping cannot be represented exactly by native
  // lines or smoothstep. Share the remaining budget among moving segments,
  // keeping all turnarounds and step edges even on a very short pattern.
  const bool discrete = info.curve == Curve::Choice || info.curve == Curve::Toggle;
  const bool map = spec.knob && (info.curve == Curve::Log || info.curve == Curve::Fader);
  auto slopes = static_cast<std::size_t>(
      std::count_if(plan.begin(), plan.end(), [](const Knot& k) { return k.outgoing != Shape::Hold; }));
  int parts = 1;
  if (slopes && (map || discrete)) {
    const auto desired = discrete ? std::min(64, std::max(8, static_cast<int>(std::abs(spec.b - spec.a)) * 2)) : 16;
    parts = std::min(desired, 1 + static_cast<int>((limit - retained - plan.size()) / slopes));
  }
  MotionResult result{{target, {}, !current || current->enabled}, 0, remove};
  auto& output = result.lane.points;
  output.reserve(retained + plan.size() + slopes * (parts - 1));
  output.assign(old.begin(), begin);
  auto mapped = [&](double fraction) {
    if (fraction <= 0) return spec.a;
    if (fraction >= 1) return spec.b;
    const auto f = static_cast<float>(fraction);
    if (map)
      return clampValue(info,
                        fromNormalized(info, std::lerp(toNormalized(info, spec.a), toNormalized(info, spec.b), f)));
    return clampValue(info, std::lerp(spec.a, spec.b, f));
  };
  auto add = [&](double x, double v, Shape shape) {
    const auto row = std::lerp(from, through, x);
    require(output.empty() || row > output.back().row, "These points overlap · widen the range");
    output.push_back({row, mapped(v), discrete ? Shape::Hold : shape});
  };
  for (std::size_t i = 0; i + 1 < plan.size(); ++i) {
    auto left = plan[i], right = plan[i + 1];
    const int intervals = left.outgoing == Shape::Hold ? 1 : parts;
    for (int j = 0; j < intervals; ++j) {
      const double t = double(j) / intervals;
      const auto f = left.outgoing == Shape::Smooth ? t * t * (3 - 2 * t) : t;
      add(std::lerp(left.x, right.x, t), std::lerp(left.value, right.value, f),
          intervals == 1 ? left.outgoing : Shape::Linear);
    }
  }
  auto tail = end != begin && (end - 1)->row == through ? (end - 1)->shape : Shape::Hold;
  add(1, plan.back().value, tail);
  output.insert(output.end(), end, old.end());
  result.added = output.size() - retained;
  return result;
}

void applyMotion(Song& song, const LaneAddress& dest, const ParamInfo& info, double from, double through,
                 const Motion& spec, bool replace) {
  int pattern = dest.pattern.empty() ? -1 : song.index(dest.pattern);
  require(dest.pattern.empty() || pattern >= 0, "Unknown pattern");
  int rows = pattern < 0 ? song.totalRows() : song.patterns[pattern].rows;
  auto& list = pattern < 0 ? song.lanes : song.patterns[pattern].lanes;
  auto it = std::find_if(list.begin(), list.end(), [&](const Lane& l) { return l.target == dest.target; });
  require(it != list.end() || list.size() < kMaxLanes, "Too many automation lanes");
  auto result = drawMotion(it == list.end() ? nullptr : &*it, dest.target, info, rows, from, through, spec, replace);
  if (it == list.end())
    list.push_back(std::move(result.lane));
  else
    *it = std::move(result.lane);
}
}  // namespace ion
