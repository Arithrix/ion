#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/arrange.h"
#include "ui/app.h"

using namespace ion;
namespace {
Song fixture() {
  Song s;
  auto& p = s.patterns[0];
  p.rows = 4;
  p.lanes = {{"master.fader", {{0, -6}, {2.25, -8}}}};
  s.order = {{"01", "First", 2}, {"01", "Middle", 1}, {"01", "Last", 3}};
  s.lanes = {{"track1.pan",
              {{0, .1f}, {3.5, .2f, Shape::Smooth}, {4, .3f}, {7, .4f}, {8, .5f}, {12, .6f}, {21.75, .7f}, {24, .8f}},
              false}};
  normalizeSong(s);
  return s;
}
std::vector<double> positions(const Song& s) {
  std::vector<double> result;
  for (const auto& p : s.lanes.at(0).points) result.push_back(p.row);
  return result;
}
struct ArrangeRig {
  Config config;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{
      *m,
      Paths::under(std::filesystem::temp_directory_path() / ("studio-order-" + std::to_string(std::random_device{}()))),
      config};
  ArrangeRig() {
    s.newProject("Edit");
    std::string error;
    REQUIRE(s.setSong(fixture(), "seed", error));
    s.commitEdit();
  }
  ~ArrangeRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  std::string keys(const std::vector<std::string>& input) {
    return ui::snapshot(s, *m, ui::ScreenId::Arrange, 80, 24, false, false, 0, input);
  }
};
}  // namespace

TEST_CASE("studio arrangement: linked sections carry their own global curves across inserts, resizes and deletions") {
  const auto before = fixture();
  auto after = before;
  after.order.insert(after.order.begin() + 1, Order{"01", "New", 3});
  auto report = followSections(before, after, {SectionEdit::Insert, 1});
  CHECK(report.moved == 4);
  CHECK(report.removed == 0);
  CHECK(positions(after) == std::vector<double>{0, 3.5, 4, 7, 20, 24, 33.75, 36});
  CHECK_FALSE(after.lanes[0].enabled);
  CHECK(after.patterns == before.patterns);
  CHECK(after.lanes[0].points[1].shape == Shape::Smooth);
  normalizeSong(after);
  auto recovered = after;
  recovered.order.erase(recovered.order.begin() + 1);
  followSections(after, recovered, {SectionEdit::Remove, 1});
  CHECK(recovered == before);

  after = before;
  after.order.erase(after.order.begin());
  report = followSections(before, after, {SectionEdit::Remove, 0});
  CHECK(report.removed == 4);
  CHECK(positions(after) == std::vector<double>{0, 4, 13.75, 16});
  after = before;
  after.patterns[0].rows = 3;
  report = followSections(before, after);
  CHECK(report.removed == 2);
  CHECK(positions(after) == std::vector<double>{0, 3, 6, 9, 16.75, 18});
  normalizeSong(after);
  after = before;
  after.patterns[0].rows = 6;
  report = followSections(before, after);
  CHECK(report.removed == 0);
  CHECK(positions(after) == std::vector<double>{0, 3.5, 6, 9, 12, 18, 31.75, 36});
  after = before;
  after.order[0].repeat = 1;
  report = followSections(before, after);
  CHECK(report.removed == 2);
  CHECK(positions(after) == std::vector<double>{0, 3.5, 4, 8, 17.75, 20});
}

TEST_CASE("studio arrangement: 1024 block moves preserve section identity, endpoint and fractional rows") {
  std::mt19937 rng(0x4903);
  Song original;
  original.patterns[0].rows = 3;
  original.order.clear();
  original.lanes = {{"track1.pan", {}}};
  for (int i = 0; i < 30; ++i) {
    const int reps = 1 + static_cast<int>(rng() % 4);
    auto pos = original.totalRows();
    original.order.push_back({"01", std::to_string(i), reps});
    for (int n = 0; n < reps; ++n)
      original.lanes[0].points.push_back({pos + n * 3 + 1.125, static_cast<float>(i * 10 + n) / 512, Shape::Hold});
  }
  original.lanes[0].points.push_back({static_cast<double>(original.totalRows()), -1});
  normalizeSong(original);
  for (int trial = 0; trial < 1024; ++trial) {
    auto after = original;
    const int len = 1 + static_cast<int>(rng() % 30);
    const int start = static_cast<int>(rng() % static_cast<unsigned>(31 - len));
    const int to = static_cast<int>(rng() % static_cast<unsigned>(31 - len));
    auto it = after.order.begin() + start;
    std::vector<Order> block(it, it + len);
    after.order.erase(it, it + len);
    after.order.insert(after.order.begin() + to, block.begin(), block.end());
    auto report = followSections(original, after, {SectionEdit::Move, start, len, to});
    REQUIRE(report.removed == 0);
    int pos = 0;
    std::size_t point = 0;
    for (const auto& section : after.order) {
      for (int r = 0; r < section.repeat; ++r) {
        const auto& p = after.lanes.at(0).points.at(point++);
        REQUIRE(p.row == pos + 1.125);
        REQUIRE(p.value == static_cast<float>(std::stoi(section.label) * 10 + r) / 512);
        pos += 3;
      }
    }
    CHECK(after.lanes[0].points.back().row == pos);
    CHECK(after.lanes[0].points.back().value == -1);
  }
}

TEST_CASE("studio arrangement: interactive ripple is reversible and can be disabled") {
  ArrangeRig r;
  const auto before = r.s.song();
  CHECK(r.keys({"n"}).find("Curves follow sections") != std::string::npos);
  CHECK(positions(r.s.song()) == std::vector<double>{0, 3.5, 4, 7, 12, 16, 25.75, 28});
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == before);
  CHECK(r.keys({"k", "n"}).find("Curves at fixed rows") != std::string::npos);
  CHECK(positions(r.s.song()) == positions(before));
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == before);
  r.keys({"x"});
  CHECK(positions(r.s.song()) == std::vector<double>{0, 4, 13.75, 16});
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == before);
}

TEST_CASE("studio arrangement: targeted agent move, resize and remove can ripple in one batch") {
  ArrangeRig r;
  using json = nlohmann::json;
  applyEdit(r.s, json::parse(R"({"ops":[{"op":"order","action":"move","index":0,"to":2,"ripple":true},
      {"op":"pattern","pattern":"01","rows":6,"ripple":true},
      {"op":"order","action":"remove","index":1,"ripple":true}]})"));
  auto current = r.s.song();
  REQUIRE(current.order.size() == 2);
  CHECK(current.order.front().label == "Middle");
  CHECK(current.order.back().label == "First");
  CHECK(positions(current) == std::vector<double>{0, 6, 9.5, 12, 15, 18});
  CHECK(current.lanes[0].points.front().value == .5f);
  CHECK_THROWS(applyEdit(r.s, json::parse(R"({"ops":[{"op":"order","action":"move","index":0,"to":3}]})")));
  CHECK_THROWS(applyEdit(r.s, json::parse(R"({"ops":[{"op":"order","action":"remove","index":0,"ripple":1}]})")));
  CHECK_THROWS(applyEdit(r.s, json::parse(R"({"ops":[{"op":"order","action":"remove","index":0}]})")));
  CHECK(r.s.song() == current);
}

TEST_CASE("studio arrangement: copy, clone and unlink keep each group's internal references") {
  auto before = fixture();
  auto links = editSections(before, SectionAction::Copy, 0, 2, 2, true).song;
  CHECK(links.patterns == before.patterns);
  CHECK(links.order.size() == 5);
  CHECK(links.order[0] == links.order[2]);
  CHECK(links.order[1] == links.order[3]);
  CHECK(positions(links) == std::vector<double>{0, 3.5, 4, 7, 8, 12, 15.5, 16, 19, 20, 24, 33.75, 36});
  auto cloned = editSections(before, SectionAction::Clone, 0, 2, 2, true).song;
  CHECK(cloned == editSections(links, SectionAction::Unlink, 2, 2, 0, true).song);
  REQUIRE(cloned.patterns.size() == 2);
  REQUIRE(cloned.order.size() == 5);
  CHECK(cloned.patterns[0].lanes == cloned.patterns[1].lanes);
  CHECK(cloned.order[2].pattern == cloned.order[3].pattern);
  CHECK(cloned.order[2].pattern != cloned.order[0].pattern);
  CHECK(positions(cloned) == positions(links));
  auto removed = editSections(links, SectionAction::Remove, 2, 2, 0, true).song;
  CHECK(removed == before);
  CHECK_THROWS_AS(editSections(before, SectionAction::Remove, 0, 3, 0, true), std::invalid_argument);
  CHECK_THROWS_AS(editSections(before, SectionAction::Move, 2, 1, 3, true), std::invalid_argument);
}

TEST_CASE("studio arrangement: terminal block selection, cut, linked paste, independent paste and undo") {
  ArrangeRig r;
  auto initial = r.s.song();
  const auto selected = r.keys({"z", "Down"});
  CHECK(selected.find("1–2 · 12 rows") != std::string::npos);
  r.keys({"z", "Down", "ShiftDown"});
  CHECK(r.s.song() == editSections(initial, SectionAction::Move, 0, 2, 1, true).song);
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == initial);
  r.keys({"z", "Down", "y", "End", "V"});
  CHECK(r.s.song() == editSections(initial, SectionAction::Copy, 0, 2, 3, true).song);
  CHECK_FALSE(r.s.undo().empty());
  r.keys({"z", "Down", "y", "End", "K"});
  CHECK(r.s.song() == editSections(initial, SectionAction::Clone, 0, 2, 3, true).song);
  CHECK_FALSE(r.s.undo().empty());
  r.keys({"z", "Down", "^X", "V"});
  CHECK(r.s.song() == editSections(initial, SectionAction::Move, 0, 2, 1, true).song);
  CHECK_FALSE(r.s.undo().empty());
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == initial);
  auto longer = initial;
  longer.patterns[0].rows = 10;
  CHECK_THROWS_AS(editSections(longer, SectionAction::Copy, 0, 1, 0, true, &initial), std::invalid_argument);
  CHECK_NOTHROW(editSections(longer, SectionAction::Clone, 0, 1, 0, true, &initial));
}

TEST_CASE("studio arrangement: terminal and agent section operations agree") {
  ArrangeRig a, b;
  a.keys({"z", "Down", "d"});
  using json = nlohmann::json;
  applyEdit(b.s, json::parse(R"({"ops":[{"op":"sections","action":"clone","index":0,"count":2,"ripple":true}]})"));
  CHECK(a.s.song() == b.s.song());
  REQUIRE(b.s.song().order.size() == 5);
  a.keys({"z", "Down", "ShiftDown"});
  applyEdit(b.s,
            json::parse(R"({"ops":[{"op":"sections","action":"move","index":0,"count":2,"to":1,"ripple":true}]})"));
  CHECK(a.s.song() == b.s.song());
  CHECK_THROWS(
      applyEdit(b.s, json::parse(R"({"ops":[{"op":"sections","action":"unlink","index":0,"count":2,"to":1}]})")));
  CHECK_THROWS(applyEdit(b.s, json::parse(R"({"ops":[{"op":"sections","action":"move","index":0,"count":2}]})")));
  CHECK(a.s.song() == b.s.song());
}

TEST_CASE("studio arrangement: isolating any repeat preserves the timeline and leaves an independent pattern") {
  auto before = fixture();
  before.patterns[0].clips.push_back(Clip{"take-a.wav"});
  before.order[2].bpm = 131.5;
  before.order[2].transpose = -3;
  normalizeSong(before);
  for (int i = 0; i < 3; ++i) {
    for (int repeat = 0; repeat < before.order[i].repeat; ++repeat) {
      Song current = before;
      const int at = isolateRepeat(current, i, repeat);
      normalizeSong(current);
      CHECK(current.startRow(at) == before.startRow(i, repeat));
      CHECK(current.lanes == before.lanes);
      CHECK(current.totalRows() == before.totalRows());
      CHECK(current.order[at].pattern != "01");
      CHECK(current.order[at].repeat == 1);
      CHECK(current.order[at].label == before.order[i].label);
      CHECK(current.order[at].bpm == before.order[i].bpm);
      CHECK(current.order[at].transpose == before.order[i].transpose);
      REQUIRE(current.patterns.size() == 2);
      CHECK(current.patterns[0] == before.patterns[0]);
      CHECK(current.patterns[1].lanes == before.patterns[0].lanes);
      CHECK(current.patterns[1].clips == before.patterns[0].clips);
      CHECK(current.order[at].pattern == current.patterns[1].id);
      CHECK(std::count_if(current.order.begin(), current.order.end(), [](auto& o) { return o.pattern != "01"; }) == 1);
      Song snapshot = current;
      CHECK(isolateRepeat(current, at, 0) == at);
      CHECK(current == snapshot);
    }
  }
  auto unchanged = before;
  CHECK_THROWS_AS(isolateRepeat(unchanged, 2, 3), std::invalid_argument);
  CHECK_THROWS_AS(isolateRepeat(unchanged, -1, 0), std::invalid_argument);
  CHECK(unchanged == before);
}

TEST_CASE("studio arrangement: editor and agent can personalize a single repetition") {
  ArrangeRig a, b;
  auto initial = a.s.song();
  a.keys({"End", "]", "e"});
  using json = nlohmann::json;
  applyEdit(b.s, json::parse(R"({"ops":[{"op":"order","action":"isolate","index":2,"occurrence":1}]})"));
  CHECK(a.s.song() == b.s.song());
  auto after = a.s.song();
  REQUIRE(after.order.size() == 5);
  CHECK(after.order[3].pattern != "01");
  CHECK_FALSE(a.s.undo().empty());
  CHECK(a.s.song() == initial);
  ui::snapshot(a.s, *a.m, ui::ScreenId::Tracker, 80, 24, false, false, 0, {"u"});
  CHECK(isolateRepeat(initial, 0, 0) == 0);
  CHECK(a.s.song() == initial);
  CHECK_THROWS(applyEdit(b.s, json::parse(R"({"ops":[{"op":"order","action":"isolate","index":2,"occurrence":1}]})")));
  CHECK(after == b.s.song());
}
