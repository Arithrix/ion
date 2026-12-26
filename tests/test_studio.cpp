#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <random>
#include <nlohmann/json.hpp>
#include "project/session.h"

#include "studio/next_chord.h"

using namespace ion;
namespace {
struct Probe : Engine {
  int64_t frame = 0;
  int on = 0, off = 0, held = 0;
  int64_t first = -1;
  float value = 0;
  EngineType type() const override { return EngineType::Chip; }
  void noteOn(uint8_t, uint8_t) override { if (!on++) first = frame; ++held; }
  void noteOff(uint8_t) override { ++off; --held; }
  void controlChange(uint8_t, uint8_t) override {}
  void pitchBend(int) override {}
  void allNotesOff() override { held = 0; }
  void setParam(int index, float v) override { if (index == 0) value = v; }
  void render(float*, float*, std::size_t frames) override { frame += static_cast<int64_t>(frames); }
  int voiceCount() const override { return held; }
};

struct StudioRig {
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Config cfg;
  Session s{*m, Paths::under(std::filesystem::temp_directory_path()/("studio-test-"+std::to_string(std::random_device{}()))), cfg};
  std::string error;
  StudioRig() { s.newProject("untitled"); }
  ~StudioRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  Probe* probe(int tr = 0) {
    auto* p = new Probe;
    Command c;
    c.type = Command::Type::SetEngine;
    c.track = static_cast<uint16_t>(tr);
    c.engine = p;
    REQUIRE(m->pushCommand(c));
    return p;
  }
  void run(int frames) {
    float discard[2*256];
    while (frames > 0) {
      const int n = std::min(256, frames);
      m->process(discard, static_cast<std::size_t>(n));
      frames -= n;
    }
    s.tick();
  }
};
}  // namespace

TEST_CASE("studio: validation rejects malformed agent edits before mutating the session") {
  StudioRig r;
  Song song;
  song.names[0] = "Input";
  REQUIRE(r.s.setSong(song, "rename", r.error));
  const auto original = nlohmann::json::parse(r.s.toJson());
  for (auto bad : {nlohmann::json(-1), nlohmann::json(1.5), nlohmann::json("64"), nlohmann::json(0x100000001ULL)}) {
    auto doc = original;
    doc["song"]["patterns"][0]["rows"] = bad;
    CHECK_FALSE(r.s.fromJson(doc.dump(), r.error));
    CHECK(r.s.song() == song);
  }
  auto j = original["song"];
  j["patterns"][0]["notes"] = {{{"track",1},{"note",0},{"row",0},{"veloctiy",1}}};
  CHECK_THROWS_AS(readSong(j), std::invalid_argument);
  CHECK_THROWS_AS(readSong({{"patterns", nlohmann::json::array()}}), std::invalid_argument);
  j = original["song"];
  j["order"][0]["pattern"] = "missing";
  CHECK_THROWS_AS(readSong(j), std::invalid_argument);
  CHECK(r.s.fromJson(R"({"format":10})", r.error));
  CHECK(r.s.song() == Song{});
}

TEST_CASE("studio: draft, notes, order, curves and clips serialize losslessly") {
  Song song;
  song.harmony.draft.emplace_back().quality = "maj13#11";
  song.order[0].repeat = 3;
  song.patterns[0].clips.push_back({"media.wav"});
  song.lanes.push_back({"track1.pan", {{2.25,0.75f,Shape::Smooth}}});
  writeDraft(song, 0, 3, 2, false);
  normalizeSong(song);
  CHECK(song.patterns[0].notes.size() == 7);
  CHECK_THROWS(writeDraft(song, 0, 3, 2, false));
  CHECK_NOTHROW(writeDraft(song, 0, 3, 2, true));
  CHECK(readSong(writeSong(song)) == song);
}

TEST_CASE("studio: chord palette stays ordered, distinct and playable in every mode") {
  Harmony h;
  Chord c;
  for (const auto& scale : scales()) {
    h.scale = scale.id;
    for (const auto& q : qualities()) {
      c.quality = q.id;
      c.custom = {0,4,7,10,14,18,21,33};
      for (int deg = 1; deg <= 7; ++deg) {
        c.degree = deg;
        c.inversion = deg-1;
        c.bass = deg;
        h.octave = deg-1;
        const auto v = voiceChord(h,c);
        REQUIRE(!v.name.empty());
        REQUIRE(v.pitches.front() >= 0);
        REQUIRE(v.pitches.back() <= 127);
        REQUIRE(v.pitches.front()%12 == c.bass);
        REQUIRE(std::is_sorted(v.pitches.begin(),v.pitches.end()));
        REQUIRE(std::adjacent_find(v.pitches.begin(),v.pitches.end()) == v.pitches.end());
      }
    }
  }
}
TEST_CASE("studio: automation shapes and duplicate point update") {
  Lane l{"master.fader", {{0,-6},{4,0}}};
  CHECK(laneValue(l.points,-1,4) == 4);
  CHECK(laneValue(l.points,2,4) == -3);
  putPoint(l,{0,-6,Shape::Hold});
  CHECK(l.points.size() == 2);
  CHECK(laneValue(l.points,3,4) == -6);
  CHECK(laneValue(l.points,4,4) == 0);
  putPoint(l,{0,-6,Shape::Smooth});
  CHECK(laneValue(l.points,1,4) == doctest::Approx(-5.0625));
}
TEST_CASE("studio: linked patterns, swing, tempo override and fractional rows") {
  Song song;
  song.swing = 0.5;
  song.patterns[0].rows = 3;
  song.order[0].repeat = 2;
  song.order.push_back({"01", "alternate", 1, 0, 60});
  const auto t = compileTimeline(song);
  CHECK(t->count() == 9);
  CHECK(t->duration() == 72000);
  CHECK(t->frameAt(0.5) == 4500);
  CHECK(t->frameAt(1) == 9000);
  CHECK(t->frameAt(2) == 12000);
  CHECK(t->rowAt(9000) == 1);
  CHECK(t->rows[4].repeat == 1);
  CHECK(t->rows[6].bpm == 60);
  CHECK(song.startRow(1) == 6);
}
TEST_CASE("studio: exact triggering on a single strip even with shared channel, stale offs ignored") {
  StudioRig r;
  auto* a = r.probe();
  auto* b = r.probe(1);
  r.s.setChannel(1, 0);
  Song song;
  song.patterns[0].notes = {{0,0,0,1,2,0.25},{1,0,0,1,2}};
  REQUIRE(r.s.setSong(song,"edit",r.error));
  r.s.play();
  r.run(14080);
  CHECK(a->first == 1500);
  CHECK(a->on == 2);
  CHECK(a->off == 1);
  CHECK(a->held == 1);
  CHECK(b->on == 0);
  song.patterns[0].notes.clear();
  REQUIRE(r.s.setSong(song,"erase",r.error));
  r.s.tick();
  r.run(64);
  CHECK(a->held == 0);
  CHECK(r.m->transport().playing.load());
  r.s.stop();
  r.run(64);
  CHECK_FALSE(r.m->transport().playing.load());
}
TEST_CASE("studio: song document undo and file round trip") {
  StudioRig r;
  Song song;
  song.patterns[0].rows = 16;
  song.harmony.draft.push_back({});
  REQUIRE(r.s.setSong(song, "chord draft", r.error));
  REQUIRE(r.s.save(r.error));
  CHECK_FALSE(r.s.dirty());
  CHECK(r.s.undo() == "chord draft");
  CHECK(r.s.song() == Song{});
  CHECK(r.s.redo() == "chord draft");
  CHECK(r.s.song() == song);
  r.s.newProject("other");
  REQUIRE(r.s.load("untitled", r.error));
  CHECK(r.s.song() == song);
  CHECK_FALSE(r.s.canUndo());
}
TEST_CASE("studio: playback loops at arbitrary row boundaries and leaves base settings alone") {
  StudioRig r;
  auto* probe = r.probe();
  Song song;
  song.patterns[0].notes.push_back({1,0,0,1,3});
  song.lanes.push_back({"track1.fader", {{0,-10},{4,-20}}});
  r.s.setParam({0,kFader},-3);
  REQUIRE(r.s.setSong(song,"loop",r.error));
  r.s.play({1,LoopMode::Range,1,2});
  r.run(18176);
  CHECK(r.m->transport().loops.load() == 3);
  CHECK(probe->on == 4);
  CHECK(probe->off == 3);
  CHECK(r.s.param({0,kFader}) == -3);
  r.s.panic();
  r.run(64);
  CHECK_FALSE(r.m->transport().playing.load());
  CHECK(probe->held == 0);
}

#include "ui/app.h"
#include "ui/screens.h"
#include "studio/bounce.h"
#include "audio/wav.h"

TEST_CASE("studio exchange: a stale human save cannot overwrite a newer agent edit") {
  StudioRig r;
  REQUIRE(r.s.save(r.error));
  auto m2=std::make_unique<Module>();
  Session other(*m2,r.s.paths(),r.cfg);
  REQUIRE(other.load("untitled",r.error));
  auto next=other.song();
  next.bpm=95;
  REQUIRE(other.setSong(next,"bpm",r.error));
  REQUIRE(other.save(r.error));
  CHECK(r.s.changedOnDisk());
  CHECK_FALSE(r.s.save(r.error));
  CHECK(r.error.find("changed")!=std::string::npos);
  REQUIRE(r.s.saveAs("copy",r.error));
  REQUIRE(r.s.load("untitled",r.error));
  CHECK(r.s.song().bpm==95);
}
TEST_CASE("studio: edit from chords through tracker, clone and undo, no sidecar required") {
  StudioRig r;
  auto frame=[&](ui::ScreenId screen,std::vector<std::string> keys) {
    return ui::snapshot(r.s,*r.m,screen,100,32,false,false,0,keys);
  };
  auto screen=frame(ui::ScreenId::Chords,{"t","Return","i"});
  CHECK(screen.find("TRACKER")!=std::string::npos);
  REQUIRE(r.s.song().harmony.draft.size()==1);
  CHECK(r.s.song().harmony.draft.front().quality=="seventh");
  CHECK(r.s.song().patterns[0].notes.size()==4);
  CHECK(r.s.track(0).engine==EngineType::Plaits);
  CHECK(r.s.undo()=="Chords → tracker");
  CHECK(r.s.song().patterns[0].notes.empty());
  CHECK(r.s.redo()=="Chords → tracker");
  screen=frame(ui::ScreenId::Tracker,{"Tab","+","y","Down","V"});
  REQUIRE(r.s.song().patterns[0].notes.size()==8);
  CHECK(r.s.song().patterns[0].notes[0].velocity==97);
  screen=frame(ui::ScreenId::Arrange,{"r","u","h","^U","A","Return"});
  REQUIRE(r.s.song().order.size()==2);
  REQUIRE(r.s.song().patterns.size()==2);
  CHECK(r.s.song().patterns[1].name=="A");
  CHECK(r.s.song().patterns[0].id!=r.s.song().patterns[1].id);
  screen=frame(ui::ScreenId::Automation,{"a","Down","Left","c","g","a"});
  REQUIRE(r.s.song().lanes.size()==1);
  REQUIRE(r.s.song().patterns[0].lanes.size()==1);
  CHECK(r.s.song().patterns[0].lanes[0].points.size()==2);
  CHECK(r.s.song().patterns[0].lanes[0].points[1].shape==Shape::Hold);
  REQUIRE(r.s.save(r.error));
  const auto saved=r.s.song();
  r.s.newProject("new");
  REQUIRE(r.s.load("untitled",r.error));
  CHECK(r.s.song()==saved);
}

TEST_CASE("studio UI: step capture preserves held chords, filters channels and disarms") {
  StudioRig r;
  auto screen=ui::makeTrackerScreen();
  ui::Context ctx(r.s,*r.m,nullptr,nullptr);
  screen->tick(ctx);
  screen->onEvent(ctx,ftxui::Event::F9);
  auto send=[&](MidiMessage msg){
    REQUIRE(r.m->pushMidi({msg}));
    r.run(64);
    screen->tick(ctx);
  };
  send({0x91,0,1});
  CHECK(r.s.song().patterns[0].notes.empty());
  send({0x90,0,32});
  send({0x90,1,54});
  send({0x90,0,0});
  CHECK(ctx.cursor.row==0);
  send({0x80,1,0});
  CHECK(ctx.cursor.row==1);
  REQUIRE(r.s.song().patterns[0].notes.size()==2);
  CHECK(r.s.song().patterns[0].notes[1].velocity==54);
  screen->leave(ctx);
  send({0x90,2,12});
  CHECK(r.s.song().patterns[0].notes.size()==2);
}

TEST_CASE("studio UI: CC automation recording writes to selected target only") {
  StudioRig r;
  auto screen=ui::makeAutomationScreen();
  ui::Context ctx(r.s,*r.m,nullptr,nullptr);
  ctx.cursor.sync(r.s);
  ctx.cursor.automationKey="track1.pan";
  r.s.addMapping(0,74,{0,kPan});
  screen->onEvent(ctx,ftxui::Event::F9);
  r.s.play();
  r.run(6400);
  REQUIRE(r.m->pushMidi({{0xb0,74,127}}));
  r.run(64);
  screen->tick(ctx);
  const auto& lanes=r.s.song().patterns.front().lanes;
  REQUIRE(lanes.size()==1);
  REQUIRE(lanes[0].points.size()==1);
  CHECK(lanes[0].points[0].row==1);
  CHECK(lanes[0].points[0].value==1);
}

TEST_CASE("studio bounce: impulses in a clip on an empty strip align in mix and stems") {
  StudioRig r;
  auto dir=r.s.paths().projectsDir.parent_path();
  auto file=dir/"input.wav";
  std::filesystem::create_directories(dir);
  wav::Audio source;
  source.samples.resize(1024);
  source.samples[256]=.25f;
  source.samples[257]=-.25f;
  REQUIRE(wav::write(file,source,r.error));
  auto next=r.s.song();
  next.patterns[0].rows=4;
  Clip clip{file.string(),2,1.5,1};
  clip.fadeIn=clip.fadeOut=0;
  next.patterns[0].clips.push_back(clip);
  REQUIRE(r.s.setSong(next,"add clip",r.error));
  BounceOptions b;
  b.tail=0; b.bits=32; b.output=dir/"out.wav"; b.stems=dir/"stems";
  auto out=bounce(*r.m,r.s,b);
  CHECK(out.frames==24000);
  CHECK(out.paths.size()==11);
  CHECK(out.warnings.empty());
  wav::Audio mix,stem;
  REQUIRE(wav::read(b.output,mix,r.error));
  REQUIRE(wav::read(b.stems/"track3.wav",stem,r.error));
  REQUIRE(mix.frames()==24000);
  REQUIRE(stem.frames()==mix.frames());
  CHECK(mix.samples[(9000+128)*2]==doctest::Approx(.25));
  CHECK(mix.samples[(9000+128)*2+1]==doctest::Approx(-.25));
  CHECK(stem.samples==mix.samples);
}

TEST_CASE("studio: stereo capture holds its phase through mismatched callbacks and repeated takes") {
  auto input = std::make_unique<InputQueue>();
  float left[kBlockSize], right[kBlockSize];
  for (uint32_t quantum : {128U, 96U, 512U, 64U}) {
    const auto id = input->prime(quantum);
    CHECK_FALSE(input->ready(id));
    REQUIRE(input->read(left, right) == 0);
    CHECK(input->delay() == 2 * quantum);
    uint32_t next = 1;
    uint32_t expected = 1;
    for (int block = 0; block < 4096; ++block) {
      // Swap which process runs first while crossing the ring wrap several times.
      if (block % 3 == 0) {
        float frames[2 * (3 * kBlockSize)];
        for (std::size_t f = 0; f < 3 * kBlockSize; ++f) {
          frames[2 * f] = static_cast<float>(next++);
          frames[2 * f + 1] = -frames[2 * f];
        }
        input->push(frames, 3 * kBlockSize);
      }
      const auto n = input->read(left, right);
      if (!input->ready(id)) {
        REQUIRE(n == 0);
        continue;
      }
      REQUIRE(n == kBlockSize);
      for (std::size_t f = 0; f < kBlockSize; ++f) {
        if (left[f] != static_cast<float>(expected++) || right[f] != -left[f])
          FAIL("input changed order or channel");
      }
    }
    CHECK(input->ready(id));
    CHECK(input->dropped() == 0);
  }
}

TEST_CASE("studio: capture queue rejects non-finite samples and reports overflow and starvation") {
  auto input = std::make_unique<InputQueue>();
  float left[kBlockSize], right[kBlockSize];
  float pair[] = {NAN, INFINITY, 1.f, -1.f};
  input->push(pair, 2);
  CHECK(input->read(left, right) == 2);
  CHECK(left[0] == 0);
  CHECK(right[0] == 0);
  CHECK(left[1] == 1);
  CHECK(right[1] == -1);
  CHECK(left[kBlockSize - 1] == 0);
  std::vector<float> burst(2 * 32768);
  input->push(burst.data(), 32768);
  CHECK(input->dropped() == 16384);
  CHECK(input->read(left, right) == kBlockSize);
}

TEST_CASE("studio: a stale audio readback cannot win over a newer user edit") {
  StudioRig r;
  r.run(128);
  const ParamRef pan{0, kPan};
  r.s.setParam(pan, -0.5f);
  float discard[128];
  r.m->process(discard, 64);
  REQUIRE(r.m->caughtUp());
  REQUIRE(r.m->params().get(pan) == -0.5f);
  r.s.setParam(pan, 0.25f);
  CHECK_FALSE(r.m->caughtUp());
  r.s.tick();
  CHECK(r.s.param(pan) == 0.25f);
  r.run(64);
  CHECK(r.s.param(pan) == 0.25f);
  CHECK(r.m->params().get(pan) == 0.25f);
}

TEST_CASE("studio: clock conversion preserves straight pulses across groove, meter and tempo changes") {
  Song song;
  song.swing = 0.42;
  song.beatsPerBar = 7;
  song.rowsPerBeat = 7;
  song.order = {{"01", "", 2, 0, 127.4}, {"01", "", 1, 0, 234.7}};
  song.patterns[0].rows = 19;
  auto t = compileTimeline(song);
  CHECK(t->ticks() == doctest::Approx(24. * 57 / 7));
  for (int i = 0; i <= t->count(); ++i) {
    const auto& row = t->rows[i];
    CHECK(t->frameAtTick(row.tick) == t->frameAt(i));
    CHECK(t->tickAt(row.frame) == doctest::Approx(row.tick));
  }
  for (int tick = 0; tick <= t->ticks(); ++tick)
    CHECK(t->tickAt(t->frameAtTick(tick)) == doctest::Approx(tick));
}

TEST_CASE("studio: F10 waits for external pulses, honors their timing, stops and follows position") {
  StudioRig r;
  auto* p = r.probe();
  Song song;
  song.patterns[0].notes.push_back({1, 0, 60, 64, 3});
  REQUIRE(r.s.setSong(song, "probe", r.error));
  r.s.followClock(true);
  auto send = [&](int at, uint8_t status, uint8_t data = 0) {
    REQUIRE(r.m->pushMidi({{status, data, 0}, MidiEvent::Timing::Frame, at}));
  };
  send(10, 0xFA);
  for (int i = 0; i < 6; ++i) send(75 + i * 800, 0xF8);
  send(5107, 0xF8); // late pulse must not be anticipated
  send(5500, 0xFC);
  r.run(5056);
  CHECK(r.m->transport().playing);
  CHECK(p->on == 0);
  r.run(256);
  CHECK(p->first == 5107);
  CHECK(p->on == 1);
  r.run(256);
  CHECK_FALSE(r.m->transport().playing);
  CHECK(p->off == 1);
  send(5700, 0xF2, 1);
  send(5710, 0xFB);
  send(5800, 0xF8);
  r.run(512);
  CHECK(p->on == 2);
  CHECK(r.m->transport().row == 1);
  CHECK(r.m->transport().external);
  r.run(25024);
  CHECK_FALSE(r.m->transport().playing);
  CHECK(r.m->transport().clockLost);
  CHECK(p->held == 0);
  r.s.play();
  r.run(64);
  CHECK_FALSE(r.m->transport().external);
  CHECK_FALSE(r.m->transport().clockLost);
  CHECK(r.m->transport().playing);
}

TEST_CASE("studio: MIDI clock wraps at fractional pulse boundaries without cumulative drift") {
  StudioRig r;
  auto* p = r.probe();
  Song song;
  song.rowsPerBeat = 7;
  song.patterns[0].rows = 1;
  song.patterns[0].notes.push_back({0, 0, 61, 32, 0.25});
  REQUIRE(r.s.setSong(song, "probe", r.error));
  r.s.followClock(true);
  REQUIRE(r.m->pushMidi({{0xFA, 0, 0}, MidiEvent::Timing::Frame, 16}));
  for (int i = 0; i <= 240; ++i)
    REQUIRE(r.m->pushMidi({{0xF8, 0, 0}, MidiEvent::Timing::Frame, 16 + 1200 * i}));
  r.run(288064);
  CHECK(p->first == 16);
  CHECK(p->on == 71);
  CHECK(p->off == 70);
  CHECK(r.m->transport().loops == 70);
  CHECK(r.m->transport().bpm == doctest::Approx(100.));
  r.s.stop();
  r.run(64);
  CHECK(p->held == 0);
}

TEST_CASE("studio: unarmed controller timing does not start or stop a local song") {
  StudioRig r;
  auto* p = r.probe();
  Song song;
  song.patterns[0].notes.push_back({0, 0, 59, 100, 8});
  REQUIRE(r.s.setSong(song, "probe", r.error));
  REQUIRE(r.m->pushMidi({{0xFA}}));
  REQUIRE(r.m->pushMidi({{0xF8}}));
  r.run(256);
  CHECK_FALSE(r.m->transport().playing);
  r.s.play();
  REQUIRE(r.m->pushMidi({{0xFC}}));
  r.run(256);
  CHECK(r.m->transport().playing);
  CHECK(p->on == 1);
}

TEST_CASE("studio: synced tracker take closes exactly on a tempo-mapped final downbeat") {
  StudioRig r;
  Song song;
  song.beatsPerBar = 3;
  song.rowsPerBeat = 5;
  song.swing = 0.55;
  song.patterns.front().rows = 15;
  song.order = {{"01", "", 1, 0, 128.1}, {"01", "", 1, 0, 201.3}};
  const auto t = compileTimeline(song);
  REQUIRE(r.s.setSong(song, "meter", r.error));
  r.s.recSetup().bars = 2;
  r.s.recSetup().dest = RecSetup::Dest::Clip;
  r.s.recSetup().clipPattern = "01";
  r.s.recSetup().clipRow = 1;
  REQUIRE(r.s.arm(r.error));
  r.s.play();
  r.run(256);
  REQUIRE(r.s.recState() == Session::RecState::Recording);
  CHECK(r.s.take()->trackerClock);
  CHECK(r.s.take()->beatsPerBar == 3);
  CHECK(r.s.take()->startFrame == 0);
  r.run(static_cast<int>(t->duration()) + 4000);
  CHECK(r.s.recState() == Session::RecState::Idle);
  REQUIRE(r.s.recordings().size() == 1);
  const auto path = r.s.recordings().front().path;
  auto sidecar = path;
  sidecar.replace_extension(".json");
  std::string doc;
  REQUIRE(readFile(sidecar, doc));
  const auto side = nlohmann::json::parse(doc);
  CHECK(side.at("frames") == t->duration());
  CHECK(side.at("clock") == "tracker");
  CHECK(side.at("beats_per_bar") == 3);
  CHECK(side.at("bars") == 2);
  REQUIRE(r.s.song().patterns[0].clips.size() == 1);
  CHECK(r.s.song().patterns[0].clips[0].row == 1);
  CHECK(r.s.song().patterns[0].clips[0].length == 14);
  REQUIRE(r.s.waitForSamples());
}

TEST_CASE("studio: a running tracker owns bar capture even if an idle external clock sends ticks") {
  StudioRig r;
  Song song;
  song.beatsPerBar = 2;
  song.rowsPerBeat = 4;
  song.bpm = 120;
  REQUIRE(r.s.setSong(song, "meter", r.error));
  r.s.play();
  r.run(512);
  r.s.recSetup().bars = 1;
  REQUIRE(r.s.arm(r.error));
  REQUIRE(r.m->pushMidi({{0xfa}, MidiEvent::Timing::Frame, 12000}));
  for (int i = 0; i < 84; ++i)
    REQUIRE(r.m->pushMidi({{0xf8}, MidiEvent::Timing::Frame, 12000 + 800 * i}));
  REQUIRE(r.m->pushMidi({{0xfc}, MidiEvent::Timing::Frame, 80000}));
  r.run(51200);
  REQUIRE(r.s.recState() == Session::RecState::Recording);
  CHECK(r.s.take()->trackerClock);
  CHECK(r.s.take()->startFrame == 48000);
  r.run(51200);
  CHECK(r.s.recState() == Session::RecState::Idle);
  REQUIRE(r.s.recordings().size() == 1);
  CHECK(r.s.recordings().front().seconds == doctest::Approx(1.0));
}

TEST_CASE("studio harmony: complex chord spelling, inversion and exact user voicing recognition") {
  Harmony h;
  Chord c;
  c.quality = "maj13#11";
  const auto root = voiceChord(h, c);
  CHECK(root.name == "Cmaj13♯11");
  const auto matches = identifyChord(root.pitches);
  REQUIRE_FALSE(matches.empty());
  CHECK(matches.front().quality == c.quality);
  c.inversion = 1;
  const auto inverted = voiceChord(h, c);
  CHECK(inverted.pitches.front() == 64);
  CHECK(inverted.pitches.back() == 81);
  CHECK(inverted.name == "Cmaj13♯11/E");
  CHECK(inverted.pitches.size() == 7);
  CHECK(voiceChord(h, captureChord(h, inverted.pitches)).pitches == inverted.pitches);
  h.key = 5;
  CHECK(scaleNote(h,4) == "B♭");
  h.key = 1;
  CHECK(scaleNote(h,1) == "D♭");
  CHECK(scaleNote(h,7) == "C");
  h.key = 7;
  CHECK(scaleNote(h,7) == "F♯");
  const auto scales = identifyScales(root.pitches);
  REQUIRE_FALSE(scales.empty());
  CHECK(scales.front().outside == 0);
  CHECK(scales.back().outside > 0);
  CHECK_THROWS(identifyScales({}));
  CHECK_THROWS(identifyChord(std::array{-1, 2}));
  CHECK_THROWS(captureChord(h, std::array{0, 37}));
}

TEST_CASE("studio harmony: capturing an arbitrary held group reproduces its register and spacing") {
  std::mt19937 rng(208);
  for (int i = 0; i < 1024; ++i) {
    Harmony h;
    h.key = static_cast<int>(rng() % 12);
    h.octave = static_cast<int>(rng() % 7);
    h.scale = scales()[rng() % scales().size()].id;
    h.smooth = i % 2 != 0;
    const int first = static_cast<int>(rng() % 128);
    std::vector<int> notes{first};
    for (int j = 0; j < i % 12; ++j)
      notes.push_back(std::min(127, first + static_cast<int>(rng() % 37)));
    const auto ch = captureChord(h, notes);
    h.draft.push_back(ch);
    REQUIRE_NOTHROW(validateHarmony(h));
    std::sort(notes.begin(), notes.end());
    notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
    REQUIRE(voiceChord(h, ch).pitches == notes);
  }
}

TEST_CASE("studio harmony: preview, split draft and transposed tracker write share exact pitches and timing") {
  Song song;
  auto& h = song.harmony;
  h.smooth = true;
  Chord shape;
  shape.quality = "maj13#11";
  shape.voicing = "wide";
  shape.bass = 10;
  shape.rows = 400;
  shape.strum = -0.6;
  h.draft.assign(3, shape);
  h.favorites.push_back(shape);
  song.order[0].bpm = 101;
  song.order[0].transpose = -3;
  const auto preview = previewDraft(song, 0, 2);
  CHECK(preview.patterns.size() == 3);
  CHECK(preview.bpm == 101);
  CHECK(preview.totalRows() == 1200);
  const auto one = previewDraft(song, 0, 2, &shape, 1);
  CHECK(one.patterns.front().notes == preview.patterns[1].notes);
  CHECK(insertDraft(song,0,2) == 3);
  REQUIRE_NOTHROW(normalizeSong(song));
  for (int i = 0; i < 3; ++i) {
    CHECK(song.patterns[i+1].notes == preview.patterns[i].notes);
    CHECK(song.order[i+1].bpm == 101);
    CHECK(song.order[i+1].transpose == 0);
  }
  CHECK(readSong(writeSong(song)) == song);
  h.draft.resize(1);
  writeDraft(song, 0, 2, 0, false, song.order[0].transpose);
  normalizeSong(song);
  for (std::size_t i = 0; i < song.patterns[0].notes.size(); ++i) {
    const auto& note = song.patterns[0].notes[i];
    CHECK(note.note + song.order[0].transpose == preview.patterns[0].notes[i].note);
    CHECK(note.delay == preview.patterns[0].notes[i].delay);
  }
}

TEST_CASE("studio harmony: quality browser, favorites and key matching are reversible") {
  StudioRig r;
  auto frame = [&](const std::vector<std::string>& keys) {
    return ui::snapshot(r.s, *r.m, ui::ScreenId::Chords, 84, 26, false, false, 0, keys);
  };
  auto view = frame({"f","Right","Right","Right","Right","Right","Right"});
  CHECK(view.find("EXPLORE") != std::string::npos);
  CHECK(view.find("Altered") != std::string::npos);
  frame({"f","Down","*","Return","Return"});
  auto& h = r.s.song().harmony;
  REQUIRE(h.favorites.size() == 1);
  REQUIRE(h.draft.size() == 1);
  CHECK(h.draft[0] == h.favorites[0]);
  CHECK(h.draft[0].quality == "seventh");
  const auto saved = h;
  frame({"P","Escape","K","Down","Escape"});
  CHECK(r.s.song().harmony == saved);
  CHECK(frame({"K"}).find("MATCH KEYS") != std::string::npos);
}

TEST_CASE("studio harmony: controller listen accepts only the selected channel and keeps actual octaves") {
  StudioRig r;
  auto screen = ui::makeChordsScreen();
  ui::Context ctx(r.s,*r.m,nullptr,nullptr);
  screen->tick(ctx);
  screen->onEvent(ctx,ftxui::Event::Character('g'));
  r.probe();
  const std::vector<int> pitches{44, 56, 63, 67, 70};
  REQUIRE(r.m->pushMidi({{0x91, 12, 9}}));
  for (int n : pitches) REQUIRE(r.m->pushMidi({{0x90, static_cast<uint8_t>(n), 77}}));
  for (int n : pitches) REQUIRE(r.m->pushMidi({{0x80, static_cast<uint8_t>(n), 0}}));
  r.run(128);
  screen->tick(ctx);
  screen->onEvent(ctx,ftxui::Event::Return);
  const auto& h = r.s.song().harmony;
  REQUIRE(h.draft.size() == 1);
  CHECK(voiceDraft(h).front().pitches == pitches);
  CHECK(h.draft.front().velocity == 77);
  screen->leave(ctx);
  r.run(128);
  CHECK_FALSE(screen->active());
}

TEST_CASE("studio project: reloading under the current name preserves the media root and identity") {
  StudioRig r;
  REQUIRE(r.s.save(r.error));
  const auto oldName = r.s.name();
  REQUIRE(r.s.load(r.s.name(), r.error));
  CHECK(r.s.name() == oldName);
  CHECK_FALSE(r.s.changedOnDisk());
  auto song = r.s.song();
  song.bpm = 104;
  REQUIRE(r.s.setSong(song, "change", r.error));
  r.s.autosaveIfNeeded();
  REQUIRE(r.s.recover(r.s.name(), r.error));
  CHECK(r.s.name() == oldName);
  CHECK(r.s.song().bpm == 104);
  CHECK(r.s.dirty());
  REQUIRE(r.s.save(r.error));
  CHECK_FALSE(r.s.changedOnDisk());
}

TEST_CASE("studio project: invalid synth and controller data never reset live work") {
  StudioRig r;
  r.s.setEngine(0, EngineType::Chip);
  Song song;
  song.bpm = 98;
  REQUIRE(r.s.setSong(song, "tempo", r.error));
  r.s.commitEdit();
  const auto generation = r.s.projectGeneration();
  const auto history = r.s.undoLabel();
  const auto original = nlohmann::json::parse(r.s.toJson());
  for (const auto& bad : {
      R"({"format":11,"tracks":[{"track":1,"channel":"oops"}]})",
      R"({"format":11,"tracks":[{"track":1,"engine":"missing"}]})",
      R"({"format":11,"tracks":[{"track":1},{"track":1}]})",
      R"({"format":11,"tracks":[{"track":1,"mod":{"routes":[{"route":-2147483648}]}}]})",
      R"({"format":11,"master":{"mixer":{"fader":400}}})",
      R"({"format":11,"cc":[{"cc":25,"lo":-1}]})",
      R"({"format":11,"rec":{"tap":false}})",
      R"({"format":11,"song":{},"song":{}})",
      R"({"format":4294967307})",
      R"({"format":10,"tracks":[{"track":1,"engine":"drum","drum":{"pads":[7]}}]})"}) {
    INFO(bad);
    REQUIRE_FALSE(r.s.fromJson(bad, r.error));
    REQUIRE_FALSE(r.error.empty());
    CHECK(r.s.projectGeneration() == generation);
    CHECK(r.s.undoLabel() == history);
    auto now = nlohmann::json::parse(r.s.toJson());
    now["saved_at"] = original["saved_at"];
    CHECK(now == original);
  }
}

TEST_CASE("studio project: collecting deduplicates shared pads and clips and fork keeps local assets") {
  StudioRig r;
  const auto source = r.s.paths().projectsDir.parent_path() / "shared.wav";
  const auto local = r.s.paths().projectDir(r.s.name()) / "media" / "silent.wav";
  std::filesystem::create_directories(local.parent_path());
  wav::Audio audio;
  audio.samples.resize(4096);
  REQUIRE(wav::write(source, audio, r.error));
  REQUIRE(wav::write(local, audio, r.error));
  r.s.setEngine(0, EngineType::Sampler);
  r.s.setPadSample(0, 0, source.string());
  Song song;
  song.patterns[0].clips.push_back({source.string()});
  song.patterns[0].clips.push_back({"media/silent.wav"});
  REQUIRE(r.s.setSong(song, "clips", r.error));
  REQUIRE(r.s.waitForSamples());
  REQUIRE(r.s.save(r.error));
  REQUIRE(r.s.saveAs("copy", r.error));
  CHECK(std::filesystem::exists(r.s.paths().projectDir("copy")/"media"/"silent.wav"));
  CHECK(r.s.collectSamples(r.error) == 2);
  CHECK(r.s.track(0).pads[0].sample == "samples/shared.wav");
  CHECK(r.s.song().patterns[0].clips[0].file == "samples/shared.wav");
  CHECK(r.s.song().patterns[0].clips[1].file == "samples/silent.wav");
  REQUIRE(r.s.save(r.error));
  std::filesystem::rename(source, source.string()+".moved");
  REQUIRE(r.s.load("copy", r.error));
  REQUIRE(r.s.waitForSamples());
  CHECK(r.s.padStatus(0,0) == Session::PadStatus::Ready);
  CHECK(r.s.clipSample("samples/shared.wav") != nullptr);
  CHECK(r.s.clipSample("samples/silent.wav") != nullptr);
}

TEST_CASE("studio exchange: reviewing two editors merges independent cells and controls in one reversible step") {
  StudioRig r;
  auto seed = r.s.song();
  seed.lanes.push_back({"track1.fader",{{0,-9,Shape::Hold},{4,-8,Shape::Hold}}});
  REQUIRE(r.s.setSong(seed,"seed",r.error));
  REQUIRE(r.s.save(r.error));
  auto peerModule = std::make_unique<Module>();
  Session peer(*peerModule,r.s.paths(),r.cfg);
  REQUIRE(peer.load(r.s.name(),r.error));
  auto mine = seed;
  mine.patterns[0].notes.push_back({9,1,-1});
  mine.names[0] = "Keys";
  mine.lanes[0].points[0].value = -10;
  r.s.setParam({0,kFader},-7);
  REQUIRE(r.s.setSong(mine,"my edit",r.error));
  r.s.commitEdit();
  const auto label = r.s.undoLabel();
  auto theirs = seed;
  theirs.bpm = 101;
  theirs.patterns[0].notes.push_back({9,2,-1});
  theirs.names[7] = "Recorder";
  theirs.lanes[0].points[1].value = -5;
  peer.setParam({0,kPan},0.25f);
  peer.recSetup().bars = 8;
  REQUIRE(peer.setSong(theirs,"remote",r.error));
  REQUIRE(peer.save(r.error));
  auto view = r.s.reviewExternal();
  INFO(view.error);
  INFO(view.conflicts);
  REQUIRE(view.ready());
  CHECK(view.merging);
  CHECK(view.changes.size() >= 5);
  CHECK(r.s.song() == mine);
  REQUIRE(r.s.acceptExternal(view,r.error));
  CHECK(r.s.undoLabel() == "merge external changes");
  CHECK(r.s.dirty());
  CHECK_FALSE(r.s.changedOnDisk());
  CHECK(r.s.revision() == peer.revision());
  auto merged = r.s.song();
  CHECK(merged.names[0] == "Keys");
  CHECK(merged.names[7] == "Recorder");
  CHECK(merged.patterns[0].notes.size() == 2);
  CHECK(merged.lanes[0].points[0].value == -10);
  CHECK(merged.lanes[0].points[1].value == -5);
  CHECK(r.s.recSetup().bars == 8);
  CHECK(r.s.param({0,kFader}) == -7);
  CHECK(r.s.param({0,kPan}) == 0.25f);
  CHECK(r.s.undo() == "merge external changes");
  CHECK(r.s.song() == mine);
  CHECK(r.s.recSetup().bars == 4);
  CHECK(r.s.undoLabel() == label);
  CHECK(r.s.redo() == "merge external changes");
  CHECK(r.s.song() == merged);
  REQUIRE(r.s.save(r.error));
  REQUIRE(peer.load(peer.name(),r.error));
  CHECK(peer.song() == merged);
}

TEST_CASE("studio exchange: the same cell, overlapping order edits and broken references block acceptance") {
  StudioRig r;
  REQUIRE(r.s.save(r.error));
  auto peerModule = std::make_unique<Module>();
  Session peer(*peerModule,r.s.paths(),r.cfg);
  REQUIRE(peer.load(r.s.name(),r.error));
  auto mine = r.s.song(), theirs = mine;
  SUBCASE("cell") {
    mine.patterns[0].notes.push_back({7,0,60,70});
    theirs.patterns[0].notes.push_back({7,0,60,90});
  }
  SUBCASE("order") {
    mine.order.front().repeat = 2;
    theirs.order.front().label = "New section";
  }
  SUBCASE("extent") {
    mine.patterns[0].notes.push_back({9,0,-1});
    theirs.patterns[0].rows = 8;
  }
  SUBCASE("tempo") {
    mine.bpm = 100;
    theirs.bpm = 80;
  }
  REQUIRE(r.s.setSong(mine,"local",r.error));
  REQUIRE(peer.setSong(theirs,"remote",r.error));
  REQUIRE(peer.save(r.error));
  auto view = r.s.reviewExternal();
  CHECK_FALSE(view.ready());
  CHECK((!view.error.empty() || !view.conflicts.empty()));
  CHECK_FALSE(r.s.acceptExternal(view,r.error));
  CHECK(r.s.song() == mine);
  CHECK(r.s.changedOnDisk());
  CHECK_FALSE(r.s.save(r.error));
  REQUIRE(peer.load(peer.name(),r.error));
  CHECK(peer.song() == theirs);
}

TEST_CASE("studio exchange: review is invalidated if either editor makes more changes") {
  StudioRig r;
  REQUIRE(r.s.save(r.error));
  auto peerModule = std::make_unique<Module>();
  Session peer(*peerModule,r.s.paths(),r.cfg);
  REQUIRE(peer.load(r.s.name(),r.error));
  peer.setParam({0,kFader},-2);
  REQUIRE(peer.save(r.error));
  auto view = r.s.reviewExternal();
  REQUIRE(view.ready());
  CHECK_FALSE(view.merging);
  SUBCASE("local") {
    r.s.setParam({2,kFader},-4);
    CHECK_FALSE(r.s.acceptExternal(view,r.error));
    CHECK(r.s.param({2,kFader}) == -4);
  }
  SUBCASE("remote") {
    peer.setParam({0,kFader},-3);
    REQUIRE(peer.save(r.error));
    CHECK_FALSE(r.s.acceptExternal(view,r.error));
    CHECK(r.s.changedOnDisk());
  }
  SUBCASE("clean") {
    REQUIRE(r.s.acceptExternal(view,r.error));
    CHECK_FALSE(r.s.dirty());
    CHECK_FALSE(r.s.changedOnDisk());
    CHECK(r.s.param({0,kFader}) == -2);
    CHECK(r.s.undo() == "reload external changes");
    CHECK(r.s.dirty());
    CHECK(r.s.param({0,kFader}) != -2);
    CHECK(r.s.redo() == "reload external changes");
    CHECK(r.s.param({0,kFader}) == -2);
  }
}

TEST_CASE("studio project: recorder setup is saved and reversible, punch position is transient") {
  StudioRig r;
  r.s.recSetup().clipRow = 17;
  r.s.commitEdit();
  CHECK_FALSE(r.s.dirty());
  CHECK_FALSE(r.s.canUndo());
  r.s.recSetup().bars = 2;
  r.s.commitEdit();
  CHECK(r.s.dirty());
  REQUIRE(r.s.canUndo());
  r.s.undo();
  CHECK(r.s.recSetup().bars == 4);
  r.s.redo();
  CHECK(r.s.recSetup().bars == 2);
}

TEST_CASE("studio controller: held notes release across chord-pad arming and channel changes") {
  StudioRig r;
  auto* p=r.probe();
  auto send=[&](MidiMessage msg){ REQUIRE(r.m->pushMidi({msg}));r.run(128); };
  send({0x90,60,64});
  CHECK(p->held==1);
  r.s.captureInput(true,0);
  send({0x80,60,0});
  CHECK(p->held==0);
  send({0x90,60,64});
  CHECK(p->held==0);
  r.s.captureInput(false);
  r.s.trackMidi(0,{0x90,60,64});
  send({0x90,60,0});
  CHECK(p->held==1);
  r.s.trackMidi(0,{0x80,60,0});
  r.run(128);
  CHECK(p->held==0);
  send({0x90,60,64});
  r.s.setChannel(0,4);
  r.run(128);
  CHECK(p->held==0);
  send({0x94,60,64});
  CHECK(p->held==1);
  send({0x84,60,0});
  CHECK(p->held==0);
}

TEST_CASE("studio controller: live, tracker and cursor auditions share a gate until every source releases") {
  StudioRig r;
  auto* p=r.probe();
  auto song=r.s.song();
  song.patterns[0].notes.push_back({0,0,60,77,1});
  REQUIRE(r.s.setSong(song,"test",r.error));
  r.s.play();
  r.run(128);
  CHECK(p->held==1);
  REQUIRE(r.m->pushMidi({{0x90,60,90}}));
  r.run(128);
  CHECK(p->held==1);
  r.s.trackMidi(0,{0x90,60,66});
  r.run(128);
  CHECK(p->held==1);
  r.s.trackMidi(0,{0x80,60,0});
  r.run(6400);
  CHECK(p->held==1);
  REQUIRE(r.m->pushMidi({{0x90,60,0}}));
  r.run(128);
  CHECK(p->held==0);
  CHECK(p->on==p->off);
}

TEST_CASE("studio pads: held gestures, pedal and overlapping keys do not depend on the UI tick") {
  StudioRig r;
  auto* p = r.probe();
  Harmony h;
  Chord ch;
  ch.quality = "maj9#11";
  ch.bass = 8;
  auto pads = makeChordPads(h, ch);
  const int size = pads.keys[0].count;
  const auto token = r.s.captureInput(true, 0);
  r.s.setChordPads(token, 0, pads);
  r.s.play({0, LoopMode::Song});
  auto send = [&](MidiMessage m) {
    REQUIRE(r.m->pushMidi({m}));
    float silent[256];
    r.m->process(silent, 128);
  };
  send({0x90, 61, 80});  // a black key
  CHECK(p->held == 0);
  send({0x90, 60, 80});
  REQUIRE(p->held == size);
  CHECK(p->first == 128);
  send({0x90, 72, 55});  // another physical key, same chord
  CHECK(p->held == size);
  CHECK(p->on == size);
  send({0x80, 60, 0});
  CHECK(p->held == size);
  h.key = 1;
  r.s.setChordPads(token, 0, makeChordPads(h, ch));
  send({0x90, 72, 0});
  CHECK(p->held == 0);
  send({0x90, 60, 91});
  send({0xb0, 64, 127});
  send({0x80, 60, 0});
  CHECK(p->held > 0);
  send({0xb0, 64, 0});
  CHECK(p->held == 0);
  send({0x90, 60, 73});
  send({0xb0, 64, 127});
  send({0x80, 60, 0});
  r.s.captureInput(false);
  r.run(128);
  CHECK(p->held == 0);
  CHECK(p->on == p->off);
  CHECK(r.m->transport().playing.load());
  CHECK_FALSE(r.m->transport().preview.load());
  CHECK(r.m->transport().frame.load() > 1000);
}

TEST_CASE("studio pads: capture changes release voices and normal controller gates survive") {
  StudioRig r;
  auto* p = r.probe();
  auto send = [&](MidiMessage m) {
    REQUIRE(r.m->pushMidi({m}));
    r.run(128);
  };
  send({0x90, 60, 80});
  const auto bank = makeChordPads(Harmony{}, Chord{});
  const auto first = r.s.captureInput(true, 0);
  r.s.setChordPads(first, 0, bank);
  send({0x90, 72, 66});
  CHECK(p->held == 3);
  send({0x80, 72, 0});
  CHECK(p->held == 1);
  send({0x80, 60, 0});
  CHECK(p->held == 0);
  send({0x90, 72, 66});
  r.s.panic();
  r.run(128);
  CHECK(p->held == 0);
  send({0x90, 72, 66});
  CHECK(p->held == 3);
  send({0xb0, 123, 0});
  CHECK(p->held == 0);
  send({0x90, 72, 66});
  CHECK(p->held == 3);
  r.s.setChannel(0, 2);
  r.run(128);
  CHECK(p->held == 0);
  auto token = r.s.captureInput(true, 2);
  r.s.setChordPads(first, 0, bank);
  send({0x92, 60, 98});
  CHECK(p->held == 0);
  r.s.setChordPads(token, 0, bank);
  send({0x92, 60, 98});
  CHECK(p->held == 3);
  r.s.captureInput(false);
  r.run(128);
  CHECK(p->held == 0);
}

TEST_CASE("studio pads: a controller can hold a chord longer than its programmed gate while following clock") {
  StudioRig r;
  auto screen = ui::makeChordsScreen();
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  c.cursor.sync(r.s);
  screen->tick(c);
  r.s.followClock(true);
  screen->onEvent(c, ftxui::Event::F9);
  auto* p = r.probe();
  REQUIRE(r.m->pushMidi({{0x90, 60, 76}}));
  r.run(26000);
  CHECK(p->held == 3);
  screen->tick(c);
  screen->onEvent(c, ftxui::Event::Character('t'));
  r.run(128);
  CHECK(r.s.followsClock());
  CHECK_FALSE(r.m->transport().preview.load());
  CHECK(p->held == 3);
  REQUIRE(r.m->pushMidi({{0x80, 60, 0}}));
  r.run(128);
  CHECK(p->held == 0);
  REQUIRE(r.m->pushMidi({{0x90, 60, 77}}));
  r.run(128);
  CHECK(p->held == 4);
  screen->leave(c);
  r.run(128);
  CHECK(p->held == 0);
  CHECK(r.s.followsClock());
}

TEST_CASE("studio timeline: adding a cut behind the playhead releases the held key on publication") {
  StudioRig r;
  auto* count = r.probe();
  auto song = r.s.song();
  song.patterns.front().notes = {{0, 0, 60, 48, 12}};
  REQUIRE(r.s.setSong(song, "Probe", r.error));
  r.s.play();
  r.run(12544);
  REQUIRE(count->held == 1);
  song.patterns.front().notes.push_back({1, 0, -1});
  REQUIRE(r.s.setSong(song, "Earlier cut", r.error));
  r.s.tick();
  r.run(256);
  CHECK(count->held == 0);
  CHECK(count->off == 1);
  CHECK(r.m->transport().playing.load());
  r.run(61056);
  CHECK(count->off == 1);
}

TEST_CASE("studio timeline: sub-sample ratchets stay in the source cell even at the last row") {
  Song song;
  song.bpm = 400;
  song.rowsPerBeat = 24;
  song.swing = .75;
  auto& p = song.patterns.front();
  p.rows = 2;
  p.notes = {{1, 0, 60, 88, .1, .999999999, 100, 16}};
  song.order[0].repeat = 2;
  normalizeSong(song);
  auto time = compileTimeline(song);
  REQUIRE(time->events.size() == 4);
  for (const auto& e : time->events) {
    if (!e.velocity) continue;
    CHECK(e.source == 0);
    CHECK(e.frame == e.until - 1);
    CHECK(time->rows[time->rowIndex(e.frame)].row == 1);
    CHECK(e.frame < time->duration());
  }
}

TEST_CASE("studio pads: custom triggers, melody through, sustained collisions and hot reassignments release exactly once") {
  StudioRig r;
  auto* probe = r.probe();
  Harmony h;
  auto map = padPage(h);
  const auto token = r.s.captureInput(true, 0);
  auto send = [&](MidiMessage m) {
    REQUIRE(r.m->pushMidi({m}));
    r.run(64);
  };
  // A single complex chord on two different black keys.
  map[0].chord = map[8].chord = chordFromSymbol(h, "Dbmaj9(#11)/Ab");
  assignTrigger(map, 1, 25);
  assignTrigger(map, 9, 37);
  auto bank = mappedPads(h, map);
  const int n = bank.keys[0].count;
  REQUIRE(n >= 5);
  r.s.setChordPads(token, 0, bank);
  send({0x90, 60, 100});
  CHECK(probe->held == 0);
  send({0x90, 25, 100});
  CHECK(probe->held == n);
  h.padThru = true;
  r.s.setChordPads(token, 0, mappedPads(h, map));
  send({0x90, 37, 80});
  send({0x90, 110, 73});
  auto shared = bank.keys[0].pitches[n - 1];
  send({0x90, shared, 66});
  CHECK(probe->held == n + 1);
  send({0xb0, 64, 127});
  send({0x80, 25, 0});
  send({0x80, 37, 0});
  CHECK(probe->held == n + 1);
  h.padThru = false;
  assignTrigger(map, 1, 110);
  assignTrigger(map, 9, 0);
  r.s.setChordPads(token, 0, mappedPads(h, map));
  send({0xb0, 64, 0});
  CHECK(probe->held == 2);
  send({0x90, 110, 0});
  send({0x80, shared, 0});
  CHECK(probe->held == 0);
  send({0x90, 0, 100});
  CHECK(probe->held == n);
  map[8].chord.reset();
  r.s.setChordPads(token, 0, mappedPads(h, map));
  send({0x80, 0, 0});
  CHECK(probe->held == 0);
  CHECK(probe->on == probe->off);
  CHECK(probe->on == 2 * n + 1);
}

TEST_CASE("studio next: controller auditions the seven choices, held keys survive page changes and keep picks the heard chord") {
  using ftxui::Event;
  StudioRig r;
  auto screen = ui::makeChordsScreen();
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  c.cursor.sync(r.s);
  screen->tick(c);
  r.s.followClock(true);
  auto send = [&](const Event& e) {
    REQUIRE(screen->beforeGlobal(c, e));
    r.s.commitEdit();
    r.run(128);
  };
  send(Event::Character('w'));
  send(Event::F9);
  CHECK(screen->active());
  auto* p = r.probe();
  auto list = nextChords(r.s.song().harmony, {}, r.s.song().rowsPerBeat);
  REQUIRE(list.choices.size() >= 14);
  REQUIRE(r.m->pushMidi({{0x90, 64, 77}}));
  r.run(512);
  screen->tick(c);
  const int first = static_cast<int>(list.choices[2].result.voice.pitches.size());
  CHECK(p->held == first);
  send(Event::Character(']'));
  CHECK(p->held == first);
  REQUIRE(r.m->pushMidi({{0x80, 64, 0}}));
  r.run(128);
  CHECK(p->held == 0);
  REQUIRE(r.m->pushMidi({{0x90, 71, 96}}));
  r.run(128);
  screen->tick(c);
  int count = static_cast<int>(list.choices[13].result.voice.pitches.size());
  CHECK(p->held == count);
  send(Event::Return);
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(r.s.song().harmony.draft.front() == list.choices[13].result.chord);
  send(Event::Escape);
  CHECK_FALSE(screen->active());
  CHECK(p->held == 0);
  CHECK(r.s.followsClock());
  CHECK_FALSE(r.m->transport().preview.load());
}
