#include <doctest.h>

#include <algorithm>

#include "studio/scenes.h"
#include "studio/timeline.h"

using namespace ion;
namespace {
Song sourceLoop() {
  Song s;
  auto& p = s.patterns.front();
  p.rows = 8;
  p.notes = {{0, 0, 60}, {2, 0, -1}, {3, 1, 60}};
  p.clips = {{"click.wav", 1, 4, 2}};
  p.lanes = {{"track1.pan", {{0, -.3f}}},
             {"track3.pan", {{1, .4f}}},
             {"group1.fader", {{7, -4.f}}},
             {"master.trim", {{0, -2.f}}}};
  s.order = {{"01", "Probe", 3, 1, 97.5}, {"01", "Tail", 1, 0, 0}};
  s.lanes = {{"track4.pan", {{0, 0}, {9.5, .2f}, {16, .6f}, {24, .7f}, {32, 0}}}};
  s.cues = {{"c", "Check", "open", 16, 19}};
  s.clips = {{"absolute.wav", 2, 18, 4}};
  normalizeSong(s);
  return s;
}
ScenePlan layered() {
  ScenePlan plan;
  plan.occurrence = 1;
  plan.ripple = true;
  plan.items = {{"One", PatternTracks(1), 2, {}},
                {"All", ~PatternTracks{}, 1, "middle"},
                {"Two", PatternTracks(2), 1, {}},
                {"Empty", {}, 1, {}}};
  return plan;
}
}  // namespace

TEST_CASE("studio scenes: expand a pass with full, partial and empty copies") {
  auto s = sourceLoop();
  const auto saved = s;
  auto plan = layered();
  auto test = buildScenes(s, plan);
  CHECK(s == saved);
  const auto& next = test.song;
  REQUIRE(test.index == 1);
  REQUIRE(next.order.size() == 7);
  REQUIRE(next.patterns.size() == 5);
  CHECK(next.patterns.front() == s.patterns.front());
  CHECK(next.order.front().pattern == "01");
  CHECK(next.order[5].pattern == "01");
  CHECK(next.order.back() == s.order.back());
  CHECK(next.order[1] == Order{"02", "One", 2, 1, 97.5});
  CHECK(next.order[2] == Order{"middle", "All", 1, 1, 97.5});
  CHECK(next.order[3] == Order{"03", "Two", 1, 1, 97.5});
  auto& one = next.patterns[1];
  CHECK(one.notes == std::vector<Note>{{0, 0, 60}, {2, 0, -1}});
  CHECK(one.clips.empty());
  REQUIRE(one.lanes.size() == 3);
  CHECK(one.lanes[0].target == "track1.pan");
  auto& two = next.patterns[3];
  CHECK(two.notes == std::vector<Note>{{3, 1, 60}});
  CHECK(two.clips == s.patterns[0].clips);
  CHECK(two.lanes.size() == 2);
  auto& empty = next.patterns.back();
  CHECK(empty.notes.empty());
  CHECK(empty.clips.empty());
  REQUIRE(empty.lanes.size() == 2);
  CHECK(empty.lanes.front().target == "group1.fader");
  CHECK(empty.lanes.back().target == "master.trim");
  CHECK(next.totalRows() == 64);
  CHECK(compileTimeline(next)->count() == 64);
  REQUIRE(next.clips.size() == 1);
  CHECK(next.clips[0].row == s.clips[0].row + 32);  // it follows the pass it starts in
  const auto& points = next.lanes[0].points;
  REQUIRE(points.size() == 5);
  CHECK(points[1].row == 9.5);
  CHECK(points[2].row == 48);
  CHECK(points[3].row == 56);
  CHECK(points[4].row == 64);
  CHECK(next.cues[0].row == 48);
  CHECK(next.cues[0].end == 51);
  CHECK(test.automation.cuesMoved == 1);
  CHECK(test.automation.moved == 3);
}

TEST_CASE("studio scenes: link exact selections, honor named copies and follow an insertion") {
  auto s = sourceLoop();
  auto plan = layered();
  plan.occurrence = 0;
  plan.after = plan.link = true;
  plan.items.push_back({"Full again", PatternTracks(7), 1, {}});
  plan.items.push_back({"One again", PatternTracks(129), 1, {}});
  plan.items.push_back({"Lane", PatternTracks(4), 1, {}});
  auto test = buildScenes(s, plan);
  CHECK(test.index == 1);
  const auto& next = test.song;
  REQUIRE(next.order.size() == 9);
  REQUIRE(next.patterns.size() == 6);
  CHECK(next.order[0] == s.order[0]);
  CHECK(next.order[5].pattern == "01");
  CHECK(next.order[6].pattern == next.order[1].pattern);
  CHECK(next.order[7].pattern != next.order[4].pattern);
  CHECK(next.order[2].pattern == "middle");
  CHECK(next.cues == s.cues);
  CHECK(next.lanes[0].points.at(3).row == 88);
  CHECK(next.lanes[0].points.at(4).row == 96);
  plan.ripple = false;
  CHECK(buildScenes(s, plan).song.lanes == s.lanes);
}

TEST_CASE("studio scenes: one item, boundaries, repeats, invalid edits and a full pool") {
  auto s = sourceLoop();
  for (int occurrence : {0, 1, 2}) {
    ScenePlan single;
    single.items = {{"Only", PatternTracks(3), 2, {}}};
    single.occurrence = occurrence;
    single.ripple = true;
    auto test = buildScenes(s, single);
    CHECK(test.song.totalRows() == 40);
    CHECK(test.song.startRow(test.index) == s.startRow(0, occurrence));
    CHECK(test.song.lanes.front().points.back().row == 40);
    CHECK(test.song.cues.front().row == (occurrence < 2 ? 24 : 16));
  }
  auto fail = [&](auto edit) {
    auto p = layered();
    edit(p);
    CHECK_THROWS_AS(buildScenes(s, p), std::invalid_argument);
    CHECK(s == sourceLoop());
  };
  fail([](ScenePlan& p) { p.occurrence = 3; });
  fail([](ScenePlan& p) { p.after = true; });
  fail([](ScenePlan& p) { p.items.clear(); });
  fail([](ScenePlan& p) { p.items.resize(kMaxScenes + 1); });
  fail([](ScenePlan& p) { p.items[0].repeat = 65; });
  fail([](ScenePlan& p) { p.items[0].copy = "01"; });
  fail([](ScenePlan& p) { p.items[2].copy = "middle"; });
  fail([](ScenePlan& p) { p.items[0].label = std::string(97, 'a'); });
  while (s.patterns.size() < kMaxPatterns) {
    auto id = s.newId();
    s.patterns.emplace_back().id = id;
  }
  auto p = layered();
  CHECK_THROWS_AS(buildScenes(s, p), std::invalid_argument);
  p.items = {{"Link", ~PatternTracks{}, 3, {}}};
  p.link = true;
  CHECK(buildScenes(s, p).song.patterns == s.patterns);
}
