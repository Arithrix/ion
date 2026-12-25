#include <doctest.h>

#include <algorithm>
#include <bitset>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "project/session.h"
#include "studio/chord_search.h"
#include "studio/tones.h"
#include "ui/app.h"
#include "ui/screens.h"

using namespace ion;
namespace {
struct FinderRig {
  Config cfg;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("ion-find-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m, Paths::under(root), cfg};
  FinderRig() { s.newProject("Finder"); }
  ~FinderRig() { std::filesystem::remove_all(root); }
  std::string view(const std::vector<std::string>& keys, int width = 80, int height = 24) {
    return ui::snapshot(s, *m, ui::ScreenId::Chords, width, height, false, false, 0, keys);
  }
  void run() {
    float data[kBlockSize * 2]{};
    m->process(data, kBlockSize);
    s.tick();
  }
};
std::bitset<12> classes(const Voiced& v) {
  std::bitset<12> notes;
  for (int note : v.pitches) notes.set(note % 12);
  return notes;
}
}  // namespace

TEST_CASE("studio chord finder: every key and scale, every hit sounds inside the scale and survives serialization") {
  Song song;
  auto& h = song.harmony;
  for (const auto& sc : scales())
    for (int key = 0; key < 12; ++key) {
      CAPTURE(sc.id);
      CAPTURE(key);
      h.key = key;
      h.scale = sc.id;
      h.octave = key % 7;
      auto results = findChords(h, {});
      REQUIRE(!results.empty());
      std::bitset<12> inKey;
      for (int offset : sc.steps) inKey.set((key + offset) % 12);
      std::set<std::pair<int, std::vector<int>>> seen;
      std::bitset<12> roots;
      std::vector<Voiced> expected;
      h.draft.clear();
      for (const auto& result : results) {
        CHECK(result.outside == 0);
        CHECK((classes(result.voice) & ~inKey).none());
        CHECK(tonePitch(h, result.chord, 0) == result.root);
        roots.set(result.root);
        CHECK(seen.emplace(result.root, chordIntervals(h, result.chord)).second);
        CHECK(voiceChord(h, result.chord) == result.voice);
        h.draft.push_back(result.chord);
        expected.push_back(result.voice);
      }
      CHECK(roots == inKey);
      Harmony packed = h;
      while (!packed.draft.empty()) {
        h = packed;
        auto n = std::min(static_cast<std::size_t>(kMaxDraftSlots), packed.draft.size());
        h.draft.resize(n);
        auto loaded = readSong(writeSong(song));
        auto actual = voiceDraft(loaded.harmony);
        REQUIRE(actual.size() == n);
        CHECK(std::equal(actual.begin(), actual.end(), expected.begin()));
        packed.draft.erase(packed.draft.begin(), packed.draft.begin() + static_cast<long>(n));
        expected.erase(expected.begin(), expected.begin() + static_cast<long>(n));
      }
    }
}

TEST_CASE("studio chord finder: coloring, extended shapes, exact register, including and avoiding pitches") {
  Harmony h;
  ChordFilter f;
  f.inKey = false;
  f.root = 0;
  f.text = "maj13♯11";
  f.color = ChordColor::Rich;
  f.topMidi = 81;
  f.bass = 4;
  f.keep.set(6);
  f.avoid.set(5);
  Chord seed;
  seed.rows = 7;
  seed.velocity = 107;
  seed.strum = -.55;
  seed.gate = .6;
  auto matches = findChords(h, f, seed);
  REQUIRE(matches.size() == 1);
  const auto& x = matches.front();
  CHECK(x.chord.quality == "maj13#11");
  CHECK(x.voice.pitches.front() % 12 == f.bass);
  CHECK(x.voice.pitches.back() == f.topMidi);
  CHECK(x.chord.bass == -1);  // take an inversion before doubling an existing tone
  CHECK(x.chord.rows == 7);
  CHECK(x.chord.velocity == 107);
  CHECK(x.chord.strum == -.55);
  CHECK(x.chord.gate == .6);
  CHECK(x.outside == 1);
  f.maxVoices = 6;
  CHECK(findChords(h, f).empty());
  f.maxVoices = 8;
  f.bass = 1;
  auto slash = findChords(h, f);
  REQUIRE(slash.size() == 1);
  CHECK(slash[0].chord.bass == 1);
  CHECK(slash[0].voice.pitches.size() == 8);
  CHECK(slash[0].outside == 2);
  f.avoid.set(1);
  CHECK(findChords(h, f).empty());
  f = {};
  f.inKey = false;
  f.spacing = "rootless";
  f.avoid.set(0);
  f.root = 0;
  f.text = "velvet minor";
  auto found = findChords(h, f);
  REQUIRE(!found.empty());
  for (const auto& r : found) CHECK_FALSE(classes(r.voice).test(0));
  f.keep.set(0);
  CHECK(findChords(h, f).empty());
  f = {};
  f.maxVoices = 1;
  CHECK(findChords(h, f).empty());
  f.maxVoices = -1;
  CHECK_THROWS(findChords(h, f));
  f.maxVoices = 0;
  f.spacing = "invalid";
  CHECK_THROWS(findChords(h, f));
}

TEST_CASE("studio chord finder: filters apply after actual spacing, smooth movement and MIDI range correction") {
  Harmony h;
  h.smooth = true;
  std::array<int, 4> anchor{48, 52, 55, 59};
  std::mt19937 rng(3174);
  int accepted = 0;
  for (int round = 0; round < 160; ++round) {
    auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    h.scale = scales()[pick(static_cast<int>(scales().size()))].id;
    h.key = pick(12);
    h.octave = pick(7);
    ChordFilter f;
    f.inKey = false;
    f.root = pick(12);
    f.spacing = voicings()[pick(static_cast<int>(voicings().size()))];
    f.avoid.set(pick(12));
    if (round % 5) f.keep.set(pick(12));
    if (round % 2) f.bass = pick(12);
    if (round % 3)
      f.top = pick(12);
    else
      f.topMidi = 40 + pick(65);
    f.maxVoices = 4 + pick(5);
    auto matches = findChords(h, f, {}, anchor);
    for (const auto& m : matches) {
      ++accepted;
      CHECK(m.root == f.root);
      CHECK(m.chord.voicing == f.spacing);
      CHECK((classes(m.voice) & f.keep) == f.keep);
      CHECK((classes(m.voice) & f.avoid).none());
      CHECK(m.voice.pitches.size() <= static_cast<unsigned>(f.maxVoices));
      CHECK(voiceChord(h, m.chord, anchor) == m.voice);
      if (f.top >= 0) CHECK(m.voice.pitches.back() % 12 == f.top);
      if (f.bass >= 0) CHECK(m.voice.pitches.front() % 12 == f.bass);
      if (f.topMidi >= 0) CHECK(m.voice.pitches.back() == f.topMidi);
    }
  }
  CHECK(accepted > 50);
}

TEST_CASE("studio chord finder: tracker lookup follows transposition, gates and cuts, excluding drums") {
  FinderRig r;
  auto song = r.s.song();
  r.s.setEngine(2, EngineType::Drum);
  song.order[0].transpose = 2;
  song.patterns[0].notes = {{0, 0, 60, 100, 4}, {0, 1, 64, 80, 2}, {0, 2, 36, 92, 4}, {3, 0, -1}};
  std::string error;
  REQUIRE(r.s.setSong(song, "Fixture", error));
  CHECK(trackerKeysAt(r.s, .5) == std::vector<int>{62, 66});
  CHECK(trackerKeysAt(r.s, 0, 0) == std::vector<int>{62});
  CHECK(trackerKeysAt(r.s, 0, 2).empty());
  CHECK(trackerKeysAt(r.s, 2) == std::vector<int>{62});
  CHECK(trackerKeysAt(r.s, 3).empty());
  CHECK_THROWS(trackerKeysAt(r.s, -.25));
  CHECK_THROWS(trackerKeysAt(r.s, 64));
}

TEST_CASE("studio chord finder: interactive search by spelling, exact top, cancel and commit") {
  FinderRig r;
  const auto original = r.s.song();
  const std::vector<std::string> filter = {"/",        "k",      "1", "Tab", "Tab", "Tab",   "/",
                                           "maj13#11", "Return", "T", "^U",  "81",  "Return"};
  CHECK(r.view(filter).find("Cmaj13♯11") != std::string::npos);
  CHECK(r.s.song() == original);
  auto cancel = filter;
  cancel.insert(cancel.end(), {" ", "o", "Escape"});
  r.view(cancel);
  CHECK(r.s.song() == original);
  CHECK(r.s.track(0).engine == EngineType::Plaits);
  auto choose = filter;
  choose.insert(choose.end(), {"*", "Return", "Return"});
  r.view(choose);
  auto& h = r.s.song().harmony;
  REQUIRE(h.draft.size() == 1);
  REQUIRE(h.favorites.size() == 1);
  CHECK(h.draft[0] == h.favorites[0]);
  CHECK(h.draft[0].quality == "maj13#11");
  CHECK(voiceDraft(h)[0].pitches.back() == 81);
  CHECK(r.s.song().patterns == original.patterns);
  r.s.undo();
  CHECK(r.s.song().harmony.draft.empty());
  r.s.undo();
  CHECK(r.s.song() == original);
}

TEST_CASE(
    "studio chord finder: controller group survives release, matches exact high key and does not write a draft until "
    "asked") {
  using ftxui::Event;
  FinderRig r;
  auto screen = ui::makeChordsScreen();
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  c.cursor.sync(r.s);
  auto key = [&](char k) {
    REQUIRE(screen->beforeGlobal(c, Event::Character(k)));
    r.s.commitEdit();
  };
  auto dispatch = [&](MidiMessage msg) {
    r.s.sendMidi(msg);
    r.run();
    screen->tick(c);
  };
  key('/');
  key('g');
  CHECK(screen->active());
  dispatch({0x90, 60, 96});
  dispatch({0x90, 64, 96});
  dispatch({0x91, 65, 80});  // different channel
  dispatch({0x80, 60, 0});
  dispatch({0x80, 64, 0});
  key('g');
  dispatch({0x90, 74, 96});
  dispatch({0x80, 74, 0});
  key('g');
  dispatch({0x90, 48, 96});
  dispatch({0x80, 48, 0});
  CHECK(r.s.song().harmony.draft.empty());
  REQUIRE(screen->beforeGlobal(c, Event::Return));
  CHECK_FALSE(screen->active());
  REQUIRE(screen->onEvent(c, Event::Return));
  const auto& h = r.s.song().harmony;
  REQUIRE(h.draft.size() == 1);
  auto v = voiceDraft(h).front();
  CHECK(v.pitches.front() % 12 == 0);
  CHECK(v.pitches.back() == 74);
  CHECK(classes(v).test(4));
  screen->leave(c);
  r.run();
  CHECK_FALSE(r.m->popInput());
}

TEST_CASE("studio chord finder: redirection on no match, voice cap and mouse selection") {
  FinderRig r;
  CHECK(r.view({"/", "Right", "x"}).find("No matches") != std::string::npos);
  CHECK(r.view({"/", "Right", "x", "k"}).find("No matches") == std::string::npos);
  CHECK(r.view({"/", "Right", "x", "Return", "Return"}).find("No matches") != std::string::npos);
  CHECK(r.s.song().harmony.draft.empty());
  r.s.setEngine(0, EngineType::Acid);
  CHECK(r.view({"/", "l"}).find("Lift voice limit") != std::string::npos);
  r.s.setEngine(0, EngineType::None);
  auto frame = r.view({"/", "click:9,4"});
  CHECK(frame.find("No matches") != std::string::npos);
  r.view({"/", "Tab", "Tab", "Tab", "click:7,8", "Return", "Return"});
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(voiceDraft(r.s.song().harmony).front().pitches.size() >= 5);
}
