#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "engine/drum/drum_engine.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/note_grid.h"
#include "ui/app.h"

using namespace ion;
using json = nlohmann::json;

namespace {
struct GridRig {
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("ion-grid-" + std::to_string(std::random_device{}()));
  Session s{*m, Paths::under(path), cfg};
  GridRig() { s.newProject("Grid"); }
  void set(Song song) {
    std::string error;
    REQUIRE(s.setSong(std::move(song), "Source", error));
    s.commitEdit();
  }
  ~GridRig() { std::filesystem::remove_all(path); }
  auto view(const std::vector<std::string>& keys, int track = 0, int width = 80, int height = 24) {
    return ui::snapshot(s, *m, ui::ScreenId::Tracker, width, height, false, false, track, keys);
  }
};

Song source() {
  Song song;
  auto& p = song.patterns[0];
  p.rows = 12;
  // Timing and edit fixtures on silent strips.
  p.notes = {{0, 0, 60, 90, 1.25, .25, 81, 3}, {0, 0, 60, 110, .75, .5}, {0, 0, 64}, {1, 0, -1}, {0, 1, 60}};
  normalizeSong(song);
  return song;
}
}  // namespace

TEST_CASE("studio grid: changed keys, duplicate pad triggers, unassigned notes and unused strips stay accessible") {
  Song s = source();
  const auto& p = s.patterns[0];
  const std::array<int, 5> pads{62, 75, 62, 0, 127};
  auto kit = gridAxis(p, 0, 2, s.harmony, GridLayout::Kit, pads);
  REQUIRE(kit.lanes.size() == 4);
  CHECK(kit.hiddenPads == 1);
  CHECK(kit.lanes[0].key == 60);
  CHECK(kit.lanes[0].pads == std::vector<int>{0, 2});
  CHECK(kit.lanes[1].key == 73);
  CHECK(kit.lanes[2].key == 125);
  CHECK(kit.lanes[3].key == 64);
  CHECK(kit.lanes[3].pads.empty());
  CHECK(kit.nearest(0) == 0);
  CHECK(kit.nearest(76) == 1);
  CHECK(kit.index[65] == -1);
  for (int offset = -48; offset <= 48; ++offset) {
    for (auto mode : {GridLayout::Piano, GridLayout::Scale, GridLayout::Used, GridLayout::Kit}) {
      auto axis = gridAxis(p, 0, offset, s.harmony, mode, pads);
      for (const auto& n : p.notes)
        if (n.track == 0 && n.note != -1) {
          REQUIRE(axis.index[n.note] >= 0);
          CHECK(axis.lanes[axis.index[n.note]].key == n.note);
        }
      for (int i = 0; i < static_cast<int>(axis.lanes.size()); ++i) {
        auto& lane = axis.lanes[i];
        CHECK(axis.index[lane.key] == i);
        for (int pad : lane.pads) CHECK(lane.key + offset == pads[pad]);
        const auto& steps = scaleFor(s.harmony.scale).steps;
        CHECK(lane.inKey == (std::find(steps.begin(), steps.end(), (lane.key + offset + 48) % 12) != steps.end()));
      }
    }
  }
  auto empty = gridAxis(p, 7, 0, s.harmony, GridLayout::Used, {}, 0);
  REQUIRE(empty.lanes.size() == 1);
  CHECK(empty.index[0] == 0);
}

TEST_CASE("studio grid: a delayed attack can move alone without touching other keys or cuts") {
  auto s = source();
  auto& p = s.patterns[0];
  auto original = p;
  auto axis = gridAxis(p, 0, 0, s.harmony, GridLayout::Piano);
  const int lane = axis.index[60];
  const GridBox one{0, 0, 1, lane, lane, 1};
  const auto capture = copyGrid(p, axis, one);
  REQUIRE(capture.notes.size() == 1);
  CHECK(capture.notes[0].note.delay == .5);
  CHECK_THROWS(pasteGrid(p, axis, capture, 0, 0, lane));
  CHECK_THROWS(moveGrid(p, axis, one, -1, 0));
  CHECK_THROWS(moveGrid(p, axis, one, 12, 1));
  CHECK_THROWS(moveGrid(p, axis, one, 0, 128));
  CHECK(p == original);
  moveGrid(p, axis, one, 1, 0);
  const auto& shifted = p.notes.back();
  CHECK(shifted.row == 1);
  CHECK(shifted.velocity == 110);
  CHECK(shifted.delay == .5);
  moveGrid(p, axis, {0, 1, 2, lane, lane}, -1, 0);
  CHECK(p == original);
  auto both = copyGrid(p, axis, {0, 0, 3, lane, lane});
  REQUIRE(both.notes.size() == 2);
  eraseGrid(p, axis, {0, 0, 3, lane, lane});
  CHECK(p.notes.size() == 3);
  CHECK(p.notes.back().note == -1);
  pasteGrid(p, axis, both, 0, 0, lane);
  CHECK(p == original);
  CHECK_THROWS(eraseGrid(p, axis, {0, 1, 2, -1, lane}));
  CHECK_THROWS(eraseGrid(p, axis, {0, 0, 1, lane, lane + 1, 1}));
  CHECK(p == original);
}

TEST_CASE("studio grid: overlapping moves preserve the exact source and stop at occupied attacks") {
  std::mt19937 rnd(495);
  for (int attempt = 0; attempt < 200; ++attempt) {
    Song s;
    auto& p = s.patterns[0];
    int key = 5 + static_cast<int>(rnd() % 118);
    for (int row = 0; row < 20; ++row)
      p.notes.push_back({row, 2, key, 1 + static_cast<int>(rnd() % 127), .5, .013 * int(rnd() % 73), int(rnd() % 101),
                         1 + int(rnd() % 16)});
    // Force one exact collision. Distinct delays allow two hits at the same pitch.
    p.notes[15].delay = p.notes[14].delay;
    auto axis = gridAxis(p, 2, 0, s.harmony, GridLayout::Piano);
    const auto original = p;
    const int i = axis.index[key];
    CHECK_THROWS(moveGrid(p, axis, {2, 0, 15, i, i}, 1, 0));
    CHECK(p == original);
    int n = 1 + int(rnd() % 12);
    moveGrid(p, axis, {2, 0, 20, i, i}, n, 0);
    CHECK(p.notes.front().row == n);
    CHECK(p.notes.back().row == 19 + n);
    moveGrid(p, axis, {2, n, n + 20, i, i}, -n, 0);
    CHECK(p == original);
    normalizeSong(s);
    CHECK(p == original);
  }
}

TEST_CASE("studio grid: pad moves follow reassigned lanes across independent kits") {
  auto s = source();
  auto& p = s.patterns[0];
  auto k1 = gridAxis(p, 0, 0, s.harmony, GridLayout::Kit, std::array{60, 64, 34});
  auto k2 = gridAxis(p, 2, -1, s.harmony, GridLayout::Kit, std::array{30, 31, 75});
  const auto block = copyGrid(p, k1, {0, 0, 1, 0, 1});
  pasteGrid(p, k2, block, 2, 3, 1);
  auto ids = gridIndices(p, k2, {2, 3, 4, 1, 2});
  REQUIRE(ids.size() == 3);
  CHECK(p.notes[ids.front()].note == 76);
  CHECK(p.notes[ids.back()].note == 32);
  auto before = p;
  CHECK_THROWS(pasteGrid(p, k2, block, 3, 0, 2));
  CHECK(p == before);
  CHECK_THROWS(moveGrid(p, k2, {2, 3, 4, 1, 2}, 0, 1));
  CHECK(p == before);
  normalizeSong(s);
}

TEST_CASE("studio grid: an agent can isolate a chord voice and move it without moving releases") {
  GridRig r;
  r.set(source());
  auto run = [&](json op) { applyEdit(r.s, {{"ops", json::array({op})}}); };
  json range{{"op", "copy"}, {"pattern", "01"}, {"track", 1}, {"from", 0},
             {"end", 3},     {"pitches", {60}}, {"row", 1},   {"move", true}};
  run(range);
  const auto moved = r.s.song();
  const auto& p = moved.patterns[0];
  REQUIRE(p.notes.size() == 5);
  CHECK(p.notes[0].note == 64);
  CHECK(p.notes[1].track == 1);
  CHECK(p.notes[2].note == -1);
  CHECK(p.notes[3].row == 1);
  CHECK(p.notes[4].row == 1);
  range.erase("row");
  range.erase("move");
  range["op"] = "transform";
  CHECK_THROWS(run(range));
  range["velocity"] = 49;
  run(range);
  CHECK(r.s.song().patterns[0].notes[3].velocity == 49);
  CHECK(r.s.song().patterns[0].notes[4].velocity == 49);
  CHECK(r.s.song().patterns[0].notes[0].velocity != 49);
  range.erase("velocity");
  range["op"] = "erase";
  for (const json& pitches :
       {json::array(), json{60, 60}, json{1.1}, json{128}, json{-1}, json{4294967296ull}, json("60")}) {
    auto invalid = range;
    invalid["pitches"] = pitches;
    CHECK_THROWS(run(invalid));
  }
  run(range);
  CHECK(r.s.song().patterns[0].notes.size() == 3);
  CHECK(r.s.song().patterns[0].notes[2].note == -1);
}

TEST_CASE("studio grid: agent overlay and replacement affect the transposed selection only") {
  GridRig r;
  r.set(source());
  json op{{"op", "copy"}, {"pattern", "01"}, {"track", 1}, {"from", 0},
          {"end", 1},     {"pitches", {60}}, {"row", 0},   {"transpose", 4}};
  auto run = [&] { applyEdit(r.s, {{"ops", json::array({op})}}); };
  CHECK_THROWS(run());
  CHECK(r.s.song() == source());
  op["overlay"] = true;
  run();
  CHECK(r.s.song().patterns[0].notes.size() == 7);
  const auto previous = r.s.song();
  CHECK_THROWS(run());
  op["replace"] = true;
  CHECK_THROWS(run());
  CHECK(r.s.song() == previous);
  op["overlay"] = false;
  run();
  auto& notes = r.s.song().patterns[0].notes;
  CHECK(notes.size() == 6);
  CHECK(std::count_if(notes.begin(), notes.end(), [](const Note& n) { return n.note == 64; }) == 2);
  op["pitches"] = {59};
  CHECK_THROWS(run());
}

TEST_CASE("studio grid: use tracker keyboard, field editor and grid interchangeably") {
  GridRig r;
  auto frame = r.view({"G", "Return", "+", "Tab", "+", "G"});
  REQUIRE(r.s.song().patterns[0].notes.size() == 1);
  auto n = r.s.song().patterns[0].notes.front();
  CHECK(n.note == 60);
  CHECK(n.velocity == 97);
  CHECK(n.gate == doctest::Approx(1.0));
  CHECK(frame.find("TRACKER") != std::string::npos);
  CHECK(frame.find("Vel 97") != std::string::npos);
  r.view({"G", "ShiftRight", "b", "Right", "y", "Right", "V"});
  REQUIRE(r.s.song().patterns[0].notes.size() == 2);
  CHECK(r.s.song().patterns[0].notes[0].row == 1);
  CHECK(r.s.song().patterns[0].notes[1].row == 3);
  r.view({"G", "b", "Right", "Right", "Right", "x", "^Z"});
  CHECK(r.s.song().patterns[0].notes.size() == 2);
  r.view({"G", "b", "Right", "Right", "Right", "Delete"});
  CHECK(r.s.song().patterns[0].notes.empty());
}

TEST_CASE("studio grid: the displayed drum pad writes the right key under section transpose") {
  GridRig r;
  r.s.setEngine(0, EngineType::Drum);
  r.s.setParam(engineParamRef(0, DrumEngine::param(1, DrumEngine::kNote)), 80);
  auto song = r.s.song();
  song.order.front().transpose = -4;
  r.set(song);
  auto frame = r.view({"G", "Down", "Return"});
  CHECK(frame.find("DRUM GRID") != std::string::npos);
  REQUIRE(r.s.song().patterns[0].notes.size() == 1);
  CHECK(r.s.song().patterns[0].notes.front().note == 84);
  r.view({"G", "Return"});
  CHECK(r.s.song().patterns[0].notes.empty());
}

TEST_CASE("studio grid: a mouse stroke paints and removes every skipped step as one undoable change") {
  GridRig r;
  r.s.setEngine(0, EngineType::Drum);
  r.s.commitEdit();
  const int before = r.s.undoSteps();
  r.view({"G", "drag:16,4,44,4"});
  const auto filled = r.s.song();
  REQUIRE(filled.patterns[0].notes.size() == 8);
  for (int i = 0; i < 8; ++i) {
    CHECK(filled.patterns[0].notes[i].row == i);
    CHECK(filled.patterns[0].notes[i].note == 36);
  }
  CHECK(r.s.undoSteps() == before + 1);
  r.s.undo();
  CHECK(r.s.song().patterns[0].notes.empty());
  r.s.redo();
  r.view({"G", "drag:44,4,16,4"});
  CHECK(r.s.song().patterns[0].notes.empty());
  r.s.undo();
  CHECK(r.s.song() == filled);
}

TEST_CASE("studio grid: drag gate, values, box and move gestures in the piano roll") {
  GridRig r;
  const int before = r.s.undoSteps();
  r.view({"G", "drag:16,9,28,9"});
  auto one = r.s.song();
  REQUIRE(one.patterns[0].notes.size() == 1);
  CHECK(one.patterns[0].notes.front().gate == 4.);
  CHECK(one.patterns[0].notes.front().note == 60);
  CHECK(r.s.undoSteps() == before + 1);
  r.s.undo();
  CHECK(r.s.song().patterns[0].notes.empty());
  r.s.redo();
  r.view({"G", "d", "drag:20,9,44,9", "drag:16,20,44,18"});
  auto ramp = r.s.song();
  const auto& p = ramp.patterns[0];
  REQUIRE(p.notes.size() == 8);
  CHECK(p.notes.front().velocity == 1);
  CHECK(p.notes.back().velocity == 127);
  for (int i = 0; i < 8; ++i) CHECK(p.notes[i].velocity == 1 + i * 18);
  r.s.undo();
  CHECK(r.s.song().patterns[0].notes.back().velocity == 96);
  r.s.redo();
  CHECK(r.s.song() == ramp);
  r.view({"G", "d", "d", "d", "drag:16,9,44,9", "ShiftRight"});
  CHECK(r.s.song().patterns[0].notes.front().row == 1);
  r.s.undo();
  CHECK(r.s.song() == ramp);
  r.view({"G", "d", "d", "drag:16,9,60,9"});
  CHECK(r.s.song().patterns[0].notes.back().row == 11);
  CHECK(r.s.song().patterns[0].notes.back().velocity == 1);
  r.s.undo();
  CHECK(r.s.song() == ramp);
}

TEST_CASE("studio grid: shifting a delayed attack keeps that same attack selected") {
  GridRig r;
  Song song = source();
  song.patterns.front().notes.push_back({1, 0, 60, 17, .5, .2});
  r.set(song);
  r.view({"a", "G", "a", "ShiftRight", "+"});
  const auto& p = r.s.song().patterns.front();
  CHECK(p.notes.back().delay == .5);
  CHECK(p.notes.back().velocity == 111);
  CHECK(p.notes[p.notes.size() - 2].velocity == 17);
}
