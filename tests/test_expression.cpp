#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/automation.h"
#include "studio/controls.h"
#include "studio/expression.h"
#include "studio/midi_file.h"
#include "studio/overdub.h"
#include "ui/app.h"

using namespace ion;
namespace {
struct ExpressionProbe : Engine {
  int bend = 0, wheel = 0, atAttack = -1;
  EngineType type() const override { return EngineType::Chip; }
  void noteOn(uint8_t, uint8_t) override { atAttack = bend; }
  void noteOff(uint8_t) override {}
  void controlChange(uint8_t cc, uint8_t v) override {
    if (cc == 1) wheel = v;
  }
  void pitchBend(int v) override { bend = v; }
  void allNotesOff() override {}
  void setParam(int, float) override {}
  void render(float*, float*, std::size_t) override {}
  int voiceCount() const override { return 0; }
};
struct ExpressionRig {
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("ion-expression-" + std::to_string(std::random_device{}()));
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m, Paths::under(path), cfg};
  ExpressionRig() { s.newProject("Expression"); }
  ~ExpressionRig() { std::filesystem::remove_all(path); }
  ExpressionProbe* probe(int t = 0) {
    auto* p = new ExpressionProbe;
    Command c;
    c.type = Command::Type::SetEngine;
    c.track = static_cast<uint16_t>(t);
    c.engine = p;
    REQUIRE(m->pushCommand(c));
    return p;
  }
  void load(Song song) {
    std::string error;
    REQUIRE(s.setSong(std::move(song), "setup", error));
    s.commitEdit();
  }
  void blocks(int n = 1) {
    float out[2 * kBlockSize]{};
    while (n--) m->process(out, kBlockSize);
    s.tick();
  }
  void send(MidiMessage e) { REQUIRE(m->pushMidi({e})); }
  std::string view(ui::ScreenId id, const std::vector<std::string>& keys) {
    return ui::snapshot(s, *m, id, 110, 30, false, false, 0, keys);
  }
};
const Lane& laneFor(const std::vector<Lane>& lanes, const std::string& name) {
  auto it = std::find_if(lanes.begin(), lanes.end(), [&](auto& l) { return l.target == name; });
  REQUIRE(it != lanes.end());
  return *it;
}
}  // namespace

TEST_CASE("studio expression: all 14-bit bends and channel pressure and wheel values preserve MIDI precision") {
  for (int kind = 0; kind < kExpressionCount; ++kind) {
    const int lo = kind == kMidiBend ? -8192 : 0;
    const int hi = kind == kMidiBend ? 8191 : 127;
    for (int n = lo; n <= hi; ++n) {
      auto msg = expressionMessage(kind, n & 15, static_cast<float>(n));
      REQUIRE(msg.channel() == (n & 15));
      auto value = expressionEvent(msg);
      REQUIRE(value);
      CHECK(value->param == kind);
      CHECK(value->value == n);
    }
  }
  CHECK_FALSE(expressionEvent({0xb0, 64, 127}));
  CHECK_FALSE(expressionEvent({0xa0, 60, 72}));
  CHECK_FALSE(expressionEvent({0xe0, 255, 0}));
}

TEST_CASE("studio expression: live input is volatile, touch is brief, stop restores live and panic restores base") {
  ExpressionRig r;
  auto* p = r.probe();
  const auto bend = expressionRef(0, kMidiBend);
  const auto wheel = expressionRef(0, kMidiWheel);
  r.s.setParam(bend, -700);
  r.s.setParam(wheel, 76);
  Song song;
  song.lanes = {{"track1.midi.bend", {{0, 512}}}, {"track1.midi.wheel", {{0, 46}}}};
  song.patterns[0].notes.push_back({0, 0, 60, 64, 3});
  song.patterns[0].lanes = {{"track1.midi.bend", {{1, -1025}}}};
  r.load(song);
  r.blocks();
  CHECK(p->bend == -700);
  CHECK(p->wheel == 76);
  r.send(expressionMessage(kMidiBend, 0, -315));
  r.send({0xb0, 1, 65});
  r.blocks();
  CHECK(p->bend == -315);
  CHECK(p->wheel == 65);
  r.s.play({1});
  r.blocks();
  CHECK(p->bend == -1025);
  CHECK(p->atAttack == -1025);
  CHECK(p->wheel == 46);
  r.send(expressionMessage(kMidiBend, 0, 2536));
  r.blocks(2);
  CHECK(p->bend == 2536);
  r.blocks(82);
  CHECK(p->bend == -1025);
  r.s.stop();
  r.blocks();
  CHECK(p->bend == 2536);
  CHECK(p->wheel == 65);
  CHECK(r.s.param(bend) == -700);
  CHECK(r.s.param(wheel) == 76);
  r.s.panic();
  r.blocks();
  CHECK(p->bend == -700);
  CHECK(p->wheel == 76);
  r.send({0xe0, 0, 0});
  r.blocks();
  CHECK(p->bend == -8192);
  r.s.setChannel(0, 8);
  r.blocks();
  CHECK(p->bend == -700);
}

TEST_CASE("studio expression: pressure drives a mod route in playback and a header change restores the lane") {
  ExpressionRig r;
  r.probe();
  ParamRef pan{0, kPan};
  r.s.setModTarget(0, 0, pan);
  r.s.setParam(routeRef(0, 0, kRouteSource), kSrcAftertouch);
  r.s.setParam(routeRef(0, 0, kRouteDepth), .25f);
  Song s;
  s.lanes = {{"track1.midi.pressure", {{0, 127}}}};
  r.load(s);
  r.blocks(3);
  auto live = [&] { return r.m->status().modLive[0][0].load(); };
  CHECK(live() == doctest::Approx(.5f));
  r.s.play();
  r.blocks(3);
  CHECK(live() == doctest::Approx(.75f));
  s.names[0] = "Connected";
  r.load(s);
  r.blocks(3);
  r.blocks(3);
  CHECK(live() == doctest::Approx(.75f));
  r.s.stop();
  r.blocks(3);
  CHECK(live() == doctest::Approx(.5f));
  r.send({0xd0, 127, 0});
  r.blocks(2);
  CHECK(live() == doctest::Approx(.75f));
}

TEST_CASE("studio expression: tracker overdubs record notes and smooth controller gestures as one undo") {
  ExpressionRig r;
  Song song;
  song.bpm = 125;  // 5760 audio frames per row
  song.patterns[0].rows = 3;
  song.order[0].repeat = 2;
  r.load(song);
  const auto before = r.s.song();
  CaptureTarget dest;
  dest.expression = ExpressionCapture::Pattern;
  Overdub capture;
  capture.arm(r.s, *r.m);
  r.s.play({3});
  r.send({0x90, 60, 90});
  r.send({0xe0, 0, 64});
  r.send({0xb0, 1, 25});
  r.send({0xd0, 9, 0});
  r.send({0xd1, 97, 0});
  r.blocks(9);
  CHECK(capture.drain(r.s, *r.m, dest).empty());
  r.send(expressionMessage(kMidiBend, 0, 100));
  r.send(expressionMessage(kMidiBend, 0, 167));
  r.blocks(9);
  CHECK(capture.drain(r.s, *r.m, dest).empty());
  r.send(expressionMessage(kMidiBend, 0, -240));
  r.blocks(45);
  r.send({0x80, 60, 0});
  r.send(expressionMessage(kMidiBend, 0, 0));
  r.blocks(1);
  CHECK(capture.drain(r.s, *r.m, dest, true).empty());
  const auto& p = r.s.song().patterns[0];
  REQUIRE(p.notes.size() == 1);
  CHECK(p.notes[0].gate == doctest::Approx(.7));
  REQUIRE(p.lanes.size() == 3);
  CHECK(r.s.song().lanes.empty());
  CHECK(laneFor(p.lanes, "track1.midi.bend").points == std::vector<Point>{{0, 0, Shape::Linear},
                                                                          {3. / 32, 167, Shape::Linear},
                                                                          {6. / 32, -240, Shape::Hold},
                                                                          {22. / 32, 0, Shape::Hold}});
  CHECK(laneFor(p.lanes, "track1.midi.wheel").points[0].value == 25);
  CHECK(laneFor(p.lanes, "track1.midi.pressure").points[0].value == 9);
  auto edited = r.s.song();
  r.s.undo();
  CHECK(r.s.song() == before);
  r.s.redo();
  CHECK(r.s.song() == edited);
}

TEST_CASE("studio expression: song mode keeps repeat timing, layered channels and CC1 assignments") {
  ExpressionRig r;
  r.s.setChannel(1, 0);
  r.s.addMapping(0, 1, {0, kPan});
  Song song;
  song.patterns[0].rows = 2;
  song.order[0].repeat = 3;
  r.load(song);
  CaptureTarget dest;
  dest.expression = ExpressionCapture::Song;
  dest.allChannels = true;
  Overdub capture;
  capture.arm(r.s, *r.m);
  r.send({0xd0, 5, 0});
  r.blocks();
  CHECK(capture.drain(r.s, *r.m, dest).empty());
  CHECK(r.s.song().lanes.empty());
  r.s.play({4});
  r.send({0xe0, 1, 0});
  r.send({0xb0, 1, 127});
  r.send({0xd2, 127, 0});
  r.blocks();
  CHECK(capture.drain(r.s, *r.m, dest).empty());
  const auto& lanes = r.s.song().lanes;
  REQUIRE(lanes.size() == 3);
  CHECK(laneFor(lanes, "track1.midi.bend").points == std::vector<Point>{{4, -8191, Shape::Hold}});
  CHECK(laneFor(lanes, "track2.midi.bend").points == std::vector<Point>{{4, -8191, Shape::Hold}});
  CHECK(laneFor(lanes, "track3.midi.pressure").points == std::vector<Point>{{4, 127, Shape::Hold}});
  CHECK(r.s.param({0, kPan}) == 1);
  dest.expression = ExpressionCapture::Off;
  r.send({0xd0, 123, 0});
  r.blocks();
  CHECK(capture.drain(r.s, *r.m, dest, true).empty());
  CHECK(r.s.song().lanes.size() == 3);
  CHECK(r.s.song().patterns[0].lanes.empty());
}

TEST_CASE("studio expression: a bypassed lane cannot swallow the rest of a pass") {
  ExpressionRig r;
  Song s;
  s.lanes = {{"track1.midi.bend", {{1, 1}}, false}};
  r.load(s);
  CaptureTarget dest;
  dest.expression = ExpressionCapture::Song;
  Overdub capture;
  capture.arm(r.s, *r.m);
  r.s.play();
  r.send({0xe0, 0, 30});
  r.send({0x90, 60, 67});
  r.blocks(7);
  auto warning = capture.drain(r.s, *r.m, dest, true);
  CHECK(warning.find("bypassed") != std::string::npos);
  CHECK(r.s.song().lanes == s.lanes);
  CHECK(r.s.song().patterns[0].notes.size() == 1);
}

TEST_CASE("studio expression: recording one native gesture from Automation leaves the base untouched") {
  for (int kind = 0; kind < kExpressionCount; ++kind) {
    ExpressionRig r;
    r.probe();
    auto ref = expressionRef(0, kind);
    auto key = r.s.paramKey(ref);
    AutomationWrite writer;
    writer.arm(r.s, *r.m, key, -1);
    r.s.play();
    r.send(expressionMessage(kind, 1, 22));
    r.send(expressionMessage(kind, 0, 17));
    r.send(expressionMessage((kind + 1) % kExpressionCount, 0, 45));
    r.blocks(14);
    r.send(expressionMessage(kind, 0, 99));
    r.blocks(1);
    auto report = writer.drain(r.s, *r.m, Shape::Linear, 8, true);
    CHECK(report.warning.empty());
    REQUIRE(r.s.song().lanes.size() == 1);
    CHECK(laneFor(r.s.song().lanes, key).points == std::vector<Point>{{0, 17}, {.125, 99}});
    CHECK(r.s.param(ref) == 0);
    CHECK(r.m->params().get(ref) == 0);
  }
}

TEST_CASE("studio expression: shared lane and parameter keys survive agent edits and persistence") {
  ExpressionRig r;
  applyEdit(r.s, nlohmann::json::parse(R"({
    "params":{"track1.midi.pressure":48},
    "ops":[{"op":"point","target":"track2.midi.bend","row":3.25,"value":-1507},
           {"op":"point","pattern":"01","target":"track1.midi.wheel","row":2.1,"value":100}]
  })"));
  CHECK_FALSE(findControl(r.s, "group1.midi.bend"));
  CHECK(findControl(r.s, "track8.midi.pressure") == expressionRef(7, kMidiPressure));
  const auto before = r.s.song();
  std::string error;
  auto json = r.s.toJson();
  REQUIRE(r.s.fromJson(json, error));
  CHECK(r.s.song() == before);
  CHECK(r.s.param(expressionRef(0, kMidiPressure)) == 48);
  CHECK_THROWS(applyEdit(r.s, nlohmann::json::parse(R"({"params":{"track1.midi.bend":8192}})")));
}

TEST_CASE("studio expression: direct shortcuts expose all three gestures without learning") {
  ExpressionRig r;
  using ui::ScreenId;
  CHECK(r.view(ScreenId::Automation, {"Y"}).find("track1.midi.bend") != std::string::npos);
  CHECK(r.view(ScreenId::Automation, {"Y", "Y"}).find("track1.midi.wheel") != std::string::npos);
  CHECK(r.view(ScreenId::Automation, {"Y", "Y", "Y"}).find("track1.midi.pressure") != std::string::npos);
  CHECK(r.view(ScreenId::Tracker, {}).find("Y Expr·pat") != std::string::npos);
  CHECK(r.view(ScreenId::Tracker, {"Y"}).find("Y Expr·song") != std::string::npos);
  CHECK(r.view(ScreenId::Tracker, {"Y", "Y"}).find("Y Notes only") != std::string::npos);
}

TEST_CASE("studio expression: a standard MIDI file keeps exact channel pressure, wheel and bend breakpoints") {
  ExpressionRig r;
  smf::Sequence seq;
  seq.tracks = {"Controls"};
  seq.events = {{0, 0, {0xeb, 1, 0}},    {0, 0, {0xdb, 91, 0}},   {0, 0, {0xbb, 1, 10}},      {55, 0, {0xeb, 4, 117}},
                {273, 0, {0xdb, 31, 0}}, {505, 0, {0xbb, 1, 84}}, {509, 0, {0xeb, 127, 127}}, {698, 0, {0xdb, 0, 0}},
                {699, 0, {0xeb, 0, 64}}, {730, 0, {0xbb, 1, 0}}};
  seq.length = 960;
  auto report = importMidi(r.s, smf::readSequence(smf::writeSequence(seq)));
  CHECK(report.notes == 0);
  CHECK(report.controls == 10);
  REQUIRE(report.routes.size() == 1);
  CHECK_FALSE(report.routes.front().installed);
  CHECK(r.s.track(report.routes.front().track).channel == 11);
  REQUIRE(r.s.song().lanes.size() == 3);
  const auto copy = exportMidi(r.s, {}, report);
  CHECK(report.controls == 10);
  CHECK(report.warnings.empty());
  auto round = smf::readSequence(smf::writeSequence(copy));
  REQUIRE(round.events.size() == seq.events.size());
  auto addresses = [](const smf::Sequence& file) {
    std::vector<std::tuple<uint64_t, uint8_t, uint8_t, uint8_t>> result;
    for (auto e : file.events) result.emplace_back(e.tick, e.msg.status, e.msg.data1, e.msg.data2);
    std::sort(result.begin(), result.end());
    return result;
  };
  CHECK(addresses(round) == addresses(seq));
  MidiOutOptions opt;
  opt.expression = false;
  CHECK(exportMidi(r.s, opt, report).events.empty());
  CHECK_FALSE(report.warnings.empty());
}

TEST_CASE("studio expression: exported ranges start at the interpolated control and finish at neutral") {
  ExpressionRig r;
  Song song;
  song.lanes = {{"track1.midi.bend", {{0, 0}, {2, 4096}}}, {"track1.midi.pressure", {{0, 20}}}};
  song.patterns[0].lanes = {{"track1.midi.pressure", {{1, 72}}}};
  r.load(song);
  MidiReport report;
  auto data = exportMidi(r.s, {0, 1, 2}, report);
  CHECK(data.length == 240);
  std::vector<std::pair<uint64_t, int>> bends, pressure;
  for (auto e : data.events) {
    auto x = expressionEvent(e.msg);
    REQUIRE(x);
    if (x->param == kMidiBend)
      bends.emplace_back(e.tick, x->value);
    else if (x->param == kMidiPressure)
      pressure.emplace_back(e.tick, x->value);
  }
  REQUIRE(bends.size() > 5);
  CHECK(bends.front().first == 0);
  CHECK(bends.front().second == 2048);
  CHECK(bends.back().first == 240);
  CHECK(bends.back().second == 0);
  CHECK(pressure == std::vector<std::pair<uint64_t, int>>{{0, 72}, {240, 0}});
  CHECK(report.controls == static_cast<int>(bends.size() + pressure.size()));
}

TEST_CASE("studio expression: CC1 mapping, duplicate addresses and file opt out are explicit") {
  ExpressionRig r;
  smf::Sequence seq;
  seq.tracks = {"Control"};
  seq.events = {{0, 0, {0xb1, 1, 127}}, {120, 0, {0xb1, 1, 0}}};
  seq.length = 960;
  REQUIRE(r.s.addMapping(1, 1, {3, kPan}) >= 0);
  MidiInOptions in;
  SUBCASE("assigned") {
    in.controllers = true;
    auto report = importMidi(r.s, seq, in);
    CHECK(report.controls == 2);
    CHECK(report.routes.empty());
    REQUIRE(r.s.song().lanes.size() == 1);
    CHECK(r.s.song().lanes[0].target == "track4.pan");
    Song song = r.s.song();
    song.lanes.push_back({"track2.midi.wheel", {{0, 48}}});
    r.load(song);
    MidiOutOptions opt;
    opt.controllers = true;
    auto data = exportMidi(r.s, opt, report);
    CHECK(data.events.size() == 2);
    CHECK_FALSE(report.warnings.empty());
  }
  SUBCASE("disabled") {
    in.expression = false;
    auto report = importMidi(r.s, seq, in);
    CHECK(report.controls == 0);
    CHECK(r.s.song().lanes.empty());
    CHECK_FALSE(report.warnings.empty());
  }
  SUBCASE("channel conflict") {
    r.s.setChannel(1, 0);
    Song song;
    song.lanes = {{"track1.midi.bend", {{0, -300}}}, {"track2.midi.bend", {{0, 800}}}};
    r.load(song);
    MidiReport report;
    auto data = exportMidi(r.s, {}, report);
    REQUIRE(data.events.size() == 2);
    CHECK(expressionEvent(data.events.front().msg)->value == -300);
    CHECK_FALSE(report.warnings.empty());
    auto single = exportMidi(r.s, {1}, report);
    REQUIRE(single.events.size() == 2);
    CHECK(expressionEvent(single.events.front().msg)->value == 800);
    CHECK(report.warnings.empty());
  }
}

TEST_CASE("studio expression: dense high-resolution input preserves endpoints and reports thinning") {
  ExpressionRig r;
  smf::Sequence seq;
  seq.length = 240;
  seq.tracks = {"Dense input"};
  for (uint64_t t = 0; t <= seq.length; ++t)
    seq.events.push_back({t, 0, expressionMessage(kMidiBend, 0, static_cast<float>(t))});
  auto report = importMidi(r.s, seq);
  REQUIRE(r.s.song().lanes.size() == 1);
  const auto& points = r.s.song().lanes[0].points;
  CHECK(report.bends == 241);
  CHECK(report.ccEvents() == 0);
  REQUIRE(points.size() == 65);
  CHECK(points.front().row == 0);
  CHECK(points.front().value == 0);
  CHECK(points.back().row == 1);
  CHECK(points.back().value == 240);
  REQUIRE(report.warnings.size() >= 1);
  CHECK(report.warnings.back().find("dense expression") != std::string::npos);
}
