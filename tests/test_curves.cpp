#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <random>

#include "studio/curves.h"

using namespace ion;
namespace {
const LaneAddress pan{"01", "track1.pan"};
Song example() {
  Song s;
  s.patterns[0].lanes = {
      {pan.target,
       {{0, -1, Shape::Hold}, {1.125, -.5, Shape::Smooth}, {1.5, .5, Shape::Linear}, {3, 1, Shape::Hold}, {8, 0}}}};
  return s;
}
}  // namespace

TEST_CASE("studio curves: copy stretches relative points, protects existing data and translates units") {
  auto s = example();
  auto source = copyCurve(s, pan, 1, 3, &mixerParam(kPan));
  REQUIRE(source.points.size() == 3);
  CHECK(source.points[0].row == .125);
  auto initial = s;
  CHECK_THROWS(pasteCurve(s, pan, &mixerParam(kPan), 2, source));
  CHECK_THROWS(pasteCurve(s, pan, &mixerParam(kPan), 62.25, source, true));
  CHECK(s == initial);
  pasteCurve(s, pan, &mixerParam(kPan), 10, source, false, 4);
  auto& local = s.patterns[0].lanes.front().points;
  REQUIRE(local.size() == 8);
  CHECK(local[5] == Point{10.25, -.5f, Shape::Smooth});
  CHECK(local[6] == Point{11, .5f, Shape::Linear});
  CHECK(local[7] == Point{14, 1, Shape::Hold});
  pasteCurve(s, {"", "master.fader"}, &mixerParam(kFader), 62, source);
  auto global = s.lanes[0].points;
  CHECK(global.front().value == fromNormalized(mixerParam(kFader), .25f));
  CHECK(global[1].value == fromNormalized(mixerParam(kFader), .75f));
  CHECK(global.back().value == 6.f);
  CHECK(global.back().row == 64);
  pasteCurve(s, {"", "track3.mute"}, &mixerParam(kMute), 0, source);
  const auto& toggles = s.lanes.back().points;
  REQUIRE(toggles.size() == 3);
  CHECK(toggles[0] == Point{.125, 0, Shape::Hold});
  CHECK(toggles[1] == Point{.5, 1, Shape::Hold});
  CHECK(toggles[2] == Point{2, 1, Shape::Hold});
  CHECK_NOTHROW(normalizeSong(s));
}

TEST_CASE("studio curves: inclusive reversal moves outgoing shapes and range failures are atomic") {
  auto s = example();
  auto original = s;
  auto* info = &mixerParam(kPan);
  CHECK(editCurve(s, pan, info, 1, 3, {CurveEdit::Reverse}) == 3);
  auto& points = s.patterns[0].lanes[0].points;
  CHECK(points[1] == Point{1, 1, Shape::Linear});
  CHECK(points[2] == Point{2.5, .5f, Shape::Smooth});
  CHECK(points[3] == Point{2.875, -.5f, Shape::Hold});
  editCurve(s, pan, info, 1, 3, {CurveEdit::Reverse});
  CHECK(s == original);
  CHECK_THROWS(editCurve(s, pan, info, 1, 3, {CurveEdit::Scale, Shape::Linear, 0, 1, .1}));
  CHECK(s == original);
  editCurve(s, pan, info, 1, 3, {CurveEdit::Shape, Shape::Hold});
  editCurve(s, pan, info, 1, 3, {CurveEdit::Scale, Shape::Linear, 0, -1, 0});
  CHECK(points[1] == Point{1.125, .5f, Shape::Hold});
  CHECK(points[2] == Point{1.5, -.5f, Shape::Hold});
  CHECK(points[3] == Point{3, -1, Shape::Hold});
  CHECK(editCurve(s, pan, info, 0, 64, {CurveEdit::Remove}) == 5);
  CHECK(s.patterns[0].lanes.empty());
  CHECK_THROWS(copyCurve(s, pan, 1, 2, info));
}

TEST_CASE("studio curves: thinning keeps endpoints and changes no linear segment beyond the requested tolerance") {
  std::mt19937 rng(52);
  int removed = 0;
  for (int trial = 0; trial < 300; ++trial) {
    auto s = example();
    auto& points = s.patterns[0].lanes[0].points;
    points.clear();
    const auto count = 10 + rng() % 480;
    double tolerance = static_cast<double>(rng() % 64) / 1024.;
    for (size_t i = 0; i < count; ++i) {
      double row = (static_cast<double>(i) + static_cast<double>(rng() % 16) / 16.) / 8;
      auto value = .8 * std::sin(row / 4) + (static_cast<int>(rng() % 201) - 100) / 8192.;
      points.push_back({row, static_cast<float>(value), Shape::Linear});
    }
    auto original = points;
    removed += editCurve(s, pan, &mixerParam(kPan), 0, 64, {CurveEdit::Thin, Shape::Linear, tolerance});
    REQUIRE(points.front() == original.front());
    REQUIRE(points.back() == original.back());
    REQUIRE(points.size() <= original.size());
    for (const auto& p : original) REQUIRE(std::abs(p.value - laneValue(points, p.row, 0)) <= tolerance + 1e-6);
  }
  CHECK(removed > 30000);
}

TEST_CASE("studio curves: thinning preserves hold jumps, smooth segments and selection boundaries") {
  auto s = example();
  auto& points = s.patterns[0].lanes[0].points;
  points = {{0, -1},
            {1, -1, Shape::Hold},
            {2, -1, Shape::Hold},
            {3, .5, Shape::Hold},
            {4, .5, Shape::Smooth},
            {5, 1},
            {6, .5},
            {7, 0},
            {8, -1}};
  auto original = points;
  CHECK(editCurve(s, pan, &mixerParam(kPan), 1, 7, {CurveEdit::Thin}) == 2);
  for (int i = 0; i < 800; ++i)
    CHECK(laneValue(points, i / 100., 0) == doctest::Approx(laneValue(original, i / 100., 0)).epsilon(.00001));
  CHECK(points.front() == original.front());
  CHECK(points.back() == original.back());
}
