#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>

#include "midi/smf.h"

using namespace ion;

TEST_CASE("studio SMF: type 1 preserves clock, ordered track events, markers and end silence") {
  smf::Sequence source;
  source.tracks = {"Clock", "Keys", "Control"};
  source.tempos = {{0, 600000}, {960, 400000}, {1920, 800000}};
  source.meters = {{0, 3, 4}, {2880, 6, 8}};
  source.markers = {{0, "Start"}, {2880, "Section 2"}};
  source.events = {{480, 1, {0x92, 72, 84}},
                   {1920, 1, {0x82, 72, 0}},
                   {960, 2, {0xb0, 7, 0}},
                   {960, 2, {0xb0, 7, 64}},
                   {2880, 2, {0xc0, 5, 0}}};
  source.length = 3840;
  const auto bytes = smf::writeSequence(source);
  const auto s = smf::readSequence(bytes);
  CHECK(s.tracks == source.tracks);
  CHECK(s.ppq == 960);
  CHECK(s.length == source.length);
  REQUIRE(s.events.size() == 5);
  CHECK(s.events[1].track == 2);
  CHECK(s.events[1].msg.data2 == 0);
  CHECK(s.events[2].msg.data2 == 64);
  CHECK(s.events.back().msg.status == 0xc0);
  REQUIRE(s.tempos.size() == 3);
  CHECK(s.tempos.back().micros == 800000);
  REQUIRE(s.meters.size() == 2);
  CHECK(s.meters.back().denominator == 8);
  REQUIRE(s.markers.size() == 2);
  CHECK(s.markers.back().label == "Section 2");
  smf::File seconds;
  std::string error;
  REQUIRE(smf::parse(bytes, seconds, error));
  CHECK(seconds.events.front().seconds == doctest::Approx(0.3));
  CHECK(seconds.events[3].seconds == doctest::Approx(1.0));
  CHECK(seconds.lengthSeconds == doctest::Approx(2.6));
}

TEST_CASE("studio SMF: running status, sysex boundaries and malformed chunks") {
  std::vector<uint8_t> good = {'M', 'T',  'h', 'd', 0,    0, 0,  6, 0,  0,    0,    1, 0,
                               96,  'M',  'T', 'r', 'k',  0, 0,  0, 16, 0,    0xf0, 1, 0xf7,
                               0,   0x90, 60,  80,  0x81, 0, 60, 0, 0,  0xff, 0x2f, 0};
  const auto s = smf::readSequence(good);
  REQUIRE(s.events.size() == 2);
  CHECK(s.events[1].tick == 128);
  CHECK(s.events[1].msg.status == 0x90);
  CHECK(s.events[1].msg.data2 == 0);
  smf::File result;
  std::string error;
  for (auto i : {7, 13, 21, 24, 27, 28, 29}) {
    auto invalid = good;
    invalid[i] = i == 13 ? 0 : 0xff;
    CHECK_FALSE(smf::parse(invalid, result, error));
  }
  for (std::size_t n = 0; n < good.size(); ++n) CHECK_FALSE(smf::parse(std::span(good.data(), n), result, error));
  smf::Sequence invalid;
  invalid.tracks = {"empty"};
  invalid.length = 0x10000000;
  CHECK_THROWS_AS(smf::writeSequence(invalid), std::invalid_argument);
}

TEST_CASE("studio SMF: many tempo points and high resolution round-trip") {
  std::mt19937 rng(0x990);
  smf::Sequence seq;
  seq.tracks = {"Clock", "Controls"};
  seq.ppq = 15360;
  const int n = 12000;
  double elapsed = 0;
  for (int i = 0; i < n; ++i) {
    const uint32_t micros = 250000u + static_cast<uint32_t>(rng() % 1000000);
    const auto at = static_cast<uint64_t>(i) * 37;
    seq.tempos.push_back({at, micros});
    seq.events.push_back({at, 1, {0xb0, 42, static_cast<uint8_t>(i % 128)}});
    elapsed += 37. * micros / seq.ppq / 1e6;
  }
  seq.length = n * 37;
  smf::File result;
  std::string error;
  REQUIRE(smf::parse(smf::writeSequence(seq), result, error));
  REQUIRE(result.events.size() == n);
  CHECK(result.lengthSeconds == doctest::Approx(elapsed).epsilon(1e-10));
}

#include "project/session.h"
#include "studio/midi_file.h"

namespace {
struct MidiRig {
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{
      *module,
      Paths::under(std::filesystem::temp_directory_path() / ("studio-smf-" + std::to_string(std::random_device{}()))),
      config};
  MidiRig() { s.newProject("Session"); }
  ~MidiRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  void set(const Song& song) {
    std::string error;
    REQUIRE(s.setSong(song, "test", error));
    s.commitEdit();
  }
};
}  // namespace

TEST_CASE("studio MIDI: a sustained note crosses a tempo boundary and keeps its exact onset and release") {
  MidiRig rig;
  smf::Sequence seq;
  seq.tracks = {"Time", "Mélodie"};
  seq.events = {{240, 1, {0x9a, 43, 75}}, {950, 1, {0xba, 64, 127}}, {960, 1, {0x9a, 43, 0}}, {1680, 1, {0xba, 64, 0}}};
  seq.tempos = {{0, 600000}, {960, 400000}};
  seq.meters = {{0, 3, 4}};
  seq.markers = {{0, "One"}, {960, "Two"}};
  seq.length = 2880;
  auto report = importMidi(rig.s, seq);
  rig.s.commitEdit();
  REQUIRE(report.routes.size() == 1);
  CHECK(report.routes[0].channel == 10);
  CHECK(report.routes[0].installed);
  CHECK(report.notes == 1);
  const auto& song = rig.s.song();
  CHECK(song.names[0] == "Mélodie");
  CHECK(song.bpm == 100);
  CHECK(song.beatsPerBar == 3);
  CHECK(song.totalRows() == 12);
  REQUIRE(song.patterns.size() == 2);
  CHECK(song.order[1].bpm == 150);
  CHECK(song.order[1].label == "Two");
  REQUIRE(song.patterns.front().notes.size() == 1);
  const auto& note = song.patterns.front().notes.front();
  CHECK(note.row == 1);
  CHECK(note.velocity == 75);
  CHECK(note.gate == 6);
  auto exported = exportMidi(rig.s, {}, report);
  auto parsed = smf::readSequence(smf::writeSequence(exported));
  CHECK(parsed.length == seq.length);
  REQUIRE(parsed.tempos.size() == 2);
  CHECK(parsed.tempos[1].micros == 400000);
  REQUIRE(parsed.events.size() == 2);
  CHECK(parsed.events[0].tick == 240);
  CHECK(parsed.events[0].msg.status == 0x9a);
  CHECK(parsed.events[1].tick == 1680);
  CHECK(parsed.events[1].msg.status == 0x8a);
  CHECK(rig.s.undo() == "Import MIDI");
  CHECK(rig.s.song() == Song{});
  CHECK(rig.s.track(0).engine == EngineType::None);
  CHECK(rig.s.redo() == "Import MIDI");
  CHECK(rig.s.track(0).engine == EngineType::Plaits);
  CHECK(rig.s.track(0).channel == 10);
}

TEST_CASE("studio MIDI: append uses the same tick positions in a swung project and preserves instruments") {
  MidiRig rig;
  rig.s.setEngine(4, EngineType::Chip);
  rig.s.setChannel(4, 12);
  auto song = rig.s.song();
  song.swing = 0.5;
  song.bpm = 90;
  song.names[4] = "Existing lead";
  rig.set(song);
  smf::Sequence seq;
  seq.tracks = {"Source"};
  seq.events = {{245, 0, {0x9c, 60, 127}}, {1101, 0, {0x8c, 60, 0}}};
  seq.length = 1920;
  MidiInOptions opt;
  opt.patternRows = 3;
  auto report = importMidi(rig.s, seq, opt);
  REQUIRE(report.routes.size() == 1);
  CHECK(report.routes[0].track == 4);
  CHECK_FALSE(report.routes[0].installed);
  CHECK(rig.s.track(4).engine == EngineType::Chip);
  CHECK(rig.s.song().names[4] == "Existing lead");
  CHECK(rig.s.song().patterns.front() == song.patterns.front());
  CHECK(report.firstOrder == 1);
  CHECK(report.patterns == 3);
  CHECK(rig.s.song().order[1].bpm == 120);
  MidiOutOptions output;
  output.from = 64;
  output.track = 4;
  auto back = exportMidi(rig.s, output, report);
  CHECK(back.length == 1920);
  REQUIRE(back.events.size() == 2);
  CHECK(back.events[0].tick == 245);
  CHECK(back.events[1].tick == 1101);
  output.end = 67;
  auto shortFile = exportMidi(rig.s, output, report);
  REQUIRE(shortFile.events.size() == 2);
  CHECK(shortFile.events[1].tick == 720);
  output.from = 67;
  output.end = 72;
  auto continuation = exportMidi(rig.s, output, report);
  REQUIRE(continuation.events.size() == 2);
  CHECK(continuation.events[0].tick == 0);
  CHECK(continuation.events[1].tick == 381);
  song = rig.s.song();
  song.chase = ChaseMode::Off;
  rig.set(song);
  CHECK(exportMidi(rig.s, output, report).events.empty());
}

TEST_CASE("studio MIDI: tracker cuts, repeat, retrigger and seeded omissions in the exported event stream") {
  MidiRig rig;
  Song song;
  song.patterns[0].rows = 4;
  song.patterns[0].notes = {{0, 0, 47, 90, 2.75}, {1, 0, 47, 64, 3.0}, {2, 0, -1}, {3, 0, 47, 127, 0.5, 0, 0}};
  song.order[0].repeat = 2;
  song.order[0].transpose = 12;
  rig.set(song);
  MidiReport report;
  auto exported = exportMidi(rig.s, {}, report);
  CHECK(report.notes == 4);
  REQUIRE(exported.events.size() == 8);
  for (int i : {0, 4}) {
    const auto start = static_cast<uint64_t>(i * 240);
    CHECK(exported.events[i].tick == start);
    CHECK(exported.events[i + 1].tick == start + 240);
    CHECK(exported.events[i + 1].msg.type() == 0x80);
    CHECK(exported.events[i + 2].tick == start + 240);
    CHECK(exported.events[i + 2].msg.data1 == 59);
    CHECK(exported.events[i + 3].tick == start + 480);
  }
}

TEST_CASE("studio MIDI: CC moves use assigned ranges and fractional breakpoints") {
  MidiRig rig;
  REQUIRE(rig.s.addMapping(2, 74, {0, kPan}, .75f, .25f) >= 0);
  smf::Sequence seq;
  seq.tracks = {"Controller"};
  seq.events = {{0, 0, {0xb2, 74, 64}}, {122, 0, {0xb2, 74, 17}}, {960, 0, {0xb2, 74, 127}}};
  seq.length = 1920;
  MidiInOptions in;
  in.controllers = true;
  auto report = importMidi(rig.s, seq, in);
  CHECK(report.controls == 3);
  REQUIRE(rig.s.song().lanes.size() == 1);
  CHECK(rig.s.song().lanes.front().target == "track1.pan");
  CHECK(rig.s.song().lanes.front().points.size() == 3);
  CHECK(exportMidi(rig.s, {}, report).events.empty());
  MidiOutOptions out;
  out.controllers = true;
  auto data = exportMidi(rig.s, out, report);
  REQUIRE(data.events.size() == 3);
  for (std::size_t i = 0; i < data.events.size(); ++i) {
    CHECK(data.events[i].tick == seq.events[i].tick);
    CHECK(data.events[i].msg.status == 0xb2);
    CHECK(data.events[i].msg.data1 == 74);
    CHECK(data.events[i].msg.data2 == seq.events[i].msg.data2);
  }
}

TEST_CASE("studio MIDI: bounded import with no partial changes on rejection") {
  MidiRig rig;
  smf::Sequence seq;
  seq.tracks = {"Invalid"};
  seq.length = 960;
  SUBCASE("tempo") {
    seq.tempos = {{0, 15000}};
  }
  SUBCASE("corrupt event") {
    seq.events = {{0, 0, {0x9f, 255, 1}}};
  }
  SUBCASE("duration") {
    seq.length = uint64_t{1} << 48;
  }
  SUBCASE("cell") {
    for (uint64_t i = 0; i < 17; ++i) seq.events.push_back({i, 0, {0x90, 0, 5}});
  }
  CHECK_THROWS_AS(importMidi(rig.s, seq), std::invalid_argument);
  CHECK_FALSE(rig.s.dirty());
  CHECK_FALSE(rig.s.canUndo());
  CHECK(rig.s.song() == Song{});
}

TEST_CASE("studio midi file: more channels than tracks add the tracks they need") {
  MidiRig rig;
  smf::Sequence seq;
  seq.ppq = 960;
  seq.tracks = {"Band"};
  seq.length = 960;
  for (int i = 0; i < 16; ++i) seq.events.push_back({0, 0, {static_cast<uint8_t>(0x90 | i), 60, 90}});
  importMidi(rig.s, seq);
  CHECK(rig.s.trackCount() == 16);
  CHECK(rig.s.track(15).engine != EngineType::None);
  CHECK(rig.s.song().patterns[0].notes.size() == 16);
}
