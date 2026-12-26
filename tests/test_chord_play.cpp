#include <doctest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/chord_play.h"
#include "studio/chord_search.h"
#include "ui/app.h"
#include "ui/screens.h"

using namespace ion;
namespace {
using json = nlohmann::json;
struct PlayRig {
  Config cfg;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("studio-play-" + std::to_string(std::random_device{}()));
  Session session{*module, Paths::under(root), cfg};
  PlayRig() { session.newProject("Play"); }
  ~PlayRig() { std::filesystem::remove_all(root); }
  std::string view(const std::vector<std::string>& keys, int w = 80, int h = 24) {
    return ui::snapshot(session, *module, ui::ScreenId::Chords, w, h, false, false, 2, keys);
  }
};

std::vector<int> positions(std::string_view mode, int count) {
  std::vector<int> result;
  for (const auto& step : playCycle({std::string(mode)}, count)) {
    const auto notes = playVoices(step, count);
    result.insert(result.end(), notes.begin(), notes.end());
  }
  return result;
}
}  // namespace
TEST_CASE("studio chord play: the cycle is relative to the finished voicing") {
  CHECK(positions("up", 4) == std::vector<int>{1, 2, 3, 4});
  CHECK(positions("down", 4) == std::vector<int>{4, 3, 2, 1});
  CHECK(positions("outside", 5) == std::vector<int>{1, 5, 2, 4, 3});
  CHECK(positions("inside", 4) == std::vector<int>{3, 2, 4, 1});
  CHECK(positions("bounce", 4) == std::vector<int>{1, 2, 3, 4, 3, 2});
  CHECK(positions("bounce", 1) == std::vector<int>{1});
  CHECK(playVoices({"voices", {1, 3, 5, 13}}, 3) == std::vector<int>{1, 3});
  CHECK(playVoices({"upper"}, 1) == std::vector<int>{1});
  CHECK(playVoices({"edges"}, 1) == std::vector<int>{1});
  CHECK(playVoices({"upper"}, 4) == std::vector<int>{2, 3, 4});
  CHECK(playVoices({"edges"}, 4) == std::vector<int>{1, 4});
  CHECK(playVoices({"low"}, 4) == std::vector<int>{1});
  CHECK(playVoices({"high"}, 4) == std::vector<int>{4});
  CHECK(playVoices({"rest"}, 4).empty());
  CHECK(playVoices({"tie"}, 4).empty());
  CHECK_THROWS_AS(playCycle({}, 0), std::invalid_argument);
  CHECK_THROWS_AS(playCycle({}, 14), std::invalid_argument);
  for (int count = 1; count <= kMaxPlayVoices; ++count) {
    for (const auto mode : kPlayModes) {
      if (mode == "custom") continue;
      auto steps = playCycle({std::string(mode)}, count);
      CHECK(steps.size() <= kMaxPlaySteps);
      std::vector<bool> seen(count + 1);
      for (const auto& step : steps) {
        int prev = 0;
        for (int pos : playVoices(step, count)) {
          REQUIRE(pos > prev);
          REQUIRE(pos <= count);
          seen[pos] = true;
          prev = pos;
        }
      }
      for (int n = 1; n <= count; ++n) CHECK(seen[n]);
    }
  }
}
TEST_CASE("studio chord play: a tied stack ends at the gated tail and never crosses a slot") {
  Chord ch;
  ch.rows = 7;
  ch.velocity = 110;
  ch.gate = .75;
  ch.strum = -.8;
  ch.play = {"custom", 2, {{"edges", {}, 45, .5}, {"tie"}, {"rest"}}};
  auto voice = voiceChord({}, ch);
  const auto hits = playChord(ch, voice);
  REQUIRE(hits.size() == 4);
  CHECK(hits[0].pitch == voice.pitches.front());
  CHECK(hits[1].pitch == voice.pitches.back());
  CHECK(hits[0].delay == doctest::Approx(.8));
  CHECK(hits[0].gate == doctest::Approx(2.2));
  CHECK(hits[1].gate == doctest::Approx(3));
  CHECK(hits[2].row == 6);
  CHECK(hits[2].gate == doctest::Approx(.1));
  CHECK(hits[3].gate == doctest::Approx(.5));
  for (auto& hit : hits) CHECK(hit.velocity == 127);
  CHECK(playPolyphony(ch, 3) == 2);
  ch.play.steps.front().accent = -126;
  ch.play.steps.front().gate = 0;
  ch.rows = 3;
  auto shortHits = playChord(ch, voice);
  REQUIRE(shortHits.size() == 2);
  CHECK(shortHits.front().velocity == 1);
  CHECK(shortHits.back().gate == doctest::Approx(2.75));
  ch.play.steps.front() = PlayStep{"rest"};
  CHECK(playChord(ch, voice).empty());
  CHECK(playPolyphony(ch, 3) == 0);
}
TEST_CASE("studio chord play: bounds for dense pitches, all directions and partial steps") {
  Chord ch;
  ch.quality = "custom";
  ch.custom = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  ch.bass = 0;
  const auto voice = voiceChord({}, ch);
  REQUIRE(voice.pitches.size() == 13);
  for (auto mode : kPlayModes) {
    INFO(mode);
    ch.play.mode = mode;
    if (mode == "custom")
      ch.play.steps = {{"rest"}, {"all"}, {"tie"}, {"upper"}, {"voices", {1, 9, 13}}};
    else
      ch.play.steps.clear();
    for (int rows : {1, 2, 29, 512}) {
      ch.rows = rows;
      for (int unit : {1, 3, 32}) {
        ch.play.stepRows = unit;
        for (double direction : {-.95, 0., .95}) {
          ch.strum = direction;
          ch.gate = direction < 0 ? .05 : 1;
          auto hits = playChord(ch, voice);
          std::map<int, int> perRow;
          int peak = 0;
          std::array<double, 128> last{};
          bool valid = true;
          for (auto& hit : hits) {
            peak = std::max(peak, ++perRow[hit.row]);
            if (hit.gate < .001 || hit.delay < 0 || hit.delay >= 1 || hit.row + hit.delay + hit.gate > rows + 1e-8 ||
                hit.row + hit.delay + 1e-8 < last[hit.pitch])
              valid = false;
            last[hit.pitch] = hit.row + hit.delay + hit.gate;
          }
          CHECK(valid);
          CHECK(peak == playPolyphony(ch, 13));
        }
      }
    }
  }
}
TEST_CASE("studio chord play: preview, writes and named drafts preserve timing") {
  Song s;
  auto& h = s.harmony;
  auto ch = chordFromSymbol(h, "Dbmaj9(#11,13,no5)/Ab");
  ch.rows = 19;
  ch.strum = .35;
  ch.play = {"custom", 3, {{"high", {}, 7, .8}, {"tie"}, {"all"}, {"rest"}}};
  h.draft = {ch};
  h.smooth = true;
  h.ideas = {saveIdea(h, "A")};
  h.favorites = {ch};
  s.order[0].transpose = 2;
  s.swing = .62;
  s.order[0].bpm = 114;
  auto preview = previewDraft(s, 0, 2);
  CHECK(preview.swing == s.swing);
  CHECK(preview.bpm == 114);
  CHECK(preview.patterns[0].notes == previewDraft(s, 0, 2, &ch, 0).patterns[0].notes);
  REQUIRE(insertDraft(s, 0, 2) == 1);
  normalizeSong(s);
  CHECK(s.patterns[1].notes == preview.patterns[0].notes);
  writeDraft(s, 0, 2, 4, false, 2);
  normalizeSong(s);
  auto expected = preview.patterns[0].notes;
  for (auto& n : expected) {
    n.note -= 2;
    n.row += 4;
  }
  CHECK(s.patterns[0].notes == expected);
  auto copy = s;
  CHECK_THROWS_AS(writeDraft(s, 0, 2, 4, false, 2), std::invalid_argument);
  CHECK(s == copy);
  CHECK(readSong(writeSong(s)) == s);
  CHECK(readSong(writeSong(s)).harmony.ideas[0].draft[0].play == ch.play);
  s.harmony.draft[0].play = {};
  CHECK(!writeSong(s)["harmony"]["draft"][0].contains("play"));
}
TEST_CASE("studio chord play: parser rejects inconsistent modes and broken step data") {
  Song s;
  s.harmony.draft.emplace_back();
  auto saved = writeSong(s);
  for (const auto* reject : {R"({})",
                             R"({"mode":"up","speed":2})",
                             R"({"mode":"up","step_rows":0})",
                             R"({"mode":"up","step_rows":33})",
                             R"({"mode":"wrong"})",
                             R"({"mode":"custom"})",
                             R"({"mode":"custom","steps":[]})",
                             R"({"mode":"up","steps":[{"pick":"all"}]})",
                             R"({"mode":"custom","steps":[{"pick":"tie"}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices","voices":[1.4]}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices","voices":[1,1]}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices","voices":[13,1]}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices","voices":[257]}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices","voices":[0]}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices","voices":[]}]})",
                             R"({"mode":"custom","steps":[{"pick":"high","voices":[1]}]})",
                             R"({"mode":"custom","steps":[{"pick":"voices"}]})",
                             R"({"mode":"custom","steps":[{"pick":"what"}]})",
                             R"({"mode":"custom","steps":[{"pick":"rest","accent":1}]})",
                             R"({"mode":"custom","steps":[{"pick":"all","gate":0.01}]})",
                             R"({"mode":"custom","steps":[{"pick":"all","accent":127}]})",
                             R"({"mode":"custom","steps":[{"pick":"all","typo":1}]})"}) {
    INFO(reject);
    saved["harmony"]["draft"][0]["play"] = json::parse(reject);
    CHECK_THROWS_AS(readSong(saved), std::invalid_argument);
  }
  ChordPlay tooMany{"custom"};
  tooMany.steps.resize(33);
  CHECK_THROWS_AS(validatePlay(tooMany), std::invalid_argument);
}
TEST_CASE("studio chord play: agent can apply, copy and clear styles. Cell edits stay local") {
  PlayRig rig;
  auto& s = rig.session;
  applyEdit(s, json::parse(R"({"ops":[{"op":"slot","action":"insert","chord":{"symbol":"C13"}},
    {"op":"slot","action":"insert","chord":{"symbol":"C13","rows":12}},
    {"op":"play_chords","start_slot":0,"count":1,"play":{"mode":"custom","steps":[{"pick":"all"}]}},
    {"op":"play_chords","source":0,"start_slot":1}]})"));
  const auto& list = s.song().harmony.draft;
  REQUIRE(list.size() == 2);
  CHECK(list[0].play == list[1].play);
  CHECK(list[1].rows == 12);
  CHECK(list[0].play.mode == "custom");
  applyEdit(s, json::parse(R"({"ops":[{"op":"slot","action":"update","index":1,"chord":{"play":{"mode":"up"}}}]})"));
  CHECK(s.song().harmony.draft[1].play == ChordPlay{"up"});
  CHECK(s.song().harmony.draft[0].play.mode == "custom");
  auto original = s.song();
  for (auto bad :
       {R"({"ops":[{"op":"play_chords","source":9}]})",
        R"({"ops":[{"op":"play_chords","source":0,"play":{"mode":"up"}}]})",
        R"({"ops":[{"op":"play_chords","start_slot":1,"count":2,"play":{"mode":"up"}}]})",
        R"({"ops":[{"op":"cell","track":1,"pattern":"01","row":3,"chord":{"degree":1,"play":{"mode":"up"}}}]})"}) {
    CHECK_THROWS(applyEdit(s, json::parse(bad)));
    CHECK(s.song() == original);
  }
  applyEdit(s, json::parse(R"({"ops":[{"op":"play_chords","play":{"mode":"stack"}}]})"));
  for (auto& chord : s.song().harmony.draft) CHECK(chord.play == ChordPlay{});
}
TEST_CASE("studio chord play: terminal grid, local cancel, all slots and one project undo") {
  PlayRig r;
  auto panel = r.view({"G", "3", "o", "Right", "Up", "a", "J", "g", "c", "v"});
  CHECK(panel.find("CHORD PLAY") != std::string::npos);
  CHECK(panel.find("Voice × step") != std::string::npos);
  CHECK(r.session.song().harmony.draft.empty());
  r.view({"G", "3", "f", "e", "Right", "x", "d", "Backspace", "Return", "Return"});
  auto list = r.session.song().harmony.draft;
  REQUIRE(list.size() == 1);
  CHECK(list[0].rows == 3);
  REQUIRE(list[0].play.steps.size() == 3);
  CHECK(list[0].play.steps[1].pick == "rest");
  r.view({"Tab", "G", "2", "y", "Escape"});
  CHECK(r.session.song().harmony.draft == list);
  r.view({"Tab", "d", "G", "2", "]", "y", "v", "Return"});
  list = r.session.song().harmony.draft;
  REQUIRE(list.size() == 2);
  for (auto& ch : list) {
    CHECK(ch.play == ChordPlay{"pulse", 2});
    CHECK(ch.rows == 3);
  }
  CHECK(r.session.song().patterns[0].notes.empty());
  CHECK(!r.session.undo().empty());
  for (auto& ch : r.session.song().harmony.draft) CHECK(ch.play.mode == "custom");
}
TEST_CASE("studio chord play: a one-voice search keeps extended arpeggiated shapes") {
  ChordFilter filter;
  filter.maxVoices = 1;
  CHECK(findChords({}, filter).empty());
  Chord chord;
  chord.play.mode = "up";
  auto hits = findChords({}, filter, chord);
  REQUIRE(!hits.empty());
  bool complex = false;
  for (auto& hit : hits) {
    if (hit.voice.pitches.size() >= 6) complex = true;
    CHECK(hit.chord.play == chord.play);
  }
  CHECK(complex);
}
