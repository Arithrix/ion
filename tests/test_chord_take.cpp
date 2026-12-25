#include <doctest.h>

#include <filesystem>
#include <memory>
#include <random>

#include "project/session.h"
#include "studio/chord_take.h"
#include "ui/app.h"
#include "ui/screens.h"

using namespace ion;
namespace {
struct TakeRig {
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m,
            Paths::under(std::filesystem::temp_directory_path() /
                         ("ion-chord-take-" + std::to_string(std::random_device{}()))),
            cfg};
  ChordTake take;
  static constexpr int row = 5760;
  TakeRig() {
    s.newProject("Take");
    auto song = s.song();
    song.bpm = 125;
    song.patterns.front().rows = 8;
    init(song);
  }
  ~TakeRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  void init(const Song& song) {
    std::string error;
    REQUIRE(s.setSong(song, "fixture", error));
    s.commitEdit();
  }
  void run(int frames = 64) {
    float buffer[128];
    REQUIRE(frames % 64 == 0);
    for (int i = 0; i < frames; i += 64) m->process(buffer, 64);
    s.tick();
  }
  void midi(MidiMessage msg) { REQUIRE(m->pushMidi({msg})); }
  void down(int n = 60, int v = 81) { midi({0x90, static_cast<uint8_t>(n), static_cast<uint8_t>(v)}); }
  void up(int n = 60) { midi({0x80, static_cast<uint8_t>(n), 0}); }
  void finish() { take.drain(s, *m, true); }
};
}  // namespace

TEST_CASE("studio chord take: rolled voicing uses exact played pitches, peak velocity and the palette length") {
  TakeRig r;
  auto song = r.s.song();
  song.harmony.smooth = true;
  r.init(song);
  Chord shape;
  shape.rows = 6;
  shape.gate = .7;
  r.take.arm(r.s, *r.m, 0, shape, false);
  r.midi({0x91, 55, 100});
  const std::vector<int> stack{48, 60, 64, 67, 71, 74, 78};
  for (int p : stack) r.down(p, p == 60 ? 95 : 80);
  r.up(48);
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK(r.take.count() == 0);
  CHECK(r.take.pitches() == stack);
  for (int n : stack) r.midi({0x90, static_cast<uint8_t>(n), 0});
  r.run();
  r.finish();
  REQUIRE(r.take.count() == 1);
  CHECK(r.take.warning().empty());
  CHECK(r.take.pitches().empty());
  const auto fixed = r.take.slots(false);
  CHECK(fixed == r.take.slots(true));
  CHECK(fixed.front().rows == 6);
  CHECK(fixed.front().gate == .7);
  CHECK(fixed.front().velocity == 95);
  CHECK(voiceChord(song.harmony, fixed.front(), stack).pitches == stack);
  CHECK(r.s.song() == song);
}

TEST_CASE("studio chord take: piano pedal gates, note groups and mappings are independent") {
  TakeRig r;
  r.take.arm(r.s, *r.m, 0, {}, false);
  r.midi({0xb0, 64, 127});
  r.down();
  r.up();
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK(r.take.pedal());
  CHECK(r.take.count() == 0);
  r.down();
  r.up();
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK(r.take.count() == 1);
  r.midi({0xb0, 64, 0});
  r.run();
  r.finish();
  CHECK(r.take.count() == 2);
  r.take.cancel(r.s);
  REQUIRE(r.s.addMapping(0, 64, {0, kPan}) >= 0);
  r.take.arm(r.s, *r.m, 0, {}, false);
  r.midi({0xb0, 64, 127});
  r.down();
  r.up();
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK_FALSE(r.take.pedal());
  CHECK(r.take.count() == 1);
}

TEST_CASE("studio chord take: event-time positions span transport loops and stop even if the UI polls late") {
  TakeRig r;
  r.take.arm(r.s, *r.m, 0, {}, false);
  r.s.play({2, LoopMode::Range, 2, 4});
  r.run(14 * r.row / 10);
  r.down();
  r.run(12 * r.row / 10);
  r.up();
  r.run(11 * r.row / 10);
  r.down();
  r.run(16 * r.row / 10);
  r.s.stop();
  r.run();
  r.s.play();
  r.run(6 * r.row);
  r.finish();
  REQUIRE(r.take.count() == 2);
  CHECK(r.take.slots(false)[0].rows == 4);
  CHECK(r.take.slots(false)[1].rows == 4);
  const auto timed = r.take.slots(true);
  CHECK(timed[0].rows == 3);
  CHECK(timed[0].gate == doctest::Approx(.4));
  CHECK(timed[1].rows == 1);
  CHECK(timed[1].gate == 1.);
  CHECK(r.s.song().harmony.draft.empty());
}

TEST_CASE("studio chord take: held white-key pads preserve complex shapes and ignore other channels and black keys") {
  TakeRig r;
  const auto& h = r.s.song().harmony;
  auto shape = chordFromSymbol(h, "Cmaj13(#11)/G");
  shape.voicing = "drop2";
  shape.strum = .3;
  shape.rows = 8;
  r.take.arm(r.s, *r.m, 0, shape, true);
  r.midi({0x91, 60, 90});
  r.down(61);
  r.down(60, 60);
  r.down(72, 105);
  r.up(60);
  r.up(61);
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK(r.take.count() == 1);
  CHECK(r.take.monitored() == voiceChord(h, shape).pitches);
  r.up(72);
  r.run();
  r.finish();
  auto slots = r.take.slots(false);
  REQUIRE(slots.size() == 2);
  shape.velocity = 60;
  CHECK(slots[0] == shape);
  shape.velocity = 105;
  CHECK(slots[1] == shape);
  r.take.remove(0);
  CHECK(r.take.count() == 1);
  CHECK(r.take.slots(false).front() == shape);
  r.take.cancel(r.s);
  CHECK(r.take.count() == 0);
}

TEST_CASE("studio chord take: only complete valid captures enter a bounded review") {
  TakeRig r;
  auto song = r.s.song();
  song.harmony.draft.resize(kMaxDraftSlots - 1);
  r.init(song);
  r.take.arm(r.s, *r.m, 0, {}, false);
  r.down(0);
  r.down(127);
  r.midi({0xb0, 123, 0});
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK(r.take.count() == 0);
  CHECK_FALSE(r.take.warning().empty());
  r.down();
  r.up();
  r.down();
  r.up();
  r.run();
  r.finish();
  CHECK(r.take.count() == 1);
  CHECK(r.take.warning().find("full") != std::string::npos);
  CHECK(r.s.song() == song);
}

TEST_CASE("studio chord take: console review auditions a suffix and appends the whole performance as one edit") {
  using ftxui::Event;
  TakeRig r;
  auto song = r.s.song();
  song.harmony.draft.emplace_back().rows = 5;
  song.harmony.smooth = true;
  r.init(song);
  auto screen = ui::makeChordsScreen();
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  c.cursor.sync(r.s);
  auto key = [&](const Event& e) {
    REQUIRE(screen->beforeGlobal(c, e));
    r.s.commitEdit();
  };
  key(Event::F3);
  CHECK(screen->reviewing());
  r.down();
  r.up();
  r.down();
  r.up();
  r.run();
  screen->tick(c);
  key(Event::F3);
  key(Event::Character('S'));
  CHECK(screen->reviewing());
  key(Event::Character(' '));
  r.run();
  CHECK(r.m->transport().preview.load());
  CHECK(r.s.song() == song);
  r.run(8 * r.row);
  CHECK_FALSE(r.m->transport().playing.load());
  key(Event::Return);
  CHECK_FALSE(screen->reviewing());
  REQUIRE(r.s.song().harmony.draft.size() == 3);
  CHECK(r.s.undo() == "Chords · append MIDI take");
  CHECK(r.s.song() == song);
  key(Event::F3);
  r.down();
  r.up();
  r.run();
  key(Event::Escape);
  CHECK_FALSE(screen->reviewing());
  CHECK(r.s.song() == song);
  screen->leave(c);
}

TEST_CASE("studio chord take: empty controller prompt and review keys work in a small console") {
  TakeRig r;
  auto frame = [&](std::vector<std::string> events) {
    return ui::snapshot(r.s, *r.m, ui::ScreenId::Chords, 80, 24, false, false, 0, events);
  };
  auto capture = frame({"F3", "Tab", "t", "S", "^Z"});
  CHECK(capture.find("CHORD TAKE") != std::string::npos);
  CHECK(capture.find("White key pads") != std::string::npos);
  CHECK(capture.find("Played timing") != std::string::npos);
  CHECK(frame({"F3", "F3"}).find("REVIEW") != std::string::npos);
  CHECK(frame({"F3", "Escape"}).find("CHORDS") != std::string::npos);
}

TEST_CASE("studio chord take: custom trigger captures a complex chord with its style, pitch and dynamics") {
  TakeRig r;
  auto song = r.s.song();
  auto& h = song.harmony;
  h.padThru = true;
  auto layout = padPage(h);
  auto ch = chordFromSymbol(h, "Dbmaj9(#11)/Ab");
  ch.inversion = 1;
  ch.rows = 6;
  ch.play.mode = "up";
  ch.strum = .39;
  ch.velocity = 107;
  layout[15].chord = ch;
  assignTrigger(layout, 16, 61);
  savePadPage(h, layout);
  r.init(song);
  r.take.arm(r.s, *r.m, 0, {}, true, &layout);
  CHECK(r.take.mapped());
  r.down(105);
  r.down(61, ch.velocity);
  r.up(105);
  r.run();
  r.take.drain(r.s, *r.m);
  CHECK(r.take.monitored() == voiceChord(h, ch).pitches);
  r.up(61);
  r.run();
  r.finish();
  REQUIRE(r.take.count() == 1);
  CHECK(r.take.slots(false).at(0) == ch);
  CHECK(r.s.song() == song);
}

TEST_CASE("studio chord take: hardware learn is reversible and the pad page resumes after recording") {
  TakeRig r;
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  auto screen = ui::makeChordsScreen();
  using ftxui::Event;
  auto send = [&](const Event& event) {
    CHECK(screen->beforeGlobal(c, event));
    r.run();
    screen->tick(c);
  };
  auto key = [&](char ch) { send(Event::Character(ch)); };
  auto hit = [&](int note) {
    r.down(note, 93);
    r.up(note);
    r.run();
    screen->tick(c);
  };
  auto before = r.s.song();
  key('y');
  key('k');
  REQUIRE(screen->reviewing());
  hit(91);
  hit(92);
  CHECK(r.s.song() == before);
  send(Event::Escape);
  CHECK_FALSE(screen->reviewing());
  CHECK(r.s.song() == before);
  key('k');
  hit(127);
  hit(127);
  hit(0);
  send(Event::Return);
  auto layout = padPage(r.s.song().harmony);
  CHECK(layout[0].trigger == 127);
  CHECK(layout[1].trigger == 0);
  CHECK(layout[2].trigger == 38);
  key('l');
  hit(37);
  CHECK_FALSE(screen->reviewing());
  CHECK(padPage(r.s.song().harmony)[2].trigger == 37);
  key('r');
  CHECK(padPage(r.s.song().harmony)[2].chord.has_value());
  send(Event::F9);
  REQUIRE(screen->active());
  send(Event::F3);
  hit(37);
  hit(0);  // unassigned
  send(Event::F3);
  REQUIRE(screen->reviewing());
  CHECK(r.s.song().harmony.draft.empty());
  send(Event::Return);
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(r.s.song().harmony.draft.front().velocity == 93);
  CHECK_FALSE(screen->reviewing());
  CHECK(screen->active());
  send(Event::Escape);
  CHECK_FALSE(screen->active());
  screen->leave(c);
}

TEST_CASE("studio chord take: a full learned permutation commits at pad 16 and undoes in one step") {
  TakeRig r;
  auto before = r.s.song();
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  auto screen = ui::makeChordsScreen();
  using ftxui::Event;
  CHECK(screen->beforeGlobal(c, Event::Character('y')));
  CHECK(screen->beforeGlobal(c, Event::Character('k')));
  for (int i = 0; i < 16; ++i) {
    CHECK(r.s.song() == before);
    r.down(51 - i);
    r.up(51 - i);
    r.run();
    screen->tick(c);
  }
  auto layout = padPage(r.s.song().harmony);
  for (int i = 0; i < 16; ++i) CHECK(layout[i].trigger == 51 - i);
  CHECK_FALSE(screen->reviewing());
  screen->leave(c);
  r.s.commitEdit();
  CHECK(r.s.undo() == "Map chord triggers");
  CHECK(r.s.song() == before);
}
