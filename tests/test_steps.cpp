#include <doctest.h>

#include <algorithm>
#include <limits>
#include <nlohmann/json.hpp>
#include <random>

#include "studio/steps.h"
#include "studio/steps_json.h"

using namespace ion;
using nlohmann::json;

TEST_CASE("studio steps: named, numeric and crossed-octave spellings") {
  for (int n = 0; n <= 127; ++n) {
    CHECK(stepPitch(noteName(n)) == n);
    CHECK(stepPitch(std::to_string(n)) == n);
  }
  CHECK(stepPitch("C3") == 60);
  CHECK(stepPitch("B#2") == 60);
  CHECK(stepPitch("Cb3") == 59);
  CHECK(stepPitch("D♭3") == 61);
  CHECK(stepPitch("c♯3") == 61);
  for (auto word : {"", "-1", "C", "C9", "C-3", "G#8", "Cb-2", "C#3?", "128", "Hm4", "C3.5"})
    CHECK_THROWS_AS(stepPitch(word), std::invalid_argument);
}

TEST_CASE("studio steps: defaults, stacks, ties, cuts and repeated probes") {
  StepLine l;
  l.text = "60:v110:g.25:d.32:p75:r2+60:d.85    ... | !";
  l.from = 3;
  l.track = 7;
  auto written = expandSteps({}, l, 8);
  REQUIRE(written.written.size() == 3);
  CHECK((written.written.at(0) == Note{3, 7, 60, 110, .25, .32, 75, 2}));
  CHECK((written.written.at(1) == Note{3, 7, 60, 96, .9, .85}));
  CHECK((written.written.at(2) == Note{7, 7, -1}));
  CHECK(written.end == 8);
  l.text = "X--.  |  .";
  l.hit = 36;
  l.stride = 3;
  l.repeat = 2;
  l.velocity = 125;
  auto pulse = expandSteps({}, l, 33);
  REQUIRE(pulse.written.size() == 2);
  CHECK(pulse.written[0].note == 36);
  CHECK(pulse.written[0].velocity == 127);
  CHECK(pulse.written[0].gate == doctest::Approx(8.7));
  CHECK(pulse.written[1].row == 18);
  CHECK(pulse.steps == 10);
  CHECK(pulse.end == 33);
  l.text = "x.*2";
  auto repeated = expandSteps({}, l, 27);
  REQUIRE(repeated.written.size() == 4);
  CHECK(repeated.written[3].row == 21);
}

TEST_CASE("studio steps: a complex shape and individual draft voices") {
  Harmony h;
  h.smooth = true;
  h.draft = {chordFromSymbol(h, "Dbmaj9(#11)/Ab")};
  auto notes = voiceDraft(h).front().pitches;
  REQUIRE(notes.size() > 5);
  for (std::string shape : {"[Dbmaj9(#11)/Ab]", "@0"}) {
    StepLine l;
    l.text = shape + ":g.6:v73 -";
    auto result = expandSteps(h, l, 2);
    REQUIRE(result.written.size() == notes.size());
    for (size_t j = 0; j < notes.size(); ++j) {
      CHECK(result.written[j].note == notes[j]);
      CHECK(result.written[j].gate == doctest::Approx(1.6));
      CHECK(result.written[j].velocity == 73);
    }
  }
  for (auto key : {"@0.1", "@0.low", "@0.2", "@0.high"}) {
    StepLine l;
    l.text = key;
    auto result = expandSteps(h, l, 1);
    REQUIRE(result.written.size() == 1);
    CHECK(result.written[0].note == (l.text == "@0.high" ? notes.back() : l.text == "@0.2" ? notes[1] : notes.front()));
  }
  StepLine l;
  l.text = "[C7(b9,#11)]";
  CHECK(expandSteps(h, l, 1).written.size() >= 5);
  l.text = "[C+]";
  CHECK(expandSteps(h, l, 1).written.size() == 3);
}

TEST_CASE("studio steps: bad tokens never silently shorten or spill a line") {
  for (const auto* t : {" ",
                        "||",
                        "-",
                        "..-",
                        "x.-",
                        "!-",
                        "x:r2 -",
                        "x:",
                        "x:v127:v1",
                        "x:v0",
                        "x:d1",
                        "!+!",
                        "x:g.0001",
                        "x:g512 -",
                        "x:r17",
                        "x:p101",
                        "x:gNaN",
                        "x:dInf",
                        "x:z2",
                        "[",
                        "]",
                        "[]",
                        "[C3invalid]",
                        "*2",
                        "x*0",
                        "x*-5",
                        "x*513",
                        "x**2",
                        "x*8a",
                        "x|*2",
                        "x +",
                        "x+",
                        "x++x",
                        "@1",
                        "@0.0",
                        "@-1",
                        "60+60",
                        "9999999999999999999999999",
                        "[C7]:unknown",
                        "x:v.2",
                        "x..*512",
                        "x*512 .",
                        "x.1",
                        "x:g.9:d",
                        "x:r1.5",
                        "x:d-1",
                        "xi",
                        "|x:*4"}) {
    CAPTURE(t);
    StepLine l;
    l.text = t;
    CHECK_THROWS_AS(expandSteps({}, l, 512), std::invalid_argument);
  }
  StepLine cap;
  cap.text = "x*512";
  CHECK(expandSteps({}, cap, 512).written.size() == 512);
  cap.repeat = 2;
  CHECK_THROWS(expandSteps({}, cap, 512));
  cap.text.assign(kMaxStepText + 1, ' ');
  CHECK_THROWS(expandSteps({}, cap, 512));
  cap.text = "x";
  for (int n = 1; n <= 16; ++n) cap.text += "+" + std::to_string(n);
  CHECK_THROWS(expandSteps({}, cap, 512));
  cap.text = ".";
  cap.gate = std::numeric_limits<double>::quiet_NaN();
  CHECK_THROWS(expandSteps({}, cap, 512));
}

TEST_CASE("studio steps: accents and ghost notes read back as they were written") {
  Pattern p;
  p.rows = 8;
  StepLine l;
  l.hit = 38;
  l.text = "o.X.xo.X";
  l.mode = StepMode::Hit;
  const auto made = applySteps(p, {}, l);
  REQUIRE(made.notes.size() == 5);
  CHECK(made.notes[0].velocity == 56);
  CHECK(made.notes[1].velocity == 116);
  CHECK(made.notes[2].velocity == 96);
  p.notes = made.notes;
  CHECK(readSteps(p, 0, 0, 8, 4, 38, false).text == "o.X. | xo.X");
}

TEST_CASE("studio steps: selective replacement keeps cuts and other pitches") {
  Pattern p;
  p.notes = {{0, 0, 36}, {0, 0, 38}, {0, 3, 36}, {1, 0, -1}, {2, 0, 36}};
  auto before = p;
  StepLine l;
  l.hit = 36;
  l.text = ".x";
  CHECK_THROWS(applySteps(p, {}, l));
  l.mode = StepMode::Overlay;
  auto overlay = applySteps(p, {}, l);
  CHECK(overlay.notes.size() == 6);
  CHECK(overlay.removed == 0);
  l.mode = StepMode::Hit;
  auto single = applySteps(p, {}, l);
  CHECK(single.removed == 1);
  CHECK((single.notes == std::vector<Note>{{0, 0, 38}, {0, 3, 36}, {1, 0, -1}, {1, 0, 36}, {2, 0, 36}}));
  l.mode = StepMode::Replace;
  auto replaced = applySteps(p, {}, l);
  CHECK(replaced.removed == 3);
  CHECK((replaced.notes == std::vector<Note>{{0, 3, 36}, {1, 0, 36}, {2, 0, 36}}));
  l.mode = StepMode::Hit;
  l.text = "38";
  CHECK_THROWS(applySteps(p, {}, l));
  CHECK(p == before);
}

TEST_CASE("studio steps: read back 8192 dense events with exact gate, timing and probability") {
  std::mt19937 random(2412);
  Song s;
  auto& p = s.patterns.front();
  p.rows = 512;
  for (int i = 0; i < 8192; ++i) {
    Note n{i / 16, 3,
           (i % 16 == 0   ? -1
            : i % 16 == 1 ? 60
                          : static_cast<int>(random() % 128)),
           1 + int(random() % 127)};
    n.chance = int(random() % 101);
    n.ratchet = 1 + int(random() % 16);
    n.delay = std::generate_canonical<double, 53>(random);
    n.gate = .001 + 511 * std::generate_canonical<double, 53>(random);
    p.notes.push_back(n);
  }
  p.notes.front().delay = std::numeric_limits<double>::min();
  normalizeSong(s);
  for (bool midi : {true, false})
    for (int pitch : {-1, 60, 66, 127})
      for (int first : {0, 175}) {
        auto line = readSteps(p, 3, first, 512, 4, pitch, midi);
        auto check = applySteps(p, s.harmony, line);
        CHECK(check.notes == p.notes);
        CHECK(check.end == 512);
        CHECK(check.removed == static_cast<int>(check.written.size()));
      }
  auto report = stepReport(s, {{"order", 0}});
  REQUIRE(report["ops"].size() == 8);
  auto doc = writeSong(s);
  for (const auto& op : report["ops"]) editSteps(doc, doc["patterns"][0], op);
  CHECK(readSong(doc) == s);
}
