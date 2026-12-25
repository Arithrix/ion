#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/guard.h"
#include "project/history.h"
#include "project/session.h"

namespace {
using namespace ion;
namespace fs = std::filesystem;
using nlohmann::json;

struct Desk {
  fs::path root = fs::temp_directory_path() / ("studio-history-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Config config;
  Session s{*module, Paths::under(root), config};
  std::string error;
  Desk() {
    s.setBackground(true);
    s.newProject("A");
    REQUIRE(s.save(error));
  }
  ~Desk() { fs::remove_all(root); }
  fs::path dir() const { return s.paths().projectDir("A"); }
  void set(double bpm, bool write = false) {
    auto song = s.song();
    song.bpm = bpm;
    REQUIRE(s.setSong(song, "Tempo", error));
    s.commitEdit();
    if (write) REQUIRE(s.save(error));
  }
  double stored(const std::string& id) {
    const auto v = readVersion(s, id);
    CHECK(v.info.revision == revisionOf(v.document));
    return json::parse(v.document).at("song").at("bpm").get<double>();
  }
};
}  // namespace

TEST_CASE("studio history: exact prior bytes rotate, checkpoints and unrelated content stay") {
  Desk r;
  r.config.previousSaves = 2;
  REQUIRE(listVersions(r.s).empty());
  const auto original = r.s.savedDocument();
  r.set(83);
  auto saved = checkpoint(r.s, "First save");
  auto current = checkpoint(r.s, "Working · édition", true);
  CHECK(r.stored(saved.id) == 120);
  CHECK(r.stored(current.id) == 83);
  CHECK(r.s.savedDocument() == original);
  CHECK(r.s.dirty());
  REQUIRE(r.s.save(r.error));
  REQUIRE(r.s.save(r.error));
  auto all = listVersions(r.s);
  REQUIRE(all.size() == 3);
  CHECK(all.front().kind == VersionKind::Automatic);
  CHECK(readVersion(r.s, all.front().id).document == original);
  auto prior = readVersion(r.s, all.front().id);
  auto pin = checkpoint(r.s, "Keep automatic", false, &prior);
  auto arbitrary = saved.path.parent_path() / "unrelated.ion.json";
  REQUIRE(writeNewFileAtomic(arbitrary, "unrelated", r.error));
  r.set(94, true);
  r.set(115, true);
  r.set(98, true);
  all = listVersions(r.s);
  REQUIRE(all.size() == 5);
  CHECK(r.stored(all[0].id) == 115);
  CHECK(r.stored(all[1].id) == 94);
  CHECK_FALSE(fs::exists(prior.info.path));
  CHECK(fs::exists(arbitrary));
  CHECK(r.stored(pin.id) == 120);
  CHECK(r.stored(current.id) == 83);
  CHECK(versionSummary(current)["title"] == "Working · édition");
  CHECK_THROWS(checkpoint(r.s, "Bad/name"));
  CHECK_THROWS(checkpoint(r.s, ""));
  CHECK_THROWS(checkpoint(r.s, std::string(97, 'a')));
  CHECK_THROWS(checkpoint(r.s, std::string("a\0b", 3)));
  CHECK_THROWS(checkpoint(r.s, "\xff"));
  CHECK_THROWS(readVersion(r.s, "../project"));
  CHECK_THROWS(readVersion(r.s, prior.info.id));
  r.config.previousSaves = 0;
  r.set(99, true);
  CHECK(listVersions(r.s).size() == 5);
  ProjectGuard guard(r.dir());
  CHECK_THROWS(checkpoint(r.s, "Busy"));
}

TEST_CASE("studio history: restoring the project returns old controls while keeping undo, disk and clock") {
  Desk r;
  auto& s = r.s;
  s.setEngine(1, EngineType::Chip);
  s.setParam({1, kFader}, -4.f);
  s.commitEdit();
  r.set(80, true);
  const auto version = checkpoint(s, "Before");
  s.setEngine(1, EngineType::Plaits);
  s.setParam({1, kFader}, -7.f);
  r.set(113, true);
  const auto latest = s.revision();
  r.set(122);
  s.followClock(true);
  const auto view = s.reviewVersion(version.id);
  REQUIRE_MESSAGE(view.ready(), view.error);
  CHECK(view.version());
  const int steps = s.undoSteps();
  REQUIRE(s.acceptExternal(view, r.error));
  CHECK(s.followsClock());
  CHECK(s.undoSteps() == steps + 1);
  CHECK(s.dirty());
  CHECK(s.revision() == latest);
  CHECK_FALSE(s.changedOnDisk());
  CHECK(s.track(1).engine == EngineType::Chip);
  CHECK(s.param({1, kFader}) == -4);
  CHECK(s.song().bpm == 80);
  CHECK(s.undo() == "restore version");
  CHECK(s.track(1).engine == EngineType::Plaits);
  CHECK(s.param({1, kFader}) == -7);
  CHECK(s.song().bpm == 122);
  CHECK(s.undo() == "Tempo");
  CHECK(s.song().bpm == 113);
  CHECK(s.redo() == "Tempo");
  CHECK(s.redo() == "restore version");
  REQUIRE(s.save(r.error));
  CHECK(s.revision() != latest);
  CHECK(r.stored(listVersions(s).front().id) == 113);
}

TEST_CASE("studio history: recover harmony, one pattern with global retiming or all song data") {
  Desk r;
  auto& s = r.s;
  s.setInsert(0, 0, EffectType::Drive);
  auto then = s.song();
  then.bpm = 84;
  then.harmony.key = 4;
  then.patterns[0].rows = 8;
  then.patterns[0].name = "Then";
  then.patterns[0].lanes = {{"track1.fx1.on", {{0, 1}}}, {"track1.fader", {{1, -9}}}};
  REQUIRE(s.setSong(then, "Then", r.error));
  s.commitEdit();
  REQUIRE(s.save(r.error));
  auto version = checkpoint(s, "Earlier");
  s.setInsert(0, 0, EffectType::Compressor);
  Song today;
  today.patterns[0].rows = 16;
  today.order[0].repeat = 2;
  today.lanes = {{"track2.pan", {{0, 0}, {11, .8f}, {18, -.4f}, {32, 0}}}};
  REQUIRE(s.setSong(today, "Now", r.error));
  s.commitEdit();
  auto harmony = s.reviewVersion(version.id, {Recall::Harmony, {}});
  REQUIRE_MESSAGE(harmony.ready(), harmony.error);
  REQUIRE(s.acceptExternal(harmony, r.error));
  auto expected = today;
  expected.harmony = then.harmony;
  CHECK(s.song() == expected);
  CHECK(s.undo() == "restore version");
  CHECK(s.song() == today);
  auto pattern = s.reviewVersion(version.id, {Recall::Pattern, "01"});
  REQUIRE_MESSAGE(pattern.ready(), pattern.error);
  REQUIRE(s.acceptExternal(pattern, r.error));
  CHECK(s.song().bpm == 120);
  CHECK(s.song().harmony.key == 0);
  CHECK(s.song().order[0].repeat == 2);
  CHECK(s.song().patterns[0].name == "Then");
  CHECK(s.song().patterns[0].rows == 8);
  REQUIRE(s.song().patterns[0].lanes.size() == 2);
  for (auto& lane : s.song().patterns[0].lanes) CHECK(lane.enabled == (lane.target == "track1.fader"));
  auto points = s.song().lanes[0].points;
  REQUIRE(points.size() == 3);
  CHECK(points[1].row == 10);
  CHECK(points[2].row == 16);
  CHECK(s.undo() == "restore version");
  CHECK(s.song() == today);
  CHECK_FALSE(s.reviewVersion(version.id, {Recall::Pattern, "XX"}).ready());
  auto songOnly = s.reviewVersion(version.id, {Recall::Song, {}});
  REQUIRE_MESSAGE(songOnly.ready(), songOnly.error);
  REQUIRE(s.acceptExternal(songOnly, r.error));
  CHECK(s.song().bpm == 84);
  CHECK(s.song().harmony.key == 4);
  CHECK(s.song().lanes.empty());
  CHECK(s.song().order[0].repeat == 1);
  CHECK(s.insert(0, 0) == EffectType::Compressor);
}

TEST_CASE("studio history: source, disk, working copy, recovery and generation are rechecked") {
  Desk r;
  auto version = checkpoint(r.s, "Earlier");
  r.set(106, true);
  auto view = r.s.reviewVersion(version.id);
  REQUIRE_MESSAGE(view.ready(), view.error);
  SUBCASE("file modified") {
    std::ofstream(version.path, std::ios::app) << " ";
    CHECK_THROWS(readVersion(r.s, version.id));
  }
  SUBCASE("file moved to symlink") {
    fs::rename(version.path, r.root / "other");
    fs::create_symlink(r.root / "other", version.path);
  }
  SUBCASE("open document changed") {
    r.s.setParam({1, kFader}, -9.f);
  }
  SUBCASE("project reloaded") {
    REQUIRE(r.s.load("A", r.error));
  }
  SUBCASE("newer autosave") {
    auto path = r.s.paths().autosaveFile("A");
    REQUIRE(writeNewFileAtomic(path, r.s.toJson(), r.error));
    fs::last_write_time(path, fs::file_time_type::clock::now() + std::chrono::seconds(3));
  }
  SUBCASE("disk changed") {
    std::ofstream(r.s.paths().projectFile("A"), std::ios::app) << " ";
    CHECK_THROWS(checkpoint(r.s, "Old"));
    CHECK_FALSE(r.s.reviewVersion(version.id).ready());
  }
  CHECK_FALSE(r.s.acceptExternal(view, r.error));
  CHECK(r.s.song().bpm == 106);
  CHECK_FALSE(r.error.empty());
}

TEST_CASE("studio history: automatic history errors do not prevent saving, foreign files are left alone") {
  Desk r;
  fs::create_directory_symlink(r.root, r.dir() / "versions");
  r.set(77, true);
  CHECK_FALSE(r.s.historyWarning().empty());
  CHECK_THROWS(listVersions(r.s));
  CHECK_THROWS(checkpoint(r.s, "Symlink"));
  CHECK_FALSE(r.s.changedOnDisk());
  fs::remove(r.dir() / "versions");
  r.set(78, true);
  CHECK(r.s.historyWarning().empty());
  auto items = listVersions(r.s);
  REQUIRE(items.size() == 1);
  CHECK(r.stored(items[0].id) == 77);
  REQUIRE(writeFileAtomic(items[0].path, "manually replaced", r.error));
  r.config.previousSaves = 1;
  r.set(79, true);
  CHECK(fs::exists(items[0].path));
  CHECK_THROWS(readVersion(r.s, items[0].id));
}

TEST_CASE("studio history: parallel autosave conflicts are local-only and recoverable by ID") {
  Desk r;
  auto secondModule = std::make_unique<Module>();
  Session other(*secondModule, r.s.paths(), r.config);
  REQUIRE(other.load("A", r.error));
  auto disk = json::parse(r.s.savedDocument());
  disk["song"]["bpm"] = 102;
  REQUIRE(writeFileAtomic(r.s.paths().projectFile("A"), disk.dump(), r.error));
  r.set(104);
  r.s.autosaveIfNeeded();
  other.setParam({0, kFader}, -10);
  other.autosaveIfNeeded();
  REQUIRE(listVersions(r.s).empty());
  auto initial = listVersions(r.s, true);
  REQUIRE(initial.size() == 2);
  r.set(105);
  r.s.autosaveIfNeeded();
  auto files = listVersions(r.s, true);
  REQUIRE(files.size() == 2);
  CHECK_THROWS(readVersion(r.s, files.front().id));
  std::string id;
  for (auto& info : files) {
    auto copy = readVersion(r.s, info.id, true);
    if (json::parse(copy.document)["song"]["bpm"] == 105) {
      id = info.id;
      REQUIRE(writeFileAtomic(info.path, copy.document + " ", r.error));
    }
  }
  REQUIRE_FALSE(id.empty());
  r.set(106);
  r.s.autosaveIfNeeded();
  CHECK(listVersions(r.s, true).size() == 3);
  REQUIRE(r.s.load("A", r.error));
  CHECK(r.s.song().bpm == 102);
  CHECK_FALSE(r.s.reviewVersion(id).ready());
  auto view = r.s.reviewVersion(id, {}, true);
  REQUIRE_MESSAGE(view.ready(), view.error);
  REQUIRE(r.s.acceptExternal(view, r.error));
  CHECK(r.s.song().bpm == 105);
  CHECK(r.s.dirty());
  CHECK_FALSE(r.s.changedOnDisk());
}

TEST_CASE("studio history: a startup recovery choice applies only to the bytes the user was offered") {
  Desk r;
  r.set(90);
  REQUIRE(r.s.autosaveIfNeeded());
  const auto file = r.s.paths().autosaveFile("A");
  const auto project = r.s.paths().projectFile("A");
  fs::last_write_time(file, fs::last_write_time(project));
  REQUIRE(r.s.hasRecovery("A"));
  std::string offered;
  REQUIRE(readFile(file, offered));
  REQUIRE(r.s.load("A", r.error));
  SUBCASE("discard the same file") {
    CHECK(r.s.discardRecovery(offered, r.error));
    CHECK_FALSE(fs::exists(file));
    CHECK_FALSE(r.s.hasRecovery("A"));
    CHECK(r.s.song().bpm == 120);
  }
  SUBCASE("recover the same file") {
    CHECK(r.s.recover("A", r.error, &offered));
    CHECK(r.s.song().bpm == 90);
    CHECK(r.s.dirty());
    fs::remove(file);
    // Recreate a missing recovery copy at exit even after no further edits.
    REQUIRE(r.s.autosaveIfNeeded());
    CHECK(fs::exists(file));
    REQUIRE(r.s.save(r.error));
    CHECK_FALSE(fs::exists(file));
  }
  SUBCASE("file replaced by another session") {
    REQUIRE(writeFileAtomic(file, offered + " ", r.error));
    CHECK_FALSE(r.s.recover("A", r.error, &offered));
    CHECK_FALSE(r.s.discardRecovery(offered, r.error));
    std::string text;
    REQUIRE(readFile(file, text));
    CHECK(text == offered + " ");
    CHECK(r.s.song().bpm == 120);
  }
  SUBCASE("another save after the dialog appeared") {
    REQUIRE(writeFileAtomic(project, r.s.savedDocument() + " ", r.error));
    CHECK_FALSE(r.s.recover("A", r.error, &offered));
    CHECK_FALSE(r.s.discardRecovery(offered, r.error));
    CHECK(fs::exists(file));
  }
  SUBCASE("busy directory") {
    r.set(95);
    ProjectGuard guard(r.dir());
    std::string error;
    CHECK_FALSE(r.s.autosaveIfNeeded(&error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(r.s.discardRecovery(offered, error));
    CHECK_FALSE(r.s.recover("A", error, &offered));
    CHECK(fs::exists(file));
    CHECK(r.s.song().bpm == 95);
  }
}
