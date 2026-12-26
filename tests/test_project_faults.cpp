// Project faults found in the 2.0 audit.
#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>

#include "core/text.h"
#include "project/changes.h"
#include "project/session.h"
#include "studio/arrange.h"
#include "studio/song.h"

using namespace ion;
namespace fs = std::filesystem;

namespace {
struct Desk {
  fs::path root = fs::temp_directory_path() / ("ion-faults-" + std::to_string(::getpid()));
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  Desk() {
    s.setBackground(true);
    s.newProject("Desk");
  }
  ~Desk() { fs::remove_all(root); }
};
}  // namespace

TEST_CASE("faults: an old-encoding file name can't stop a project from saving") {
  CHECK(validUtf8("Café ♭ 𝄞"));
  CHECK_FALSE(validUtf8("Caf\xe9"));
  CHECK_FALSE(validUtf8("\xc0\xaf"));
  CHECK_FALSE(validUtf8("\xed\xa0\x80"));
  Desk d;
  std::string error;
  d.s.setEngine(0, EngineType::Drum);
  d.s.setPadSample(0, 0, "/samples/Caf\xe9.wav");
  CHECK(d.s.track(0).pads[0].sample.empty());
  CHECK(d.s.takeMessage().find("UTF-8") != std::string::npos);
  Song song = d.s.song();
  song.clips = {{"Caf\xe9.wav", 0, 0, 4}};
  CHECK_FALSE(d.s.setSong(song, "clip", error));
  CHECK(d.s.save(error));
}

TEST_CASE("faults: an adopted edit is one step and keeps what changed meanwhile") {
  Desk d;
  std::string error;
  REQUIRE(d.s.save(error));
  const std::string base = d.s.liveDocument();
  CHECK(d.s.liveDocument() == base);
  auto next = nlohmann::json::parse(base);
  next["song"]["bpm"] = 141;
  d.s.setParam({0, kFader}, -6);
  d.s.commitEdit();
  const int steps = d.s.undoSteps();
  const auto generation = d.s.projectGeneration();
  REQUIRE(d.s.adopt(base, next.dump(), "faster", error));
  CHECK(d.s.song().bpm == 141);
  CHECK(d.s.param({0, kFader}) == -6);
  CHECK(d.s.undoSteps() == steps + 1);
  CHECK(d.s.projectGeneration() == generation);
  CHECK(d.s.undo() == "faster");
  CHECK(d.s.song().bpm != 141);
  CHECK(d.s.param({0, kFader}) == -6);
  next["tracks"][0]["mixer"]["fader"] = -12;
  CHECK_FALSE(d.s.adopt(base, next.dump(), "clash", error));
  CHECK(error.find("fader") != std::string::npos);
}

TEST_CASE("faults: recordings follow their section when the arrangement moves") {
  Song s;
  s.patterns[0].rows = 16;
  s.order = {{"01", "A"}, {"01", "B"}, {"01", "C"}};
  s.clips = {{"b.wav", 0, 18, 4}, {"long.wav", 1, 16, 32}};
  normalizeSong(s);
  auto moved = editSections(s, SectionAction::Move, 1, 1, 0, true).song;
  CHECK(moved.clips[0].row == 2);
  auto removed = editSections(s, SectionAction::Remove, 1, 1, 0, true);
  REQUIRE(removed.song.clips.size() == 1);
  CHECK(removed.song.clips[0].file == "long.wav");
  CHECK(removed.song.clips[0].row == 16);
  CHECK(removed.song.clips[0].length == 16);
  CHECK(removed.song.clips[0].trimIn == 16);
  CHECK(removed.automation.clipsRemoved == 1);
}

TEST_CASE("faults: moved sections and edits placed on them aren't merged blindly") {
  Song s;
  s.patterns[0].rows = 16;
  s.order = {{"01", "A"}, {"01", "B"}};
  s.cues = {{"c", "Check", "open", 20, 0}};
  normalizeSong(s);
  auto doc = [](const Song& song) { return nlohmann::json{{"format", kProjectFormat}, {"song", writeSong(song)}}; };
  Song local = s, incoming = s;
  local.order.insert(local.order.begin(), Order{"01", "Intro"});
  incoming.cues[0].row = 24;
  std::vector<std::string> conflicts;
  mergeProjects(doc(s), doc(local), doc(incoming), conflicts);
  CHECK(conflicts.size() >= 1);
}
