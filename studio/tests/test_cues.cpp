#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/changes.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/arrange.h"
#include "studio/midi_file.h"
#include "studio/pattern_pool.h"
#include "ui/app.h"

using namespace ion;
namespace {
using json = nlohmann::json;
struct CueRig {
  Config cfg;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("studio-cues-" + std::to_string(std::random_device{}()));
  Session s{*module, Paths::under(path), cfg};
  CueRig() { s.newProject("Notes"); }
  ~CueRig() { std::filesystem::remove_all(path); }
  auto keys(const std::vector<std::string>& events, int width = 80, int height = 24) {
    return ui::snapshot(s, *module, ui::ScreenId::Tracker, width, height, false, false, 1, events);
  }
};

Song cueSong() {
  Song song;
  song.patterns[0].rows = 8;
  song.order = {{"01", "First", 2}, {"01", "Second", 1}, {"01", "Last", 1}};
  song.cues = {{"cue-2", "To review", "open", 9, 16, 1, "Agent", "Check the tail", {{"Player", "Before the cut"}}},
               {"inbox", "Notes for later", "open"},
               {"cue-1", "Start", "marker", 0},
               {"finish", "Check", "done", 30, 32, 0}};
  normalizeSong(song);
  return song;
}
const Cue& at(const Song& song, std::string_view id) {
  for (const auto& c : song.cues)
    if (c.id == id) return c;
  throw std::invalid_argument("Cue missing");
}
}  // namespace
TEST_CASE("studio cues: canonical order, overlap, reply search and strict validation") {
  const auto s = cueSong();
  CHECK(s.cues.front().id == "cue-1");
  CHECK(s.cues.back().id == "inbox");
  CHECK(newCueId(s) == "cue-3");
  auto j = writeSong(s);
  CHECK(readSong(j) == s);
  const auto& c = s.cues[1];
  CHECK(cueAt(c, 9));
  CHECK(cueAt(c, 15));
  CHECK_FALSE(cueAt(c, 16));
  CHECK_FALSE(cueAt(s.cues.back(), 0));
  CHECK(cueAt(s.cues[0], 0));
  CHECK_FALSE(cueAt(s.cues[0], 1));
  CueFilter f;
  f.status = "open";
  f.query = "before";
  f.track = 1;
  f.from = 15;
  f.end = 16;
  CHECK(matchesCue(c, f));
  f.track = 2;
  CHECK_FALSE(matchesCue(c, f));
  f.track = 1;
  f.from = 1;
  f.end = 9;
  CHECK_FALSE(matchesCue(c, f));
  f.from = 15;
  f.end = 17;
  f.inbox = true;
  CHECK_FALSE(matchesCue(c, f));
  f = {};
  f.owner = "Agent";
  CHECK(matchesCue(c, f));
  CHECK(locateCue(s, 9) == CueLocation{0, 1, 1});
  CHECK(locateCue(s, 16) == CueLocation{1, 0, 0});
  CHECK_THROWS(locateCue(s, -1));
  CHECK_THROWS(locateCue(s, 32));
  for (auto bad : {R"({"id":"cue-1"})", R"({"id":"lol@"})", R"({"id":"hi hi"})", R"({"title":" "})",
                   R"({"detail":"\n"})", R"({"status":"closed"})", R"({"row":-1})", R"({"row":9.9})", R"({"track":-1})",
                   R"({"track":9})", R"({"end":9})", R"({"end":33})", R"({"replies":[{"by":"","text":"x"}]})",
                   R"({"replies":[{"by":"y","text":true}]})", R"({"replies":[{"by":"y","text":"x","typo":1}]})"}) {
    INFO(bad);
    auto doc = j;
    doc["cues"][1].update(json::parse(bad));
    CHECK_THROWS_AS(readSong(doc), std::invalid_argument);
  }
  auto tooMany = c;
  tooMany.replies.resize(kCueReplies + 1, {"Player", "Text"});
  std::vector<Cue> large{tooMany};
  CHECK_THROWS_AS(normalizeCues(large, 32), std::invalid_argument);
  large.clear();
  for (int i = 0; i < kMaxCues; ++i) {
    Song other;
    other.cues = large;
    auto id = newCueId(other);
    large.push_back({id, "Test", "marker", 0});
  }
  CHECK_NOTHROW(normalizeCues(large, 32));
  large.push_back({"last", "Test"});
  CHECK_THROWS_AS(normalizeCues(large, 32), std::invalid_argument);
}
TEST_CASE("studio cues: ripple follows repeated sections and rescues detached discussions") {
  auto song = cueSong();
  auto moved = editSections(song, SectionAction::Move, 0, 1, 2, true);
  const auto& m = at(moved.song, "cue-2");
  CHECK(m.row == 25);
  CHECK(m.end == 32);
  CHECK(m.replies.size() == 1);
  CHECK(at(moved.song, "finish").row == 14);
  CHECK(moved.automation.cuesMoved == 3);
  CHECK(moved.automation.cuesUnpinned == 0);
  auto duplicate = editSections(song, SectionAction::Clone, 0, 1, 0, true);
  CHECK(duplicate.song.cues.size() == 4);
  CHECK(at(duplicate.song, "cue-2").row == 25);
  auto removed = editSections(song, SectionAction::Remove, 0, 1, 0, true);
  CHECK(at(removed.song, "cue-2").row == -1);
  CHECK(at(removed.song, "cue-2").end == 0);
  CHECK(at(removed.song, "cue-2").owner == "Agent");
  CHECK(at(removed.song, "cue-2").replies[0].text == "Before the cut");
  CHECK(removed.automation.cuesUnpinned == 2);
  CHECK(removed.automation.message().find("inbox") != std::string::npos);
  CHECK_THROWS(editSections(song, SectionAction::Remove, 0, 1, 0, false));
  auto shrunk = song;
  shrunk.patterns[0].rows = 5;
  auto report = followSections(song, shrunk);
  CHECK(report.cuesUnpinned == 1);
  CHECK(at(shrunk, "cue-2").row == 6);
  CHECK(at(shrunk, "cue-2").end == 13);
  CHECK(at(shrunk, "finish").row == -1);
  auto separate = song;
  isolateRepeat(separate, 0, 1);
  CHECK(separate.cues == song.cues);
  CHECK(locateCue(separate, 9) == CueLocation{1, 0, 1});
}
TEST_CASE("studio cues: CLI editing, independent merge fields and thread conflict") {
  CueRig rig;
  auto& s = rig.s;
  applyEdit(s, json{{"song", writeSong(cueSong())}});
  applyEdit(s, json::parse(R"({"ops":[{"op":"order","action":"move","index":0,"to":2,"ripple":true},
       {"op":"cue","action":"update","id":"cue-2","title":"Review"},
       {"op":"cue","action":"reply","id":"cue-2","by":"Agent","text":"Ready","status":"done"}]})"));
  CHECK(at(s.song(), "cue-2").status == "done");
  CHECK(at(s.song(), "cue-2").row == 25);
  CHECK(at(s.song(), "cue-2").replies.size() == 2);
  auto current = s.song();
  for (auto bad : {R"({"op":"cue","action":"add","id":"cue-2","title":"Copy"})",
                   R"({"op":"cue","action":"remove","id":"unknown"})", R"({"op":"cue","action":"update","id":"cue-2"})",
                   R"({"op":"cue","action":"reply","id":"cue-2","by":"Agent","text":" "})"}) {
    CHECK_THROWS(applyEdit(s, json{{"ops", json::array({json::parse(bad)})}}));
    CHECK(s.song() == current);
  }
  auto base = json{{"song", writeSong(current)}}, local = base, other = base;
  local["song"]["cues"][0]["owner"] = "Team";
  other["song"]["cues"][1]["replies"].push_back({{"by", "Someone"}, {"text", "Other"}});
  std::vector<std::string> conflicts;
  const auto merged = mergeProjects(base, local, other, conflicts);
  REQUIRE(conflicts.empty());
  CHECK(merged["song"]["cues"][0]["owner"] == "Team");
  CHECK(!merged["song"]["cues"][1]["replies"].empty());
  local["song"]["cues"][1]["replies"].push_back({{"by", "Here"}, {"text", "Also"}});
  mergeProjects(base, local, other, conflicts);
  CHECK_FALSE(conflicts.empty());
}
TEST_CASE("studio cues: MIDI metadata carries marker titles only and protects existing anchors") {
  CueRig r;
  std::string error;
  auto song = cueSong();
  song.cues[0].owner = "Private owner";
  song.cues[0].detail = "Private detail";
  song.cues[0].replies.push_back({"Private author", "Private thread"});
  song.cues.push_back({"more", "Знак", "marker", 8, 13, 3});
  REQUIRE(r.s.setSong(song, "Demo", error));
  MidiReport report;
  auto sequence = exportMidi(r.s, {}, report);
  REQUIRE(sequence.cuePoints.size() == 2);
  CHECK(sequence.cuePoints[0].tick == 0);
  CHECK(sequence.cuePoints[1].tick == 1920);
  auto bytes = smf::writeSequence(sequence);
  std::string flat(bytes.begin(), bytes.end());
  CHECK(flat.find("Private") == std::string::npos);
  CHECK(flat.find("To review") == std::string::npos);
  auto round = smf::readSequence(bytes);
  REQUIRE(round.cuePoints.size() == 2);
  CHECK(round.cuePoints[1].label == "Знак");
  CHECK(exportMidi(r.s, MidiOutOptions{0}, report).cuePoints.size() == 1);
  auto region = exportMidi(r.s, MidiOutOptions{3, 8, 16}, report);
  REQUIRE(region.cuePoints.size() == 1);
  CHECK(region.cuePoints.front().tick == 0);
  CueRig fresh;
  REQUIRE(fresh.s.setCues({{"first", "Existing", "open", 59}}, "Cue", error));
  auto details = importMidi(fresh.s, round);
  CHECK(details.firstOrder == 1);
  REQUIRE(fresh.s.song().cues.size() == 3);
  CHECK(fresh.s.song().cues[0].row == 59);
  CHECK(fresh.s.song().cues[1].row == 64);
  CHECK(fresh.s.song().cues[2].row == 72);
  CHECK(fresh.s.song().cues[2].title == "Знак");
}

TEST_CASE("studio cues: keyboard adds, assigns, replies and jumps without tracker changes") {
  CueRig r;
  auto original = r.s.song().patterns;
  auto screen = r.keys({"^N", "a", "Scope", "Return", "o", "Agent", "Return", "g", "12 19", "Return", "e",
                        "Review fades", "Return", "y", "Listen", "Return"});
  CHECK(screen.find("CUES & NOTES") != std::string::npos);
  CHECK(screen.find("Review fades") != std::string::npos);
  REQUIRE(r.s.song().cues.size() == 1);
  const auto item = r.s.song().cues.front();
  CHECK(item.status == "open");
  CHECK(item.track == 1);
  CHECK(item.owner == "Agent");
  CHECK(item.row == 12);
  CHECK(item.end == 19);
  REQUIRE(item.replies.size() == 1);
  CHECK(item.replies[0].by == "Player");
  CHECK(item.replies[0].text == "Listen");
  CHECK(r.s.song().patterns == original);
  auto tracker = r.keys({"^N", "Return"});
  CHECK(tracker.find("TRACKER") != std::string::npos);
  CHECK(tracker.find("012/64") != std::string::npos);
  CHECK(tracker.find("Scope") != std::string::npos);
  CHECK(r.keys({"F12"}).find("012/64") != std::string::npos);
  CHECK(r.keys({"F11"}).find("012/64") != std::string::npos);
  r.keys({"^N", "d", "u", "^Z"});
  CHECK(r.s.song().cues[0].status == "done");
  CHECK(r.s.song().cues[0].row == 12);
  r.keys({"^N", "x", "x"});
  CHECK(r.s.song().cues.empty());
  CHECK(!r.s.undo().empty());
  CHECK(r.s.song().cues.size() == 1);
  r.keys({"^N", "i", "Pending", "Return", "/", "Pending", "Return", "y", "Ok", "Return"});
  REQUIRE(r.s.song().cues.size() == 2);
  auto inbox = r.s.song().cues.back();
  CHECK(inbox.row == -1);
  CHECK(inbox.track == -1);
  CHECK(inbox.replies.size() == 1);
  auto compact = r.keys({"^N", "?", "Down", "Escape", "Tab"}, 64, 18);
  CHECK(compact.find("Pending") != std::string::npos);
}
TEST_CASE("studio cues: search, input validation and cancellation protect existing notes") {
  CueRig r;
  std::string error;
  auto original = cueSong();
  REQUIRE(r.s.setSong(original, "Grid", error));
  auto view = r.keys({"^N", "/", "cut", "Return", "g", "^U", "20 45", "Return"});
  CHECK(view.find("outside arrangement") != std::string::npos);
  CHECK(r.s.song() == original);
  r.keys({"^N", "/", "cut", "Return", "e", "^U", "Révision", "Escape", "c", "End", "r", "^U", "Escape"});
  CHECK(r.s.song() == original);
  r.keys({"^N", "/", "cut", "Return", "b", "0"});
  CHECK(at(r.s.song(), "cue-2").track == -1);
  CHECK(at(r.s.song(), "cue-2").status == "marker");
}
