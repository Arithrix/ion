#include <doctest.h>

#include <filesystem>
#include <memory>
#include <random>

#include "project/session.h"
#include "studio/overdub.h"
#include "ui/screens.h"

using namespace ion;
namespace {
struct RecordingRig {
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{
      *m,
      Paths::under(std::filesystem::temp_directory_path() / ("ion-capture-" + std::to_string(std::random_device{}()))),
      cfg};
  CaptureTarget cursor;
  Overdub capture;
  static constexpr int row = 5760;
  RecordingRig() {
    s.newProject("Recording");
    Song song;
    song.bpm = 125;
    song.patterns[0].rows = 8;
    std::string error;
    REQUIRE(s.setSong(song, "fixture", error));
    for (int t = 0; t < kTrackCount; ++t) s.setChannel(t, t);
    s.commitEdit();
    capture.arm(s, *m);
  }
  ~RecordingRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  void run(int frames, bool poll = true) {
    REQUIRE(frames % 64 == 0);
    float buf[128];
    for (int f = 0; f < frames; f += 64) m->process(buf, 64);
    if (poll) drain();
  }
  void drain() {
    s.tick();
    auto warning = capture.drain(s, *m, cursor);
    INFO(warning);
    REQUIRE(warning.empty());
  }
  void send(MidiMessage msg) { REQUIRE(m->pushMidi({msg})); }
  const auto& notes() const { return s.song().patterns[0].notes; }
};
}  // namespace

TEST_CASE("studio overdub: nearest row wraps at the boundary of the recorded range") {
  RecordingRig r;
  const auto original = r.s.song();
  r.s.play({2, LoopMode::Range, 2, 4});
  r.run(18 * r.row / 10);
  r.send({0x90, 60, 76});
  r.run(4 * r.row / 10);
  REQUIRE(r.notes().size() == 1);
  CHECK(r.notes()[0].row == 2);
  CHECK(r.notes()[0].delay == 0);
  r.send({0x80, 60, 0});
  r.run(64);
  CHECK(r.notes()[0].gate == doctest::Approx(.4));
  CHECK(r.notes()[0].velocity == 76);
  const auto recorded = r.s.song();
  CHECK(r.s.undo() == "MIDI · overdub");
  CHECK(r.s.song() == original);
  CHECK(r.s.redo() == "MIDI · overdub");
  CHECK(r.s.song() == recorded);
}

TEST_CASE("studio overdub: delayed UI readback retains timing and separates transport passes") {
  RecordingRig r;
  r.s.play({2, LoopMode::Range, 2, 4});
  r.run(17 * r.row / 10, false);
  r.send({0x90, 60, 76});
  r.run(25 * r.row / 10, false);
  r.s.stop();
  r.run(64, false);
  r.s.play({5, LoopMode::Once});
  r.run(6 * r.row / 10, false);
  r.send({0x90, 60, 88});
  r.run(8 * r.row / 10, false);
  r.send({0x80, 60, 0});
  r.run(64);
  REQUIRE(r.notes().size() == 2);
  CHECK(r.notes()[0].row == 2);
  CHECK(r.notes()[0].gate == doctest::Approx(2.5));
  CHECK(r.notes()[1].row == 6);
  CHECK(r.notes()[1].gate == doctest::Approx(.8));
  CHECK(r.s.undo() == "MIDI · overdub");
  CHECK(r.notes().size() == 1);
  CHECK(r.s.undo() == "MIDI · overdub");
  CHECK(r.notes().empty());
}

TEST_CASE("studio overdub: free timing keeps repeated attacks, honors sustain and closes on disarm") {
  RecordingRig r;
  r.cursor.quantize = false;
  r.s.play();
  r.run(r.row / 5);
  r.send({0x90, 60, 76});
  r.run(r.row / 10);
  r.send({0xb0, 64, 127});
  r.send({0x80, 60, 0});
  r.run(r.row / 5);
  r.send({0xb0, 64, 0});
  r.run(r.row / 5);
  r.send({0x90, 60, 67});
  r.run(3 * r.row / 5);
  CHECK(r.capture.drain(r.s, *r.m, r.cursor, true).empty());
  REQUIRE(r.notes().size() == 2);
  CHECK(r.notes()[0].delay == doctest::Approx(.2));
  CHECK(r.notes()[0].gate == doctest::Approx(.3));
  CHECK(r.notes()[1].delay == doctest::Approx(.7));
  CHECK(r.notes()[1].gate == doctest::Approx(.6));
  CHECK(r.s.undo() == "MIDI · overdub");
  CHECK(r.notes().empty());
}

TEST_CASE("studio overdub: one stopped chord advances one step across channels and layers") {
  RecordingRig r;
  auto source = r.s.song();
  source.order[0].transpose = 5;
  std::string error;
  REQUIRE(r.s.setSong(source, "setup", error));
  r.s.setChannel(2, 0);
  r.cursor.allChannels = true;
  r.cursor.step = 2;
  r.send({0x90, 60, 86});
  r.run(128);
  r.send({0x91, 60, 45});
  r.run(128);
  r.send({0x80, 60, 0});
  r.run(128);
  CHECK(r.cursor.row == 0);
  r.send({0x91, 60, 0});
  r.run(128);
  CHECK(r.cursor.row == 2);
  REQUIRE(r.notes().size() == 3);
  for (int i = 0; i < 3; ++i) {
    CHECK(r.notes()[i].track == i);
    CHECK(r.notes()[i].note == 55);
    CHECK(r.notes()[i].velocity == (i == 1 ? 45 : 86));
  }
  r.send({0x90, 60, 86});
  r.send({0x80, 60, 0});
  r.run(128);
  CHECK(r.cursor.row == 4);
  CHECK(r.s.undo() == "MIDI · step");
  CHECK(r.notes().size() == 3);
  CHECK(r.s.undo() == "MIDI · step");
  CHECK(r.notes().empty());
}

TEST_CASE("studio overdub: manual edits win over late gate updates, previews never record") {
  RecordingRig r;
  Song song;
  song.harmony.draft.emplace_back();
  r.s.previewSong(previewDraft(song, 0, 0));
  r.send({0x90, 60, 90});
  r.run(128, false);
  r.s.stop();
  r.run(128);
  CHECK(r.notes().empty());
  r.s.play();
  r.send({0x90, 60, 96});
  r.run(r.row);
  REQUIRE(r.notes().size() == 1);
  auto hand = r.s.song();
  hand.patterns[0].notes[0].gate = 3;
  std::string err;
  REQUIRE(r.s.setSong(hand, "manual", err));
  r.s.commitEdit();
  r.send({0x80, 60, 0});
  r.run(128);
  CHECK(r.notes()[0].gate == 3);
  CHECK(r.s.undo() == "manual");
  CHECK(r.notes()[0].gate == doctest::Approx(.9));
  CHECK(r.s.undo() == "MIDI · overdub");
  CHECK(r.notes().empty());
}

TEST_CASE("studio overdub: final half row stays in one-shot range and follows a swung boundary") {
  RecordingRig r;
  auto song = r.s.song();
  song.swing = .5;
  std::string err;
  REQUIRE(r.s.setSong(song, "swing", err));
  r.s.play({6, LoopMode::Once});
  r.run(r.row * 18 / 10);
  r.send({0x90, 60, 77});
  r.run(r.row / 5);
  REQUIRE(r.notes().size() == 1);
  CHECK(r.notes()[0].row == 7);
  CHECK(r.notes()[0].gate == doctest::Approx(.4));
}
