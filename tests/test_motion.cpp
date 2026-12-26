#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include "studio/motion.h"

using namespace ion;

TEST_CASE("studio motion: breakpoints, turns and steps use inclusive lane coordinates") {
  const auto& pan = mixerParam(kPan);
  Motion spec{Wave::Triangle, -.75f, .25f, 2, .25};
  auto build = [&] { return drawMotion(nullptr, "track2.pan", pan, 8, .5, 4.5, spec, false).lane.points; };
  auto triangle = build();
  REQUIRE(triangle.size() == 5);
  CHECK(triangle.front().row == .5);
  CHECK(triangle.back() == Point{4.5, -.75f, Shape::Hold});
  CHECK(triangle[1] == Point{1, .25f, Shape::Linear});
  CHECK(laneValue(triangle, .75, 0) == -.25f);
  CHECK(laneValue(triangle, 2.5, 0) == -.75f);
  CHECK(laneValue(triangle, 3, 0) == .25f);
  spec.wave = Wave::Swell;
  auto swell = build();
  CHECK(swell[1].shape == Shape::Smooth);
  CHECK(laneValue(swell, .625, 0) == doctest::Approx(-.59375));
  spec.wave = Wave::Pump;
  auto pump = build();
  CHECK(pump[1] == Point{1, .25f, Shape::Hold});
  CHECK(laneValue(pump, 2.499, 0) == .25f);
  CHECK(laneValue(pump, 2.5, 0) == -.75f);
  CHECK(laneValue(pump, 4.5, 0) == .25f);
  spec.wave = Wave::Pulse;
  auto pulse = build();
  CHECK(laneValue(pulse, .999, 0) == -.75f);
  CHECK(laneValue(pulse, 1, 0) == .25f);
  spec.wave = Wave::Steps;
  spec.cycles = 3;
  auto steps = build();
  CHECK(laneValue(steps, 2.5, 0) == -.25f);
  CHECK(laneValue(steps, 4, 0) == .25f);
  spec.cycles = 1;
  CHECK(laneValue(build(), 4.499, 0) == -.75f);
  CHECK(laneValue(build(), 4.5, 0) == .25f);
  spec.wave = Wave::Ease;
  CHECK(build().size() == 2);
  CHECK(build().front().shape == Shape::Smooth);
}

TEST_CASE("studio motion: preserve disabled lanes and neighboring interpolation, protect prior edits") {
  Song song;
  song.lanes = {{"master.fader", {{1, -5}, {1.25, 1}, {3, -1, Shape::Smooth}, {5, 2}}, false}};
  auto old = song;
  Motion spec{Wave::Ramp, -16, -2, 1};
  const auto& fade = mixerParam(kFader);
  auto write = [&](bool replace) { applyMotion(song, {"", "master.fader"}, fade, 1.25, 3, spec, replace); };
  CHECK_THROWS(write(false));
  CHECK(song == old);
  CHECK_NOTHROW(write(true));
  REQUIRE(song.lanes.size() == 1);
  CHECK_FALSE(song.lanes[0].enabled);
  const auto& points = song.lanes[0].points;
  REQUIRE(points.size() == 19);
  CHECK(points.front() == old.lanes[0].points.front());
  CHECK(points.back() == old.lanes[0].points.back());
  CHECK(points[17] == Point{3, -2, Shape::Smooth});
  CHECK(points[9].value ==
        doctest::Approx(fromNormalized(fade, .5f * (toNormalized(fade, -16) + toNormalized(fade, -2)))));
  spec.knob = false;
  write(true);
  CHECK(laneValue(song.lanes.front().points, 2.125, 0) == -9);
  CHECK_NOTHROW(normalizeSong(song));
  CHECK(song.patterns.front().lanes.empty());
}

TEST_CASE("studio motion: frequency, steps, random and discrete controls") {
  const auto& freq = mixerParam(kHpFreq);
  Motion spec{Wave::Ramp, 20, 2000};
  auto draw = [&] { return drawMotion(nullptr, "track4.eq.hp.freq", freq, 16, 0, 12, spec, false).lane; };
  CHECK(laneValue(draw().points, 6, 0) == doctest::Approx(200.f));
  spec.knob = false;
  CHECK(laneValue(draw().points, 6, 0) == doctest::Approx(1010.f));
  spec = {Wave::Drift, 20, 2000, 4};
  auto drift = draw();
  CHECK(drift == draw());
  CHECK(drift.points.front().value == drift.points.back().value);
  spec.seed = 42;
  CHECK(drift != draw());
  spec.wave = Wave::Random;
  auto random = draw();
  REQUIRE(random.points.size() == 5);
  CHECK(random.points[3].value == random.points.back().value);
  for (const auto& p : random.points) CHECK(p.shape == Shape::Hold);
  auto gate = drawMotion(nullptr, "track1.mute", mixerParam(kMute), 16, 0, 16, {Wave::Swell, 0, 1, 8}, false);
  for (const auto& p : gate.lane.points) {
    CHECK(p.shape == Shape::Hold);
    CHECK((p.value == 0 || p.value == 1));
  }
  CHECK(laneValue(gate.lane.points, 7, 0) == 1);
  CHECK(laneValue(gate.lane.points, 8, 1) == 0);
}

TEST_CASE("studio motion: precision, bounded output and malformed requests") {
  auto draw = [](Motion spec, double from = 0, double through = 1) {
    return drawMotion(nullptr, "track1.pan", mixerParam(kPan), 1, from, through, spec, false);
  };
  Motion spec{Wave::Swell, -1, 1, 4};
  CHECK(draw(spec).added == 9);
  spec.cycles = 5;
  CHECK_THROWS(draw(spec));
  spec.cycles = 2;
  CHECK_THROWS(draw(spec, 1, 1));
  CHECK_THROWS(draw(spec, -.5, 1));
  CHECK_THROWS(draw(spec, 0, 2));
  CHECK_THROWS(draw(spec, std::nextafter(1., 0.), 1));
  CHECK_THROWS(draw(spec, std::numeric_limits<double>::quiet_NaN(), 1));
  spec.seed = 65536;
  CHECK_THROWS(draw(spec));
  spec.seed = 1;
  spec.split = 0;
  CHECK_THROWS(draw(spec));
  spec.split = .99;
  spec.b = 2;
  CHECK_THROWS(draw(spec));
  spec.b = 0;
  spec.wave = Wave::Ramp;
  CHECK_THROWS(draw(spec));
  CHECK_THROWS(waveByKey("invalid"));
  Song s;
  for (const auto& wave : waves) {
    const auto id = waveByKey(wave.key);
    CHECK(waveDetail(id).key == wave.key);
    applyMotion(s, {"01", "track1.fader"}, mixerParam(kFader), .125, 64, {id, 6, -26, wave.repeats ? 128 : 1, .01},
                true);
    REQUIRE_NOTHROW(normalizeSong(s));
    const auto& points = s.patterns.front().lanes.front().points;
    CHECK(points.size() <= 513);
    for (const auto& p : points) CHECK((p.value >= -26.0001 && p.value <= 6));
  }
}
