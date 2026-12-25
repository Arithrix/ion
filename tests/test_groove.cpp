#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

#include "studio/groove.h"
#include "studio/groove_json.h"

using namespace ion;
using nlohmann::json;

TEST_CASE("studio groove: trim a take while keeping the stagger, gate and velocity spread of chords") {
  Pattern p;
  p.notes = {{1, 0, 48, 93, .75, .79, 70, 3},
             {1, 0, 60, 100, 2, .885},
             {1, 1, 72, 87, .5, .893},
             {2, 0, 65, 99, .5, .4},
             {3, 0, -1},
             {4, 0, 60, 97, 2, .111}};
  auto original = p;
  GrooveRange r{0, 0, 1, 4, {}};
  Groove g;
  auto out = applyGroove(p, r, 4, g);
  CHECK(p == original);
  CHECK(out.attacks == 2);
  CHECK(out.changed == 3);
  REQUIRE(out.notes.size() == p.notes.size());
  CHECK(out.notes[0] == p.notes[2]);
  CHECK(out.notes[1] == Note{2, 0, 48, 93, .75, 0, 70, 3});
  CHECK(out.notes[2].delay == 0);
  CHECK(out.notes[3].delay == doctest::Approx(.095));
  CHECK(out.notes[4] == p.notes[4]);
  CHECK(out.notes[5] == p.notes[5]);
  g.strength = 0;
  CHECK(applyGroove(p, r, 4, g).notes == p.notes);
  g.strength = 50;
  CHECK(applyGroove(p, r, 4, g).preview[0].after.delay == doctest::Approx(.895));
  g.strength = 100;
  g.group = 0;
  CHECK(applyGroove(p, r, 4, g).attacks == 3);
  g.group = 15;
  g.steps = {{}, {10, 76, 1}};
  g.accent = g.length = 100;
  out = applyGroove(p, r, 4, g);
  const auto& first = out.preview[0].after;
  const auto& second = out.preview[1].after;
  CHECK(first.velocity == 69);
  CHECK(second.velocity == 76);
  CHECK(first.gate == .375);
  CHECK(second.gate == 1);
  CHECK(first.delay == doctest::Approx(.1));
  CHECK(second.delay == doctest::Approx(.195));
}

TEST_CASE("studio groove: learn per-attack medians and preserve unused divisions") {
  Pattern p;
  p.notes = {{0, 0, 50, 94, .5, .11},   {0, 0, 60, 110, 1, .19}, {1, 0, -1},
             {4, 0, 50, 94, 1.25, .09}, {4, 1, 50, 120, .5, 0},  {8, 0, 50, 127, 5, .45},
             {11, 0, 60, 75, .9, .8},   {13, 0, 50, 80, .3, .31}};
  auto steps = learnGroove(p, {0, 0, 0, 11, {}}, 4, 4, 4, 15);
  REQUIRE(steps.size() == 4);
  CHECK(steps[0].observations == 3);
  CHECK(steps[0].shift == doctest::Approx(11));
  CHECK(steps[0].velocity == 110);
  CHECK(steps[0].gate == 1.25);
  CHECK_FALSE(steps[1].present);
  CHECK_FALSE(steps[2].present);
  CHECK_FALSE(steps[3].present);
  auto two = learnGroove(p, {0, 0, 0, 8, {}}, 4, 4, 4, 15);
  CHECK(two.front().shift == doctest::Approx(10));
  CHECK(two.front().velocity == 102);
  Groove g;
  g.steps = steps;
  g.accent = g.length = 50;
  auto out = applyGroove(p, {0, 0, 12, 16, {}}, 4, g);
  CHECK(out.changed == 0);
  CHECK(out.notes == p.notes);
  auto negative = learnGroove(p, {0, 0, 11, 12, {}}, 4, 4, 4, 15);
  CHECK(negative[1].shift == doctest::Approx(-20));
}

TEST_CASE("studio groove: triplet snap, block edges, swing and per-key filtering") {
  Pattern p;
  p.notes = {{0, 0, 48, 93, .75, .02}, {1, 0, 48, 93, .75, .24}, {1, 0, 50, 90, .75, .27}, {3, 0, 48, 93, .75, .99}};
  GrooveRange r{0, 0, 0, 4, {48}};
  Groove g;
  g.divisions = 3;
  auto out = applyGroove(p, r, 4, g);
  CHECK(out.limited == 1);
  CHECK(out.preview[1].after.delay == doctest::Approx(1. / 3.));
  CHECK(out.preview[2].after.row == 3);
  CHECK(out.preview[2].after.delay < 1);
  CHECK(out.notes[1] == p.notes[2]);
  g.offset = -15;
  g.swing = 25;
  out = applyGroove(p, r, 4, g);
  CHECK(out.limited == 2);
  CHECK(out.preview.front().after.delay == 0);
  CHECK(out.preview[1].after.delay == doctest::Approx(1. / 3. + 4. / 30.));
  g.divisions = 4;
  g.strength = 0;
  g.offset = 100;
  g.group = 50;
  r.pitches.clear();
  out = applyGroove(p, r, 4, g);
  CHECK(out.preview[1].after.row == 2);
  CHECK(out.preview[2].after.row == 2);
}

TEST_CASE("studio groove: protect repeated keys, explicit cuts and the cell budget") {
  Pattern p;
  GrooveRange r{0, 0, 0, 8, {}};
  Groove g;
  p.notes = {{1, 0, 48}, {1, 0, 48, 96, .3, .1}};
  CHECK_THROWS_AS(applyGroove(p, r, 4, g), std::invalid_argument);
  g.strength = 80;
  CHECK(applyGroove(p, r, 4, g).changed == 1);
  g.strength = 100;
  p.notes = {{0, 0, 48, 96, .9, .75}, {1, 0, -1}};
  CHECK_THROWS_AS(applyGroove(p, r, 4, g), std::invalid_argument);
  p.notes = {{0, 0, -1, 96, .9, .2}, {0, 0, 48, 96, .9, .25}};
  CHECK_THROWS_AS(applyGroove(p, r, 4, g), std::invalid_argument);
  p.notes = {{0, 0, -1}, {0, 0, 48, 96, .9, .25}};
  CHECK(applyGroove(p, r, 4, g).changed == 1);
  p.notes = {{0, 0, 48, 96, .9, .8}};
  for (int i = 0; i < 16; ++i) p.notes.push_back({1, 0, 64 + i});
  CHECK_THROWS_AS(applyGroove(p, r, 4, g), std::invalid_argument);
  p.notes.pop_back();
  CHECK(applyGroove(p, r, 4, g).changed == 1);
  CHECK_THROWS_AS(learnGroove(p, r, 4, 4, 385, 0), std::invalid_argument);
  CHECK_THROWS_AS(learnGroove(p, r, 4, 4, 0, 0), std::invalid_argument);
  CHECK_THROWS_AS(learnGroove(p, r, 4, 0, 4, 0), std::invalid_argument);
  r.pitches = {60, 60};
  CHECK_THROWS_AS(applyGroove(p, r, 4, g), std::invalid_argument);
}
TEST_CASE("studio groove: reproducible variation, independent tracks, multi-track selection and limits") {
  Pattern p;
  p.rows = 512;
  for (int row = 0; row < 512; ++row) {
    for (int t = 0; t < 8; ++t) {
      p.notes.push_back({row, t, 60, 1, .1, .25});
      p.notes.push_back({row, t, 72, 127, 2, .33});
    }
  }
  GrooveRange r{0, 7, 0, 512, {}};
  Groove g;
  g.strength = 0;
  g.dynamics = 64;
  g.jitter = 19;
  auto altered = applyGroove(p, r, 4, g);
  CHECK(altered.attacks == 4096);
  CHECK(altered.notes == applyGroove(p, r, 4, g).notes);
  CHECK(altered.limited == 0);
  r.track = 7;
  auto single = applyGroove(p, r, 4, g);
  for (size_t i = 0; i < single.notes.size(); ++i) {
    const auto& n = altered.notes[i];
    CHECK(single.notes[i] == (n.track == 7 ? n : p.notes[i]));
    CHECK(n.row == p.notes[i].row);
    CHECK(n.velocity >= 1);
    CHECK(n.velocity <= 127);
    CHECK(std::abs(n.delay - p.notes[i].delay) <= .19000001);
    if (i % 2) CHECK(n.delay - altered.notes[i - 1].delay == doctest::Approx(.08));
  }
  ++g.seed;
  CHECK(single.notes != applyGroove(p, r, 4, g).notes);
}

TEST_CASE("studio groove: return a reusable template and apply without changing its source") {
  Song song;
  auto& p = song.patterns[0];
  p.notes = {{1, 0, 48, 97, .75, .2}, {1, 1, 48, 85, 1, .4}};
  json src = {{"pattern", "01"}, {"track", 1}, {"cycle", 4}};
  auto report = grooveReport(song, src);
  REQUIRE(report["steps"].size() == 4);
  CHECK(report["steps"][0].is_null());
  CHECK(report["steps"][1]["velocity"] == 97);
  CHECK(report["observations"] == json::array({0, 1, 0, 0}));
  auto op = json{{"op", "groove"}, {"pattern", "01"}, {"track", 2}, {"accent", 100}, {"length", 100}};
  auto learned = song;
  auto fixed = song;
  op["source"] = report["source"];
  grooveEdit(learned, op);
  op["steps"] = report["steps"];
  CHECK_THROWS_AS(grooveEdit(fixed, op), std::invalid_argument);
  op.erase("source");
  grooveEdit(fixed, op);
  CHECK(learned == fixed);
  CHECK(learned.patterns[0].notes.front() == p.notes.front());
  auto n = learned.patterns[0].notes.back();
  CHECK(n.velocity == 97);
  CHECK(n.delay == doctest::Approx(.2));
  CHECK(n.gate == .75);
  CHECK(readSong(writeSong(learned)) == learned);
}
