#include <doctest.h>

#include <algorithm>
#include <nlohmann/json.hpp>

#include "studio/chart.h"
#include "studio/chord_play.h"

namespace {
using namespace ion;
using nlohmann::json;
}  // namespace
TEST_CASE("studio chart: all 110 chord qualities, in-key extensions, slash bass and custom performance round trip") {
  Song s;
  for (const auto& quality : qualities()) {
    CAPTURE(quality.id);
    Chord ch;
    ch.quality = quality.id;
    if (quality.id == "custom") ch.custom = {0, 4, 6, 11, 14};
    ch.bass = 8;
    ch.velocity = 90;
    ch.rows = 13;
    s.harmony.draft = {ch};
    bool refs = false;
    auto line = chartLine(s.harmony, refs);
    auto edit = applyChart(s, {line, "replace"});
    CHECK(edit.harmony == s.harmony);
    CHECK(edit.count == 1);
    CHECK(edit.removed == 1);
  }
  for (const auto& scale : scales()) {
    s.harmony.scale = scale.id;
    for (int degree = 1; degree <= 7; ++degree)
      for (int color : kChartColors) {
        Chart spec;
        spec.mode = "replace";
        spec.line = std::to_string(degree);
        spec.color = color;
        auto result = applyChart(s, spec);
        const auto& ch = result.harmony.draft[0];
        CHECK(ch.degree == degree);
        CHECK(qualityFor(ch.quality).stack == (color == 3 ? 3 : (color + 1) / 2));
        bool refs = true;
        auto copy = s;
        copy.harmony = result.harmony;
        auto line = chartLine(result.harmony, refs);
        CHECK_FALSE(refs);
        CHECK(applyChart(copy, {line, "replace"}).harmony == result.harmony);
      }
  }
  s.harmony.scale = "major";
  auto c = chordFromSymbol(s.harmony, "Dbmaj9(#11)/Ab");
  c.gate = .85;
  c.strum = -.2;
  c.play = {"custom", 2, {{"all"}, {"tie"}, {"rest"}}};
  s.harmony.draft = {c};
  auto read = chartReport(s, json::object());
  CHECK(read["line"] == "@0");
  CHECK(read["references"] == true);
  CHECK(applyChart(s, readChart(read["op"])).harmony == s.harmony);
  CHECK(applyChart(s, {"@0*2"}).harmony.draft == std::vector<Chord>({c, c, c}));
}
TEST_CASE("studio chart: groups share the current meter after explicit durations, holds can cross a bar") {
  Song s;
  auto test = applyChart(s, {"| D♭maj9(♯11, 13)/A♭ | - |"});
  REQUIRE(test.harmony.draft.size() == 1);
  CHECK(test.bars == 2);
  CHECK(test.rows == 32);
  CHECK(test.harmony.draft.front().rows == 32);
  CHECK(test.harmony.draft.front().bass == 8);
  CHECK(test.tokens.front() == 2);
  CHECK(s.harmony.draft.empty());
  s.rowsPerBeat = 5;
  s.beatsPerBar = 3;
  auto repeat = applyChart(s, {"1.9:1b:v85 1.9*3 |"});
  CHECK(repeat.rows == 15);
  REQUIRE(repeat.count == 4);
  CHECK(repeat.harmony.draft[0].rows == 5);
  CHECK(repeat.harmony.draft[0].velocity == 85);
  CHECK(repeat.harmony.draft[1].rows == 4);
  CHECK(repeat.harmony.draft[2].rows == 3);
  CHECK(repeat.harmony.draft[3].rows == 3);
  CHECK(repeat.tokens[1] == repeat.tokens[3]);
  auto one = applyChart(s, {"D6/9/A:2b:v70:o-1"});
  CHECK(one.rows == 10);
  CHECK(one.harmony.draft[0].octave == -1);
  CHECK(one.harmony.draft[0].bass == 9);
  CHECK(applyChart(s, {"1:512"}).rows == 512);
  CHECK(applyChart(s, {"1*128"}).count == 128);
  for (int meter = 1; meter <= 16; ++meter)
    for (int resolution = 1; resolution <= 24; ++resolution) {
      s.beatsPerBar = meter;
      s.rowsPerBeat = resolution;
      int length = meter * resolution;
      int total = std::min(length, 17);
      auto group = applyChart(s, {"|1*" + std::to_string(total) + "|"});
      CHECK(group.count == total);
      CHECK(group.rows == length);
      for (const auto& chord : group.harmony.draft)
        CHECK((chord.rows == length / total || chord.rows == length / total + 1));
    }
}
TEST_CASE("studio chart: indexed insertion and replacement address the unmodified draft") {
  Song s;
  Chord ch;
  ch.rows = 11;
  ch.velocity = 89;
  ch.quality = "ninth";
  s.harmony.draft = {ch, ch};
  s.harmony.favorites = {ch};
  s.harmony.ideas = {saveIdea(s.harmony, "Before")};
  const auto before = s.harmony;
  Chart insert{"@0:v115:2b", "insert", 1};
  auto add = applyChart(s, insert);
  REQUIRE(add.harmony.draft.size() == 3);
  CHECK(add.start == 1);
  CHECK(add.removed == 0);
  CHECK(add.harmony.draft[1].rows == 8);
  CHECK(add.harmony.draft[1].velocity == 115);
  CHECK(add.harmony.draft[2] == ch);
  Chart slot{"@1:40", "slot", 0};
  auto replace = applyChart(s, slot);
  CHECK(replace.removed == 1);
  CHECK(replace.harmony.draft[0].rows == 40);
  CHECK(replace.harmony.draft[1] == ch);
  CHECK(replace.harmony.favorites == before.favorites);
  CHECK(replace.harmony.ideas == before.ideas);
  CHECK(s.harmony == before);
  CHECK(readChart(chartOperation(slot)) == slot);
  auto trial = chartReport(s, {{"line", "@0:44"}, {"mode", "slot"}, {"at", 1}});
  CHECK(trial["added"] == 1);
  CHECK(trial["rows"] == 55);
  CHECK(trial["slots"][1]["row"] == 11);
  CHECK(trial["slots"][1]["rows"] == 44);
  CHECK(applyChart(s, readChart(trial["op"])).harmony.draft[1].rows == 44);
}
TEST_CASE("studio chart: rejects ambiguous, invalid or unbounded inputs without changing the source") {
  Song s;
  auto old = s;
  for (std::string line : {"",        "  ",    "||",     "8",     "1.4",   "12",     "A(",       "A)",      "°",
                           "X",       "@0",    "-",      "1:3:5", "1:0",   "1:-1",   "1:513",    "1:v1:v2", "1:v128",
                           "1:g12",   "1:i12", "1:o12",  "1*0",   "1*129", "1*9*9",  "1:16 - |", "1:15|",   "1:16 1 |",
                           "1:512 -", "1:-",   "|1*17|", "1::",   "1:v",   "1 -:v2", "1:1b:4",   "@-1"}) {
    CAPTURE(line);
    CHECK_THROWS(applyChart(s, {line}));
  }
  CHECK_THROWS(applyChart(s, {"@0", "insert", 0}));
  CHECK_THROWS(applyChart(s, {"1", "replace", 1}));
  CHECK_THROWS(applyChart(s, {"1", "slot", 0}));
  CHECK_THROWS(applyChart(s, {"1", "insert", 1}));
  CHECK_THROWS(applyChart(s, {"|1|", "append", -1, 4}));
  CHECK_THROWS(applyChart(s, {std::string(kMaxChartBytes + 1, ' ')}));
  CHECK_THROWS(applyChart(s, {"1", "other"}));
  CHECK_THROWS(applyChart(s, {std::string("C\0", 2)}));
  CHECK_THROWS(readChart({{"op", "chart"}, {"line", "1"}, {"rows", false}}));
  CHECK_THROWS(readChart({{"op", "chart"}, {"line", "1"}, {"color", true}}));
  CHECK_THROWS(readChart({{"op", "chart"}, {"line", "1"}, {"typo", 1}}));
  CHECK(s == old);
}
