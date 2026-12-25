#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/midi_file.h"
#include "studio/timeline.h"
#include "ui/app.h"

using namespace ion;
namespace {
struct GateProbe : Engine {
  int64_t frame = 0;
  std::vector<int64_t> ons, offs;
  int lastVelocity = 0;
  EngineType type() const override { return EngineType::Chip; }
  void noteOn(uint8_t, uint8_t velocity) override {
    ons.push_back(frame);
    lastVelocity = velocity;
  }
  void noteOff(uint8_t) override { offs.push_back(frame); }
  void controlChange(uint8_t, uint8_t) override {}
  void pitchBend(int) override {}
  void allNotesOff() override {}
  void setParam(int, float) override {}
  void render(float*, float*, std::size_t n) override { frame += static_cast<int64_t>(n); }
  int voiceCount() const override { return 0; }
};
struct SeekRig {
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("ion-seek-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Config cfg;
  Session s{*m, Paths::under(path), cfg};
  SeekRig() { s.newProject("seek"); }
  ~SeekRig() { std::filesystem::remove_all(path); }
  GateProbe* probe(int track = 0) {
    auto* p = new GateProbe;
    Command c;
    c.type = Command::Type::SetEngine;
    c.track = static_cast<uint8_t>(track);
    c.engine = p;
    REQUIRE(m->pushCommand(c));
    return p;
  }
  void set(Song song) {
    std::string error;
    REQUIRE(s.setSong(song, "seek fixture", error));
    s.commitEdit();
    s.tick();  // Publish hot edits before the next audio block.
  }
  void run(int frames) {
    float out[2 * kBlockSize];
    while (frames > 0) {
      int n = std::min(frames, static_cast<int>(kBlockSize));
      m->process(out, n);
      frames -= n;
    }
    s.tick();
  }
};
}  // namespace

TEST_CASE("studio chase: per-key index finds just the attacks spanning any seek point") {
  std::mt19937 rng(53);
  Song s;
  auto& p = s.patterns.front();
  p.rows = kMaxRows;
  s.order[0].repeat = 2;
  s.swing = .31;
  for (int i = 0; i < p.rows; ++i) {
    for (int tr = 0; tr < kTrackCount; ++tr) {
      if (rng() % 4) continue;
      const int note = rng() % 12 ? 60 : -1;
      p.notes.push_back(
          {i, tr, note, 83, int(1 + rng() % 5000) / 100., int(rng() % 100) / 100., 70, int(1 + rng() % 4)});
    }
  }
  normalizeSong(s);
  auto t = compileTimeline(s);
  REQUIRE(t->gateRuns.size() == kTrackCount);
  Timeline::HeldAttacks found;
  auto compare = [&](int64_t f) {
    std::vector<uint32_t> oracle;
    for (uint32_t i = 0; i < t->events.size(); ++i) {
      const auto& e = t->events[i];
      if (e.velocity && e.frame < f && e.until > f) oracle.push_back(i);
    }
    auto n = t->heldBefore(f, found);
    REQUIRE(n == oracle.size());
    CHECK(std::equal(oracle.begin(), oracle.end(), found.begin()));
  };
  for (int i = 0; i <= t->count(); ++i) compare(t->frameAt(i));
  for (int trial = 0; trial < 240; ++trial) {
    auto f = t->events[rng() % t->events.size()].frame;
    compare(f - 1);
    compare(f);
    compare(f + 1);
  }
}

TEST_CASE("studio chase: seeking through a strummed extended chord preserves attack order and draft strip ownership") {
  Song s, draft;
  s.patterns[0].rows = 4;
  draft.patterns[0].rows = 2;
  s.patterns[0].notes = {{0, 0, 67, 75, 3, .03}, {0, 0, 60, 71, 3, .16}, {0, 0, 71, 68, 2, .2}, {0, 0, 74, 78, 2, .25},
                         {0, 0, 64, 71, 2, .27}, {0, 0, 78, 65, 2, .32}, {0, 1, 60, 71, 3, .06}};
  normalizeSong(s);
  auto t = compileTimeline(s);
  Timeline::HeldAttacks found;
  const auto at = t->frameAt(1);
  REQUIRE(t->heldBefore(at, found) == 7);
  CHECK(t->events[found[0]].note == 67);
  CHECK(t->events[found[1]].track == 1);
  CHECK(t->events[found[6]].note == 78);
  t->overlayDraft(draft, 1, 0);
  REQUIRE(t->heldBefore(at, found) == 1);
  CHECK(t->events[found[0]].track == 1);
}

TEST_CASE("studio chase: range loops restart a held key with the original velocity and remaining duration") {
  SeekRig r;
  auto* p = r.probe();
  Song s;
  s.patterns[0].notes = {{0, 0, 60, 73, 1.5}};
  r.set(s);
  r.s.play({1, LoopMode::Range, 1, 2});
  r.run(10000);
  CHECK(p->ons == std::vector<int64_t>{0, 6000});
  CHECK(p->lastVelocity == 73);
  CHECK(p->offs == std::vector<int64_t>{3000, 9000});
}

TEST_CASE("studio chase: cuts and retriggers on the start row suppress previous gates, hot edits do not retrigger") {
  SeekRig r;
  auto* cut = r.probe();
  auto* retrig = r.probe(1);
  auto* sustained = r.probe(2);
  Song s;
  s.patterns[0].notes = {{0, 0, 60, 73, 2}, {1, 0, -1}, {0, 1, 60, 74, 2}, {1, 1, 60, 95, 2}, {0, 2, 60, 76, 3}};
  r.set(s);
  r.s.play({1});
  r.run(512);
  CHECK(cut->ons.empty());
  CHECK(retrig->ons.size() == 1);
  CHECK(retrig->lastVelocity == 95);
  CHECK(sustained->ons.size() == 1);
  s.names[0] = "Renamed";
  r.set(s);
  r.run(512);
  CHECK(sustained->ons.size() == 1);
  CHECK(sustained->offs.empty());
  s.patterns[0].notes.pop_back();
  r.set(s);
  r.run(512);
  CHECK(sustained->offs == std::vector<int64_t>{1024});
  r.run(11000);
  CHECK(retrig->offs == std::vector<int64_t>{12000});
}

TEST_CASE("studio chase: MIDI Song Position and Continue wait for a real pulse") {
  SeekRig r;
  auto* p = r.probe();
  Song s;
  s.patterns[0].notes = {{0, 0, 60, 63, 1.5}};
  r.set(s);
  r.s.followClock(true);
  auto send = [&](int at, uint8_t status, uint8_t data = 0) {
    REQUIRE(r.m->pushMidi({{status, data, 0}, MidiEvent::Timing::Frame, at}));
  };
  send(11, 0xF2, 1);
  send(19, 0xFB);
  for (int i = 0; i < 4; ++i) send(130 + i * 900, 0xF8);
  r.run(128);  // Exactly two internal blocks.
  CHECK(p->ons.empty());
  r.run(2900);
  CHECK(p->ons == std::vector<int64_t>{130});
  CHECK(p->offs == std::vector<int64_t>{2830});
}

TEST_CASE("studio chase: ranged MIDI files and playback share drum and off policies") {
  for (auto mode : {ChaseMode::Pitched, ChaseMode::Off, ChaseMode::All}) {
    CAPTURE(chaseName(mode));
    SeekRig r;
    r.s.setEngine(1, EngineType::Drum);
    auto* pitch = r.probe();
    Song s;
    s.chase = mode;
    s.patterns[0].notes = {{0, 0, 60, 73, 1.5}, {0, 1, 60, 87, 1.5}};
    r.set(s);
    MidiReport report;
    auto midi = exportMidi(r.s, {-1, 1, 2}, report);
    int expected = mode == ChaseMode::Pitched ? 1 : mode == ChaseMode::All ? 2 : 0;
    CHECK(report.notes == expected);
    REQUIRE(midi.events.size() == 2 * expected);
    for (auto& e : midi.events) {
      CHECK(e.tick == (e.msg.type() == 0x90 ? 0 : 120));
      if (e.msg.type() == 0x90) CHECK(e.msg.data2 == (e.track == 1 ? 73 : 87));
    }
    r.s.play({1});
    r.run(3500);
    CHECK(pitch->ons.size() == (mode != ChaseMode::Off));
    CHECK(r.m->status().trackNotes[1].load() == (mode == ChaseMode::All));
  }
}

TEST_CASE("studio chase: arrange setting is undoable, optional on disk and strictly validated") {
  SeekRig r;
  CHECK(r.s.song().chase == ChaseMode::Pitched);
  ui::snapshot(r.s, *r.m, ui::ScreenId::Arrange, 120, 32, false, false, 0, {"j"});
  CHECK(r.s.song().chase == ChaseMode::All);
  auto data = writeSong(r.s.song());
  CHECK(data.at("note_chase") == "all");
  CHECK(readSong(data).chase == ChaseMode::All);
  r.s.undo();
  CHECK(r.s.song().chase == ChaseMode::Pitched);
  data.erase("note_chase");
  CHECK(readSong(data).chase == ChaseMode::Pitched);
  data["note_chase"] = "unknown";
  CHECK_THROWS_AS(readSong(data), std::invalid_argument);
}
