#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/pattern_pool.h"
#include "studio/timeline.h"
#include "ui/app.h"
#include "ui/pattern_panel.h"

using namespace ion;
namespace {
Song alternatives() {
  Song s;
  s.patterns[0].rows = 8;
  s.patterns[0].notes = {{1, 0, -1}, {2, 1, -1}};
  s.patterns[0].lanes = {{"track1.pan", {{2, .5f}}}, {"track2.pan", {{3, 0.f}}}, {"group1.mute", {{3, 0.f}}}};
  Pattern option;
  option.id = "alt";
  option.name = "Alternate";
  option.rows = 4;
  option.notes = {{0, 0, -1}, {1, 1, -1}};
  option.lanes = {{"track2.fader", {{1.5, -12.f}, {4, -6.f}}, false}, {"group1.mute", {{0, 1.f}}}};
  option.clips = {{"probe.wav", 1, 1.25, 3.5}};
  option.clips[0].trimIn = .5;
  option.clips[0].carryIn = .25;
  option.clips[0].trimOut = 1;
  option.clips[0].carryOut = .5;
  s.patterns.push_back(option);
  s.order = {{"01", "Primary", 3, -1, 95}, {"01", "Tail", 1, 2, 85}};
  s.lanes = {{"master.trim", {{0, 0}, {7.5, -2}, {9, -4}, {12, -3}, {15.9, 2}, {16, -4}, {24, 0}, {32, 1}}}};
  s.bpm = 118.25;
  s.swing = .15;
  s.seed = 671;
  s.names[1] = "Channel";
  normalizeSong(s);
  return s;
}
std::vector<double> rows(const Song& song) {
  std::vector<double> result;
  for (const auto& p : song.lanes[0].points) result.push_back(p.row);
  return result;
}
}  // namespace

TEST_CASE("studio pool: inventory and isolated preview of content outside the order") {
  auto s = alternatives();
  auto entries = inventory(s);
  CHECK(entries[0].uses == 4);
  CHECK(entries[0].sections == std::vector<int>{0, 1});
  CHECK(entries[1].uses == 0);
  CHECK(entries[1].sections.empty());
  CHECK(entries[1].tracks[1].lanes == 1);
  CHECK(entries[1].tracks[1].clips == 1);
  CHECK(entries[1].tracks[0].cuts == 1);
  CHECK_FALSE(entries[1].tracks[4].used());
  auto solo = soloPattern(s, "alt");
  REQUIRE(solo.patterns.size() == 1);
  CHECK(solo.patterns[0] == s.patterns[1]);
  CHECK(solo.order[0].pattern == "alt");
  CHECK(solo.order[0].transpose == 0);
  CHECK(solo.order[0].bpm == 0);
  CHECK(solo.lanes.empty());
  CHECK(solo.seed == s.seed);
  CHECK(solo.names == s.names);
  auto plan = compileTimeline(solo);
  REQUIRE(plan->count() == 4);
  CHECK(plan->rows[0].bpm == s.bpm);
  auto selected = soloPattern(s, "alt", PatternTracks{1});
  auto& p = selected.patterns[0];
  CHECK(p.notes == std::vector<Note>{{0, 0, -1}});
  CHECK(p.clips.empty());
  REQUIRE(p.lanes.size() == 1);
  CHECK(p.lanes[0].target == "group1.mute");
  CHECK_THROWS(soloPattern(s, "missing"));
}

TEST_CASE("studio pool: replace one occurrence, preserve section context, retime only changed rows") {
  auto s = alternatives();
  PlacePattern spec{PlacePattern::Replace, "alt", "", 0, 1};
  auto result = placePattern(s, spec);
  REQUIRE(result.index == 1);
  auto& song = result.song;
  REQUIRE(song.order.size() == 4);
  CHECK(song.order[0] == Order{"01", "Primary", 1, -1, 95});
  CHECK(song.order[1] == Order{"alt", "Primary", 1, -1, 95});
  CHECK(song.order[2] == song.order[0]);
  CHECK(song.order[3] == s.order[1]);
  CHECK(song.patterns == s.patterns);
  CHECK(rows(song) == std::vector<double>{0, 7.5, 9, 12, 20, 28});
  CHECK(result.automation.removed == 2);
  CHECK(result.automation.moved == 3);
  spec.ripple = false;
  CHECK_THROWS(placePattern(s, spec));  // Leaves song end after the new length.
  s.lanes[0].points.pop_back();
  CHECK(placePattern(s, spec).song.lanes == s.lanes);
  spec.source = "01";
  CHECK(placePattern(s, spec).song == s);
  spec.copy = "protected";
  auto copy = placePattern(s, spec);
  CHECK(copy.index == 1);
  CHECK(copy.song.order[1].pattern == "protected");
  CHECK(copy.song.patterns.size() == 3);
  CHECK(copy.song.patterns.back().notes == s.patterns[0].notes);
}

TEST_CASE("studio pool: merge chosen strips into an independent pattern with two timing modes") {
  auto s = alternatives();
  PlacePattern spec{PlacePattern::Layers, "alt", "choice", 0, 1, true, PatternTracks{2}};
  auto combined = placePattern(s, spec);
  auto& song = combined.song;
  REQUIRE(song.order.size() == 4);
  REQUIRE(song.patterns.size() == 3);
  CHECK(song.lanes == s.lanes);
  CHECK(song.totalRows() == s.totalRows());
  CHECK(song.order[1].pattern == "choice");
  CHECK(song.patterns[0] == s.patterns[0]);
  CHECK(song.patterns[1] == s.patterns[1]);
  const auto& p = song.patterns[2];
  CHECK(p.rows == 8);
  CHECK(p.notes == std::vector<Note>{{1, 0, -1}, {1, 1, -1}});
  CHECK(p.lanes == std::vector<Lane>{s.patterns[0].lanes[0], s.patterns[0].lanes[2], s.patterns[1].lanes[0]});
  REQUIRE(p.clips.size() == 1);
  CHECK(p.clips[0].length == 2.75);
  CHECK(p.clips[0].carryOut == 0);
  spec.fit = true;
  s.patterns[1].notes[1].delay = .25;
  auto scaled = placePattern(s, spec);
  auto& q = scaled.song.patterns[2];
  CHECK(q.notes[1].row == 2);
  CHECK(q.notes[1].delay == .5);
  CHECK(q.notes[1].gate == 1.8);
  CHECK(q.clips[0].row == 2.5);
  CHECK(q.clips[0].length == 5.5);
  CHECK(q.clips[0].trimIn == 1);
  CHECK(q.clips[0].carryIn == .5);
  CHECK(q.lanes[2].points[0].row == 3.);
  CHECK(q.lanes[2].points[1].row == 8.);
  CHECK_FALSE(q.lanes[2].enabled);
  s.patterns[1].rows = 16;
  spec.fit = false;
  CHECK_THROWS(placePattern(s, spec));
  spec.fit = true;
  auto compressed = placePattern(s, spec);
  // The earlier mapped attack now sorts before track 1's unchanged cut.
  CHECK(compressed.song.patterns[2].notes[0].track == 1);
  CHECK(compressed.song.patterns[2].notes[0].row == 0);
  CHECK(compressed.song.patterns[2].notes[0].delay == .625);
  s.patterns[1].notes[1].gate = .001;
  CHECK_THROWS(placePattern(s, spec));
}

TEST_CASE("studio pool: insert, detach, protect links and reject invalid transfers") {
  auto s = alternatives();
  PlacePattern spec{PlacePattern::Insert, "alt", "", 1};
  auto added = placePattern(s, spec);
  CHECK(added.index == 1);
  CHECK(added.song.order[1] == Order{"alt", ""});
  CHECK(rows(added.song) == std::vector<double>{0, 7.5, 9, 12, 15.9, 16, 28, 36});
  spec.copy = "copy";
  CHECK(placePattern(s, spec).song.patterns[2].id == "copy");
  spec.copy = "alt";
  CHECK_THROWS(placePattern(s, spec));
  spec = {PlacePattern::RemoveUnused, "alt", ""};
  CHECK_THROWS(placePattern(added.song, spec));
  CHECK(placePattern(s, spec).song.patterns.size() == 1);
  spec = {PlacePattern::Replace, "alt", "", 0, 3};
  CHECK_THROWS(placePattern(s, spec));
  spec = {PlacePattern::Layers, "alt", "", 0, 1};
  CHECK_THROWS(placePattern(s, spec));
  spec.copy = "other";
  CHECK_THROWS(placePattern(s, spec));
  spec.tracks.set(0);
  CHECK_NOTHROW(placePattern(s, spec));
  spec.action = PlacePattern::Insert;
  CHECK_THROWS(placePattern(s, spec));
  CHECK(s == alternatives());
}

TEST_CASE("studio pool: full bank and randomized repeat boundaries preserve untouched links") {
  std::minstd_rand random(429);
  for (int run = 0; run < 130; ++run) {
    auto s = alternatives();
    s.lanes.clear();
    s.order[0].repeat = static_cast<int>(1 + random() % 64);
    int selected = static_cast<int>(random() % s.order[0].repeat);
    int length = static_cast<int>(1 + random() % 64);
    s.patterns[1].rows = length;
    s.patterns[1].clips.clear();
    s.patterns[1].lanes.clear();
    s.patterns[1].notes.clear();
    if (!run) {
      while (s.patterns.size() < kMaxPatterns) {
        Pattern p;
        p.id = s.newId();
        s.patterns.push_back(p);
      }
      CHECK_THROWS(placePattern(s, {PlacePattern::Replace, "alt", "fresh"}));
    }
    auto result = placePattern(s, {PlacePattern::Replace, "alt", "", 0, selected});
    auto map = compileTimeline(result.song);
    CHECK(map->count() == s.totalRows() + length - 8);
    int first = selected * 8;
    CHECK(result.song.startRow(result.index) == first);
    for (int i = 0; i < map->count(); ++i)
      REQUIRE(map->rows[i].pattern == static_cast<int>(i >= first && i < first + length));
  }
}

namespace {
struct BrowserRig {
  Config config;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("ion-pool-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  explicit BrowserRig(bool keepClip = false) {
    s.newProject("Pool");
    auto song = alternatives();
    if (!keepClip) song.patterns[1].clips.clear();
    std::string message;
    REQUIRE(s.setSong(song, "Setup", message));
    REQUIRE(s.waitForSamples(5000));
    s.commitEdit();
  }
  ~BrowserRig() { std::filesystem::remove_all(root); }
  auto keys(const std::vector<std::string>& commands, int width = 80, int height = 24) {
    return ui::snapshot(s, *module, ui::ScreenId::Arrange, width, height, false, false, 0, commands);
  }
  void cycle() {
    std::array<float, 2 * kBlockSize> silence{};
    module->process(silence.data(), kBlockSize);
    s.tick();
  }
};
}  // namespace

TEST_CASE("studio pool: transport audition alternates an isolated pattern, context and current without editing") {
  BrowserRig r;
  ui::Context c{r.s, *r.module, nullptr, nullptr};
  c.cursor.sync(r.s);
  c.cursor.repeat = 1;
  ui::PatternPanel panel;
  const auto original = r.s.song();
  using ftxui::Event;
  panel.open(c, "alt");
  auto key = [&](char k) {
    CHECK(panel.handle(c, Event::Character(k)));
    r.cycle();
  };
  key('o');
  key(' ');
  const auto& tr = r.module->transport();
  CHECK(tr.playing.load());
  CHECK(tr.preview.load());
  CHECK(tr.mode.load() == LoopMode::Range);
  CHECK(tr.global.load() == 0);
  CHECK(tr.bpm.load() == original.bpm);
  key('b');
  CHECK(tr.global.load() == 8);
  CHECK(tr.pattern.load() == 1);
  CHECK(tr.bpm.load() == 95);
  key('c');
  CHECK(tr.pattern.load() == 0);
  CHECK(tr.global.load() == 8);
  key('2');
  key('b');
  CHECK(tr.pattern.load() == 2);
  CHECK(tr.global.load() == 8);
  key('r');
  CHECK_FALSE(tr.playing.load());
  key('b');
  CHECK(tr.playing.load());
  REQUIRE(panel.handle(c, Event::Escape));
  r.cycle();
  CHECK_FALSE(tr.playing.load());
  CHECK_FALSE(panel.handle(c, Event::Escape));
  CHECK(r.s.song() == original);
  panel.open(c);
  r.s.followClock(true);
  r.cycle();
  key(' ');
  CHECK(r.s.followsClock());
  CHECK_FALSE(tr.playing.load());
  panel.leave(c);
}

TEST_CASE("studio pool: agent layers and F2 combined tracks are identical across repeats and undo") {
  BrowserRig ui, cli;
  auto before = ui.s.song();
  auto confirm = ui.keys({"]", "F2", "Tab", "2", "f", "r"});
  INFO(confirm);
  REQUIRE(confirm.find("Confirm") != std::string::npos);
  CHECK(ui.s.song() == before);
  ui.keys({"]", "F2", "Tab", "2", "f", "r", "Return"});
  REQUIRE(ui.s.song().patterns.size() == 3);
  auto op = nlohmann::json::parse(R"({"op":"place_pattern","pattern":"alt","action":"layers","as":"02",
      "tracks":[2],"index":0,"occurrence":1,"fit":true})");
  applyEdit(cli.s, {{"ops", {op}}});
  CHECK(cli.s.song() == ui.s.song());
  CHECK_FALSE(ui.s.undo().empty());
  CHECK(ui.s.song() == before);
  CHECK_FALSE(ui.s.redo().empty());
  CHECK(ui.s.song() == cli.s.song());
  auto info = describeSession(cli.s);
  CHECK(info["patterns"][0]["uses"] == 3);
  CHECK(info["patterns"][0]["sections"] == nlohmann::json::array({0, 2, 3}));
  CHECK(info["patterns"][1]["tracks"] == nlohmann::json::array({1, 2}));
  CHECK(info["patterns"][1]["uses"] == 0);
  CHECK(info["patterns"][2]["uses"] == 1);
  op["as"] = "fresh";
  for (auto invalid : {nlohmann::json::array({2, 2}), nlohmann::json::array({0}), nlohmann::json::array({9}),
                       nlohmann::json::array({1.25}), nlohmann::json::array(), nlohmann::json::array({true})}) {
    op["tracks"] = invalid;
    CHECK_THROWS(applyEdit(cli.s, {{"ops", {op}}}));
  }
}

TEST_CASE("studio pool: unused search, name, guarded removal, link and replace") {
  BrowserRig r;
  auto inPool = r.keys({"^D", "/", "u", "n", "l", "i", "n", "k", "e", "d", "Return", "Return"});
  INFO(inPool);
  CHECK(inPool.find("PATTERN POOL") != std::string::npos);
  CHECK(inPool.find("Outside the arrangement") != std::string::npos);
  auto before = r.s.song();
  r.keys({"F2", "Delete", "Return"});
  CHECK(r.s.song() == before);
  r.keys({"F2", "Tab", "Delete", "Escape", "Escape"});
  CHECK(r.s.song() == before);
  r.keys({"F2", "Tab", "Delete", "Return"});
  CHECK(r.s.song().patterns.size() == 1);
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == before);
  r.keys({"F2", "/", "a", "l", "t", "Return", "h", "^U", "N", "音", "Backspace", "u", "Return", "Escape"});
  CHECK(r.s.song().patterns[1].name == "Nu");
  r.keys({"F2", "Tab", "a"});
  CHECK(r.s.song().order.back().pattern == "alt");
  r.keys({"F2", "End", "d"});
  CHECK(r.s.song().order[1].pattern == "02");
  r.keys({"]", "F2", "Down", "r", "Return"});
  CHECK(r.s.song().order[1].pattern == "alt");
  CHECK(r.s.song().order.size() == 6);
  CHECK(r.s.song().lanes[0].points.size() == 6);
}

TEST_CASE("studio pool: transaction op supports links and independent inserts and checks unused state") {
  BrowserRig r;
  auto edit = [&](const std::string& command) {
    applyEdit(r.s, {{"ops", nlohmann::json::array({nlohmann::json::parse(command)})}});
  };
  edit(R"({"op":"place_pattern","action":"insert","pattern":"alt","index":1,"ripple":true})");
  CHECK(r.s.song().order[1].pattern == "alt");
  CHECK(r.s.song().lanes[0].points.back().row == 36);
  CHECK_THROWS(edit(R"({"op":"place_pattern","action":"remove_unused","pattern":"alt"})"));
  edit(R"({"op":"place_pattern","action":"replace","pattern":"01","index":1,"as":"other","ripple":true})");
  CHECK(r.s.song().order[1].pattern == "other");
  CHECK(r.s.song().lanes[0].points.back().row == 40);
  edit(R"({"op":"place_pattern","action":"remove_unused","pattern":"alt"})");
  CHECK(r.s.song().index("alt") == -1);
  CHECK_THROWS(edit(R"({"op":"place_pattern","action":"insert","pattern":"01","index":1,"fit":true})"));
}
