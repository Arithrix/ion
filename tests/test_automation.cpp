#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/automation.h"
#include "studio/controls.h"
#include "ui/app.h"
#include "ui/studio.h"

using namespace ion;
namespace {
struct AutoRig {
  Config config;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m,
            Paths::under(std::filesystem::temp_directory_path() /
                         ("ion-automation-" + std::to_string(std::random_device{}()))),
            config};
  AutoRig() { s.newProject("Control"); }
  ~AutoRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  std::string view(const std::vector<std::string>& keys, int track = 0, int w = 80, int h = 24) {
    return ui::snapshot(s, *m, ui::ScreenId::Automation, w, h, false, false, track, keys);
  }
  void load(Song song) {
    std::string error;
    REQUIRE(s.setSong(std::move(song), "Fixture", error));
    s.commitEdit();
  }
  void run(int frames) {
    float out[512]{};
    while (frames > 0) {
      int n = std::min(frames, 256);
      m->process(out, static_cast<std::size_t>(n));
      frames -= n;
    }
    s.tick();
  }
  void cc(int value, int number = 74, int ch = 0) {
    REQUIRE(
        m->pushMidi({{static_cast<uint8_t>(0xb0 | ch), static_cast<uint8_t>(number), static_cast<uint8_t>(value)}}));
    run(128);
  }
};
constexpr ParamRef pan{0, kPan};
}  // namespace

TEST_CASE("studio automation: moving effects takes both sets of lanes, links and CC ranges with them") {
  AutoRig r;
  auto& s = r.s;
  const auto ratio = insertParamRef(0, 0, Compressor::kRatio);
  const auto rate = insertParamRef(0, 2, Chorus::kRate);
  s.setInsert(0, 0, EffectType::Compressor);
  s.setInsert(0, 2, EffectType::Chorus);
  s.setParam(ratio, 7);
  s.setParam(rate, 1.2f);
  s.setModTarget(0, 0, ratio);
  s.addMapping(kAnyChannel, 34, ratio, .1f, .8f);
  s.addMapping(1, 36, rate);
  auto song = s.song();
  song.lanes = {{"track1.fx1.ratio", {{1, 4}}}, {"track1.fx3.rate", {{2, .2f}}}};
  song.patterns[0].lanes = {
      {"track1.fx1.on", {{0, 1}}}, {"track1.fx3.on", {{1, 0}}, false}, {"track2.fx3.on", {{1, 0}}, false}};
  r.load(song);
  r.run(128);
  const auto before = s.song();
  const auto map = s.ccMappings();
  REQUIRE(map.size() == 2);
  s.moveInsert(0, 0, 2);
  s.commitEdit();
  r.run(128);
  CHECK(s.param(insertParamRef(0, 2, Compressor::kRatio)) == 7);
  CHECK(s.param(insertParamRef(0, 0, Chorus::kRate)) == doctest::Approx(1.2f));
  CHECK(s.modTarget(0, 0) == insertParamRef(0, 2, Compressor::kRatio));
  CHECK(s.song().lanes[0].target == "track1.fx3.ratio");
  CHECK(s.song().lanes[1].target == "track1.fx1.rate");
  CHECK(s.song().patterns[0].lanes[0].target == "track1.fx3.on");
  CHECK(s.song().patterns[0].lanes[1].target == "track1.fx1.on");
  CHECK(s.song().patterns[0].lanes[2].target == "track2.fx3.on");
  REQUIRE(s.ccMappings().size() == 2);
  for (const auto& entry : s.ccMappings()) {
    if (entry.mapping.cc == 34) {
      CHECK(entry.mapping.target == insertParamRef(0, 2, Compressor::kRatio));
      CHECK(entry.mapping.lo == .1f);
      CHECK(entry.mapping.hi == .8f);
    } else
      CHECK(entry.mapping.target == insertParamRef(0, 0, Chorus::kRate));
  }
  auto moved = s.song();
  REQUIRE_FALSE(s.undo().empty());
  CHECK(s.song() == before);
  REQUIRE(s.ccMappings().size() == map.size());
  for (std::size_t i = 0; i < map.size(); ++i) CHECK(s.ccMappings()[i].mapping == map[i].mapping);
  REQUIRE_FALSE(s.redo().empty());
  CHECK(s.song() == moved);
  r.run(128);
  r.cc(127, 34);
  CHECK(s.param(insertParamRef(0, 2, Compressor::kRatio)) ==
        doctest::Approx(fromNormalized(*s.paramInfo(insertParamRef(0, 2, Compressor::kRatio)), .8f)));
  applyEdit(s, nlohmann::json::parse(R"({"swap_inserts":[{"scope":"track1","a":3,"b":1}]})"));
  CHECK(s.song() == before);
  CHECK(s.insert(0, 0) == EffectType::Compressor);
  CHECK_THROWS(applyEdit(s, nlohmann::json::parse(R"({"swap_inserts":[{"scope":"delay","a":1,"b":2}]})")));
}

TEST_CASE("studio automation: no stale CC targets or pending learns after replacing a device") {
  AutoRig r;
  auto& s = r.s;
  s.setEngine(0, EngineType::Plaits);
  s.setInsert(0, 1, EffectType::Compressor);
  s.addMapping(0, 20, insertParamRef(0, 1, Compressor::kRatio));
  s.addMapping(0, 21, engineParamRef(0, 1));
  s.addMapping(0, 22, pan);
  s.commitEdit();
  s.learn(insertParamRef(0, 1, Compressor::kRelease));
  s.sendMidi({0xb0, 23, 60});
  float scratch[128]{};
  r.m->process(scratch, 64);  // an acknowledgement is still on its way
  s.setInsert(0, 1, EffectType::Chorus);
  s.setEngine(0, EngineType::Chip);
  s.commitEdit();
  r.run(128);
  REQUIRE(s.ccMappings().size() == 1);
  CHECK(s.ccMappings().front().mapping.target == pan);
  CHECK_FALSE(s.learning());
  CHECK_FALSE(s.undo().empty());
  CHECK(s.ccMappings().size() == 3);
  CHECK(s.insert(0, 1) == EffectType::Compressor);
  CHECK(s.track(0).engine == EngineType::Plaits);
}

TEST_CASE("studio automation: every exposed control resolves to the same target in the editor and agent") {
  AutoRig r;
  for (int i = 1; i <= 6; ++i) r.s.setEngine(i - 1, static_cast<EngineType>(i));
  for (int i = 1; i <= 5; ++i) r.s.setInsert(i, 1, static_cast<EffectType>(i));
  const auto controls = controlCatalog(r.s);
  const auto params = catalog(r.s, "");
  REQUIRE(controls.size() > 1000);
  CHECK(controls.size() == params.size());
  for (auto ref : controls) {
    auto key = r.s.paramKey(ref);
    CAPTURE(key);
    CHECK(findControl(r.s, key) == ref);
    CHECK(params.contains(key));
  }
  CHECK(params.contains("master.fader"));
  CHECK(params.contains("delay.send.b"));
  CHECK_FALSE(params.contains("master.pan"));
  CHECK_FALSE(params.contains("reverb.send.b"));
  CHECK_FALSE(params.contains("delay.solo"));
  CHECK_FALSE(findControl(r.s, "track01.fader"));
  CHECK_THROWS(applyEdit(r.s, nlohmann::json::parse(R"({"params":{"master.pan":0.5}})")));
}

TEST_CASE("studio automation: searchable controls respond to names, CC, reset, group and strip filters") {
  AutoRig r;
  auto song = r.s.song();
  song.names[4] = "Signal";
  r.load(song);
  r.s.addMapping(kAnyChannel, 110, {4, kPan});
  auto results = r.view({"n", "Signal", " ", "pAn"});
  CHECK(results.find("1 result\n") != std::string::npos);
  CHECK(results.find("track5.pan") != std::string::npos);
  CHECK(results.find("CC110") != std::string::npos);
  CHECK(r.view({"/", "CC110", "Return", "a"}).find("track5.pan") != std::string::npos);
  REQUIRE(r.s.song().patterns[0].lanes.size() == 1);
  CHECK(r.s.song().patterns[0].lanes[0].target == "track5.pan");
  CHECK(r.view({"n", "♯", "Backspace", "no matches at all"}).find("No matches") != std::string::npos);
  CHECK(r.view({"n", "Tab", "Right", "CC110"}).find("No matches") != std::string::npos);
  CHECK(r.view({"n", "Tab", "Right", "CC110", "^U", "master.fader", "Return"}).find("master.fader") !=
        std::string::npos);
  CHECK(r.view({"n", "Return", "n", "TabReverse", "End"}).find("track5.pan") != std::string::npos);
  CHECK(r.view({"n", "Escape", "n", "master.fader", "dclick:15,5", "a"}).find("master.fader") != std::string::npos);
  CHECK(r.s.song().patterns[0].lanes.size() == 2);
  CHECK(r.view({"n", "track5.pan"}, 0, 60, 20).find("track5.pan") != std::string::npos);
}

TEST_CASE("studio automation: absolute and local positions stay aligned through linked patterns and screens") {
  AutoRig r;
  auto song = r.s.song();
  song.patterns[0].rows = 4;
  song.order[0].repeat = 3;
  song.order.push_back({"01", ""});
  r.load(song);
  r.view({"g", ">", "ShiftDown", "a", "g", "a"});
  REQUIRE(r.s.song().lanes.size() == 1);
  CHECK(r.s.song().lanes.front().points.front().row == 12.25);
  CHECK(r.s.song().patterns[0].lanes.front().points.front().row == .25);
  r.view({"g", "End", "Up", "Up", "g", "a"});
  CHECK(r.s.song().patterns[0].lanes.front().points.back().row == 2);
  r.view({"S", "Down", "Down", "Down", "U", "a"});
  CHECK(r.s.song().patterns[0].lanes.front().points.back().row == 3);
}

TEST_CASE("studio automation: one pass across linked repeats keeps the base mix and undoes together") {
  AutoRig r;
  auto song = r.s.song();
  song.patterns[0].rows = 2;
  song.patterns.push_back(Pattern{});
  song.patterns.back().id = "B";
  song.patterns.back().rows = 2;
  song.order[0].repeat = 2;
  song.order.push_back({"B", ""});
  r.s.setParam(pan, .125f);
  r.s.addMapping(0, 74, pan, 1.f, 0.f);
  r.load(song);
  AutomationWrite arm;
  arm.arm(r.s, *r.m, "track1.pan", 0);
  r.s.play();
  r.run(192);
  r.cc(127);
  r.cc(31);
  r.cc(60, 75);
  r.cc(0, 74, 1);
  auto step = arm.drain(r.s, *r.m, Shape::Smooth, 4);
  CHECK(step.warning.empty());
  CHECK(step.row == 0);
  REQUIRE(r.s.song().patterns[0].lanes.size() == 1);
  auto points = r.s.song().patterns[0].lanes[0].points;
  REQUIRE(points.size() == 1);
  CHECK(points[0].value == doctest::Approx(1.f - 2.f * 31 / 127));
  CHECK(points[0].shape == Shape::Smooth);
  CHECK(r.s.param(pan) == .125f);
  r.run(6000);
  r.cc(127);
  arm.drain(r.s, *r.m, Shape::Smooth, 4);
  r.run(6000);
  r.cc(0);
  arm.drain(r.s, *r.m, Shape::Smooth, 4);
  r.run(12000);
  r.cc(43);
  r.s.stop();
  r.run(128);
  auto final = arm.drain(r.s, *r.m, Shape::Smooth, 4, true);
  CHECK_FALSE(final.row.has_value());
  CHECK_FALSE(arm.armed());
  CHECK(r.s.song().patterns[1].lanes.empty());
  points = r.s.song().patterns[0].lanes[0].points;
  REQUIRE(points.size() == 2);
  CHECK(points[0].value == 1);
  CHECK(points[1].value == -1);
  CHECK(r.s.param(pan) == .125f);
  auto saved = r.s.song();
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == song);
  CHECK(r.s.param(pan) == .125f);
  CHECK_FALSE(r.s.redo().empty());
  CHECK(r.s.song() == saved);
  r.cc(0);
  CHECK(r.s.param(pan) == 1);
}

TEST_CASE("studio automation: previews ignored, holds forced, late polls separate runs and a new project cancels") {
  AutoRig r;
  constexpr ParamRef muted{0, kMute};
  r.s.addMapping(kAnyChannel, 74, muted);
  r.s.commitEdit();
  AutomationWrite arm;
  arm.arm(r.s, *r.m, "track1.mute", -1);
  r.s.previewSong(r.s.song());
  r.run(512);
  r.cc(127);
  r.s.stop();
  r.run(128);
  CHECK_FALSE(arm.drain(r.s, *r.m, Shape::Linear, 8).row);
  CHECK(r.s.song().lanes.empty());
  r.s.play();
  r.run(960);
  r.cc(127);
  r.s.play({3});
  r.run(1800);
  r.cc(63);
  auto step = arm.drain(r.s, *r.m, Shape::Linear, 8);
  CHECK(step.warning.empty());
  CHECK(step.row == 3.25);
  REQUIRE(r.s.song().lanes.size() == 1);
  const auto points = r.s.song().lanes[0].points;
  REQUIRE(points.size() == 2);
  CHECK(points[0] == Point{.125, 1, Shape::Hold});
  CHECK(points[1] == Point{3.25, 0, Shape::Hold});
  CHECK(r.s.param(muted) == 0);
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song().lanes[0].points.size() == 1);
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song().lanes.empty());
  r.cc(127);
  r.s.newProject("Another");
  arm.drain(r.s, *r.m, Shape::Hold, 4);
  CHECK_FALSE(arm.armed());
  CHECK(r.s.song().lanes.empty());
}

TEST_CASE("studio automation: graph drag spans both axes, respects zoom, and undoes as one gesture") {
  AutoRig r;
  auto song = r.s.song();
  r.view({"f", "drag:1,4,54,18"});
  auto lanes = r.s.song().patterns[0].lanes;
  REQUIRE(lanes.size() == 1);
  REQUIRE(lanes[0].points.size() == 2);
  CHECK(lanes[0].points.front().row == 0);
  CHECK(lanes[0].points.back().row == 64);
  CHECK(lanes[0].points.front().value == 6);
  CHECK(lanes[0].points.back().value == kFaderMinDb);
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song() == song);
  r.view({"f", "+", "+", "Q", "ShiftDown", "a", "drag:1,4,66,30"});
  lanes = r.s.song().patterns[0].lanes;
  REQUIRE(lanes.size() == 1);
  REQUIRE(lanes[0].points.size() == 2);
  CHECK(lanes[0].points.front().row == 0);
  CHECK(lanes[0].points.back().row == 16);
  CHECK(lanes[0].points.back().value == kFaderMinDb);
  CHECK_FALSE(r.s.undo().empty());
  lanes = r.s.song().patterns[0].lanes;
  REQUIRE(lanes.size() == 1);
  REQUIRE(lanes[0].points.size() == 1);
  CHECK(lanes[0].points.front().row == .125);
}

TEST_CASE("studio automation: terminal and agent copy and stretch a selection with safe paste and undo") {
  AutoRig a, b;
  auto song = a.s.song();
  song.patterns[0].lanes = {{"track1.pan", {{0, -.5f}, {.5, .5f, Shape::Smooth}, {1, 0}}}};
  a.load(song);
  b.load(song);
  a.view({"z", "Down", "y", "Down", "z", "Down", "Down", "V"});
  applyEdit(b.s, nlohmann::json::parse(R"({"ops":[{"op":"curve","action":"copy","target":"track1.pan",
    "pattern":"01","from":0,"through":1,"row":2,"length":2}]})"));
  auto after = a.s.song();
  CHECK(after == b.s.song());
  auto points = after.patterns[0].lanes[0].points;
  REQUIRE(points.size() == 6);
  CHECK(points[4] == Point{3, .5f, Shape::Smooth});
  CHECK(a.view({"z", "Down", "y", "Down", "V"}).find("Destination contains points") != std::string::npos);
  CHECK_THROWS(applyEdit(b.s, nlohmann::json::parse(R"({"ops":[{"op":"curve","action":"copy","target":"track1.pan",
    "pattern":"01","from":0,"through":1,"row":2}]})")));
  CHECK(after == a.s.song());
  CHECK(b.s.song() == after);
  CHECK_FALSE(a.s.undo().empty());
  CHECK(a.s.song() == song);
  a.view({"z", "Down", "^X", "g", "V"});
  auto moved = a.s.song();
  CHECK(moved.patterns[0].lanes.empty());
  REQUIRE(moved.lanes.size() == 1);
  CHECK(moved.lanes[0].points.back().row == 2);
  a.view({"g", "Tab", "Down", "z", "Down", "r", "o", "^U", "0", ".", "2", "Return"});
  REQUIRE(a.s.song().lanes[0].points.size() == 3);
  CHECK(a.s.song().lanes[0].points[0].value == doctest::Approx(.2));
  CHECK(a.s.song().lanes[0].points[1].value == doctest::Approx(.7));
}

TEST_CASE("studio automation: changing device types bypasses the old curves and leaves the points recoverable") {
  AutoRig r;
  auto& s = r.s;
  s.setEngine(0, EngineType::Plaits);
  s.setInsert(0, 0, EffectType::Compressor);
  Song original;
  original.lanes = {{"track1.fx1.ratio", {{0, 4}}}, {"track1.pan", {{2, .4f}}}};
  original.patterns[0].lanes = {{"track1.fx1.on", {{1, 0}}}, {"track1.plaits.poly", {{3, 4}}}};
  r.load(original);
  SUBCASE("interactive switch, undo and reload") {
    s.setInsert(0, 0, EffectType::Chorus);
    s.setEngine(0, EngineType::Chip);
    s.commitEdit();
  }
  SUBCASE("a batch with track labeling") {
    applyEdit(s, nlohmann::json::parse(R"({"tracks":[{"track":1,"engine":"chip","name":"New"}],
      "inserts":[{"scope":"track1","slot":1,"type":"chorus"}]})"));
    s.commitEdit();
    CHECK(s.song().names[0] == "New");
  }
  const auto after = s.song();
  REQUIRE(after.patterns[0].lanes.size() == 2);
  REQUIRE(after.lanes.size() == 2);
  CHECK_FALSE(after.patterns[0].lanes[0].enabled);
  CHECK_FALSE(after.patterns[0].lanes[1].enabled);
  CHECK_FALSE(after.lanes[0].enabled);
  CHECK(after.lanes[1].enabled);
  CHECK(after.lanes[0].points == original.lanes[0].points);
  CHECK(s.timeline(after)->warnings.empty());
  REQUIRE_FALSE(s.undo().empty());
  CHECK(s.song() == original);
  CHECK(s.insert(0, 0) == EffectType::Compressor);
  std::string error;
  REQUIRE(s.save(error));
  REQUIRE(s.load(s.name(), error));
  CHECK(s.song() == original);
}

TEST_CASE("studio automation: replacement curves supplied in a batch address the new device") {
  AutoRig r;
  r.s.setInsert(0, 0, EffectType::Compressor);
  Song old;
  old.lanes = {{"track1.fx1.on", {{0, 1}}}};
  r.load(old);
  applyEdit(r.s, nlohmann::json::parse(R"({
    "inserts":[{"scope":"track1","slot":1,"type":"chorus"}],
    "song":{"automation":[{"target":"track1.fx1.on","points":[{"row":3,"value":0}]}]}})"));
  REQUIRE(r.s.song().lanes.size() == 1);
  CHECK(r.s.song().lanes[0].enabled);
  CHECK(r.s.song().lanes[0].points[0].row == 3);
}
