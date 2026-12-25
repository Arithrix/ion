#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/chord_parts.h"
#include "studio/chord_play.h"
#include "studio/setup.h"
#include "ui/parts_panel.h"

namespace {
using namespace ion;
using nlohmann::json;
namespace fs = std::filesystem;
struct PartsRig {
  Config cfg;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  fs::path root = fs::temp_directory_path() / ("studio-parts-" + std::to_string(std::random_device{}()));
  Session s{*module, Paths::under(root), cfg};
  PartsRig() { s.newProject("Parts"); }
  ~PartsRig() { fs::remove_all(root); }
};
Song fixture() {
  Song s;
  auto& h = s.harmony;
  Chord held = chordFromSymbol(h, "Dbmaj9(#11,13,no5)/Ab");
  held.rows = 19;
  held.strum = -.38;
  held.velocity = 110;
  held.gate = .82;
  h.draft = {held};
  h.smooth = true;
  s.order[0].bpm = 114;
  s.swing = .19;
  return s;
}
}  // namespace
TEST_CASE("studio parts: splitting and rejoining every play mode is sample-time equivalent to the draft") {
  PartsRig rig;
  rig.s.applySetup({});
  for (auto mode : kPlayModes) {
    auto input = fixture();
    auto& chord = input.harmony.draft[0];
    chord.play = {std::string(mode), 1, {}};
    if (mode == "custom")
      chord.play.steps = {{"high", {}, 7, .9}, {"tie"}, {"rest"}, {"voices", {1, 3, 6}, -17, .25}, {"all"}, {"tie"}};
    auto original = previewDraft(input, 0, 0);
    CAPTURE(mode);
    for (auto layout : {"single", "split", "divide"}) {
      CAPTURE(layout);
      auto plan = presetParts(rig.s, 0, layout);
      auto score = scoreParts(input, plan);
      CHECK(score.isolated.bpm == 114);
      CHECK(score.isolated.swing == .19);
      CHECK(score.slots.size() == 1);
      CHECK(score.notes > 0);
      CHECK(readParts(writeParts(plan)) == plan);
      for (auto& n : score.isolated.patterns[0].notes) n.track = 0;
      normalizeSong(score.isolated);
      CHECK(score.isolated.patterns[0].notes == original.patterns[0].notes);
    }
  }
}
TEST_CASE("studio parts: slot windows, slash bass register, missing inner keys, octave and accent") {
  auto s = fixture();
  auto chord = s.harmony.draft.front();
  s.harmony.draft = {chord, chord, chord};
  PartPlan plan;
  plan.first = 1;
  plan.end = 2;
  plan.parts[0] = {"voices", "stack", 1, 30, 1, {1, 3, 13}};
  plan.parts[1] = {"bass", "pulse", 0, -126, 4};
  plan.parts[5] = {"upper", "bounce", 0, 0, 2};
  auto pitches = voiceDraft(s.harmony)[1].pitches;
  auto score = scoreParts(s, plan);
  REQUIRE(score.slots.size() == 1);
  CHECK(score.slots[0].keys[0] == std::vector<int>{pitches.front() + 12, pitches[2] + 12});
  CHECK(score.stats[1].low == 44);
  CHECK(score.stats[1].high == 44);
  CHECK(score.stats[1].notes == 5);
  CHECK(score.stats[5].notes == 10);
  CHECK(score.stats[5].peak == 1);
  for (const auto& n : score.isolated.patterns[0].notes) {
    CHECK(n.row < 19);
    if (n.track == 0) CHECK(n.velocity == 127);
    if (n.track == 1) CHECK(n.velocity == 1);
    if (n.track == 5) CHECK(n.note > pitches.front());
  }
  auto op = writeParts(plan);
  CHECK(readParts(op) == plan);
  plan.parts[0].voices = {13};
  CHECK_THROWS(scoreParts(s, plan));
  plan.parts[0].voices = {1, 1};
  CHECK_THROWS(scoreParts(s, plan));
  plan.parts[0].voices = {1};
  plan.parts[1].octave = 4;
  CHECK_THROWS(scoreParts(s, plan));
}

TEST_CASE("studio parts: protected writes are atomic, transpose-aware, linked and preserve other strips") {
  Song s = fixture();
  s.order[0].transpose = 3;
  s.order[0].repeat = 3;
  auto& notes = s.patterns[0].notes;
  notes.push_back({10, 0, 60});
  notes.push_back({15, 1, 60});
  notes.push_back({16, 2, 60});
  notes.push_back({28, 0, -1});
  notes.push_back({29, 0, 60});
  normalizeSong(s);
  Song original = s;
  PartPlan plan;
  plan.parts[0].pick = "upper";
  plan.parts[1].pick = "low";
  plan.destination = PartDestination::Cursor;
  plan.row = 10;
  auto score = scoreParts(s, plan);
  CHECK_THROWS(placeParts(s, plan, score));
  CHECK(s == original);
  plan.destination = PartDestination::Replace;
  auto result = placeParts(s, plan, score);
  CHECK(s == original);
  CHECK(result.uses == 3);
  CHECK(result.replaced == 3);
  const auto& events = result.song.patterns[0].notes;
  CHECK(events.size() == score.isolated.patterns[0].notes.size() + 2);
  CHECK(events.back() == notes.back());
  for (auto n : score.isolated.patterns[0].notes) {
    n.row += 10;
    n.note -= 3;
    CHECK(std::find(events.begin(), events.end(), n) != events.end());
  }
  CHECK(std::find(events.begin(), events.end(), notes[2]) != events.end());
  CHECK(readSong(writeSong(result.song)) == result.song);
  plan.row = 58;
  result = placeParts(s, plan, score);
  CHECK(result.song.patterns[0].rows == 77);
  CHECK(result.song.totalRows() == 231);
  CHECK(result.song.harmony == s.harmony);
}

TEST_CASE("studio parts: long drafts stay aligned across fresh patterns, preserving tempo and automation") {
  auto s = fixture();
  auto ch = s.harmony.draft.front();
  ch.rows = 257;
  s.harmony.draft.assign(6, ch);
  s.order.push_back({"01", "After"});
  s.lanes.push_back({"track1.pan", {{66, .4f}}});
  normalizeSong(s);
  PartPlan plan;
  plan.ripple = true;
  plan.first = 1;
  plan.end = 5;
  plan.parts[0].pick = "upper";
  plan.parts[1].pick = "low";
  auto score = scoreParts(s, plan);
  CHECK(score.isolated.totalRows() == 4 * 257);
  CHECK(score.slots.back().row == 3 * 257);
  auto result = placeParts(s, plan, score);
  CHECK(result.added == 4);
  CHECK(result.song.order.size() == 6);
  CHECK(result.song.lanes[0].points[0].row == 66 + 4 * 257);
  for (int i = 1; i <= 4; ++i) {
    const auto& order = result.song.order[i];
    CHECK(order.bpm == 114);
    CHECK(order.transpose == 0);
    int at = result.song.index(order.pattern);
    REQUIRE(at > 0);
    CHECK(result.song.patterns[at].rows == 257);
    CHECK(result.song.patterns[at].notes == score.isolated.patterns[i - 1].notes);
  }
  plan.destination = PartDestination::Replace;
  CHECK_THROWS(placeParts(s, plan, score));
}
TEST_CASE("studio parts: agent layouts skip drums and respect selected tracks, warnings, and dry-run output") {
  PartsRig rig;
  auto& s = rig.s;
  auto song = fixture();
  std::string error;
  REQUIRE(s.setSong(song, "Draft", error));
  auto missing = partReport(s, {{"layout", "split"}});
  CHECK(missing["warnings"].size() == 2);
  s.applySetup(readSetup("loft"));
  auto before = s.song();
  for (auto layout : kPartLayouts) {
    CAPTURE(layout);
    auto result = partReport(s, {{"layout", layout}});
    CHECK(result["parts"].size() >= 1);
    CHECK(result["warnings"].empty());
    for (auto& p : result["parts"]) CHECK(p["engine"] != "drum");
    auto plan = readParts(result["op"]);
    auto placed = placeParts(s.song(), plan, scoreParts(s.song(), plan));
    CHECK(placed.added == 1);
    CHECK(placed.song.harmony == s.song().harmony);
  }
  auto report = partReport(s, {{"layout", "split"}, {"order", 0}, {"row", 5}});
  CHECK(report["op"]["order"] == 0);
  CHECK(report["op"]["row"] == 5);
  CHECK(s.song() == before);
  applyEdit(s, {{"ops", {report["op"]}}});
  CHECK(s.song().patterns[0].notes.size() == report["notes"].get<std::size_t>());
  CHECK(s.song().harmony == before.harmony);
  CHECK_THROWS(partReport(s, {{"row", 5}}));
  CHECK(partReport(s, {{"row", 5}, {"replace", true}})["replaced"] > 0);
}

TEST_CASE("studio parts: solo can hear an unassigned instrument without saving and loading it is undoable") {
  PartsRig rig;
  auto& s = rig.s;
  auto song = fixture();
  std::string error;
  REQUIRE(s.setSong(song, "Chord", error));
  s.commitEdit();
  ui::Context ctx{s, *rig.module, nullptr, nullptr};
  ui::PartsPanel panel;
  using Event = ftxui::Event;
  using Action = ui::PartsPanel::Action;
  auto send = [&](Event e) {
    auto result = panel.handle(ctx, e);
    s.commitEdit();
    return result;
  };
  auto render = [&](int blocks) {
    double sum = 0;
    for (int i = 0; i < blocks; ++i) {
      std::array<float, 512> out{};
      rig.module->process(out.data(), 256);
      for (auto v : out) sum += static_cast<double>(v) * v;
    }
    REQUIRE(std::isfinite(sum));
    s.tick();
    return sum;
  };
  render(8);
  int prior = s.undoSteps();
  REQUIRE(panel.open(ctx, 0));
  send(Event::Character('s'));
  CHECK(render(60) > .001);
  CHECK(s.track(0).engine == EngineType::None);
  CHECK(s.song() == song);
  CHECK(s.undoSteps() == prior);
  panel.stop(ctx);
  render(100);
  CHECK(render(8) < .00001);
  send(Event::ArrowDown);
  send(Event::Character('s'));
  CHECK(render(48) > .001);
  CHECK(s.track(1).engine == EngineType::None);
  CHECK(send(Event::Return) == Action::Stay);
  CHECK(s.song() == song);
  CHECK(send(Event::Escape) == Action::Stay);
  CHECK(send(Event::Return) == Action::Stay);
  CHECK(send(Event::Return) == Action::Close);
  panel.close(ctx);
  render(10);
  CHECK(s.undoSteps() == prior + 1);
  CHECK(s.track(0).engine == EngineType::Fm);
  CHECK(s.track(1).engine == EngineType::Plaits);
  CHECK(s.song().order.size() == 2);
  CHECK(s.song().patterns[1].notes.size() == voiceDraft(song.harmony)[0].pitches.size());
  s.undo();
  render(10);
  CHECK(s.song() == song);
  CHECK(s.track(0).engine == EngineType::None);
  CHECK(s.track(1).engine == EngineType::None);
}

TEST_CASE("studio parts: first loop fits exactly and refuses to remove any placed material") {
  PartsRig rig;
  rig.s.applySetup({});
  auto source = fixture();
  source.order[0].label = "Head";
  source.patterns.front().name = "Opening";
  auto unplaced = source.patterns.front();
  unplaced.id = "02";
  unplaced.notes.push_back({7, 2, 36});
  source.patterns.push_back(unplaced);
  Cue inbox;
  inbox.id = "brief";
  inbox.title = "Review";
  source.cues.push_back(inbox);
  REQUIRE(canStartParts(source));
  auto plan = presetParts(rig.s, 0, "split");
  plan.destination = PartDestination::Start;
  plan.ripple = true;
  auto op = writeParts(plan);
  CHECK(op["start"] == true);
  CHECK_FALSE(op.contains("order"));
  CHECK_FALSE(op.contains("after_order"));
  CHECK(readParts(op) == plan);
  auto placed = placeParts(source, plan, scoreParts(source, plan));
  CHECK(placed.order == 0);
  CHECK(placed.row == 0);
  CHECK(placed.added == 0);
  CHECK(placed.song.totalRows() == 19);
  CHECK(placed.song.order == source.order);
  CHECK(placed.song.patterns[0].id == "01");
  CHECK(placed.song.patterns[0].name == "Opening");
  CHECK(placed.song.patterns[1] == unplaced);
  CHECK(placed.song.cues == source.cues);
  CHECK(placed.song.harmony == source.harmony);
  CHECK_FALSE(canStartParts(placed.song));
  auto guard = [&](auto mutate) {
    auto s = source;
    mutate(s);
    CHECK_FALSE(canStartParts(s));
    CHECK_THROWS_AS(placeParts(s, plan, scoreParts(s, plan)), std::invalid_argument);
  };
  guard([](Song& s) { s.patterns[0].notes.push_back({3, 5, -1}); });
  guard([](Song& s) { s.patterns[0].clips.push_back({"any.wav"}); });
  guard([](Song& s) { s.clips.push_back({"any.wav"}); });
  guard([](Song& s) { s.lanes.push_back({"track1.pan", {}, false}); });
  guard([](Song& s) { s.patterns[0].lanes.push_back({"track1.pan", {}, true}); });
  guard([](Song& s) { s.cues[0].row = 1; });
  guard([](Song& s) { s.order[0].transpose = 1; });
  guard([](Song& s) { s.order[0].repeat = 2; });
  guard([](Song& s) { s.order.push_back(s.order[0]); });
  source.harmony.draft[0].rows = 480;
  auto hold = source.harmony.draft[0];
  source.harmony.draft.push_back(hold);
  auto longWrite = placeParts(source, plan, scoreParts(source, plan));
  CHECK(longWrite.song.totalRows() == 960);
  CHECK(longWrite.added == 1);
  REQUIRE(longWrite.song.order.size() == 2);
  CHECK(longWrite.song.order[1].bpm == source.order[0].bpm);
  CHECK(longWrite.song.order[1].pattern != "02");
  CHECK(longWrite.song.patterns[1] == unplaced);
}
