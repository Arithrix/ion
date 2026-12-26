#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/changes.h"
#include "project/guard.h"
#include "project/proposal.h"
#include "project/session.h"
#include "studio/agent.h"
#include "ui/app.h"
#include "ui/proposal_panel.h"

namespace {
using namespace ion;
using nlohmann::json;
namespace fs = std::filesystem;

struct Inbox {
  Config config;
  fs::path root = fs::temp_directory_path() / ("studio-inbox-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> human = std::make_unique<Module>(), robot = std::make_unique<Module>();
  Session local{*human, Paths::under(root), config}, agent{*robot, Paths::under(root), config};
  std::string error;
  json before, edit;
  Inbox() {
    local.newProject("Desk");
    REQUIRE(local.save(error));
    agent.setBackground(true);
    REQUIRE(agent.load("Desk", error));
    before = json::parse(agent.toJson());
    edit = {{"revision", agent.revision()}, {"song", {{"bpm", 99}}}};
  }
  ~Inbox() { fs::remove_all(root); }
  ProposalSubmission send(std::string title = "Tempo", std::string message = "Slower", bool dry = false) {
    return submitProposal(agent, before, edit, title, message, dry);
  }
  std::string submit() {
    applyEdit(agent, edit);
    return send().info.id;
  }
  fs::path file(const std::string& id, bool archived = false) {
    return proposalDirectory(local, archived) / (id + ".ionproposal");
  }
  std::string disk() {
    std::string bytes;
    REQUIRE(readFile(local.paths().projectFile(local.name()), bytes));
    return bytes;
  }
  std::string snapshot(std::vector<std::string> keys, int w = 80, int h = 24) {
    return ui::snapshot(local, *human, ui::ScreenId::Tracker, w, h, false, false, 0, keys);
  }
};

TEST_CASE("studio proposals: dry run, publication, exact retries and reversible archive leave the song alone") {
  Inbox r;
  const auto disk = r.disk();
  CHECK_THROWS(r.send());  // no edit
  applyEdit(r.agent, r.edit);
  CHECK_THROWS(r.send(" "));
  CHECK_THROWS(r.send("Title\n"));
  CHECK_THROWS(r.send(std::string(97, 'x')));
  CHECK_THROWS(r.send("safe", std::string(513, 'x')));
  CHECK_THROWS(r.send("safe", "\x1b[2J"));
  auto preview = r.send("Tempo", "Slower", true);
  CHECK_FALSE(preview.created);
  CHECK_FALSE(fs::exists(proposalDirectory(r.local)));
  const auto id = preview.info.id;
  CHECK(id.size() == 16);
  CHECK(r.send().created);
  CHECK_FALSE(r.send().created);
  auto rows = listProposals(r.local);
  REQUIRE(rows.size() == 1);
  CHECK(rows[0].id == id);
  CHECK(rows[0].revision == r.local.revision());
  auto p = readProposal(r.local, id);
  CHECK(json::parse(p.edit()) == r.edit);
  CHECK(json::parse(p.base()).at("song") == r.before["song"]);
  CHECK(json::parse(p.proposed()).at("song").at("bpm") == 99);
  CHECK_FALSE(p.info.archived);
  archiveProposal(r.local, id);
  CHECK_THROWS(archiveProposal(r.local, id));
  CHECK(listProposals(r.local).empty());
  CHECK(listProposals(r.local, true).size() == 1);
  CHECK(readProposal(r.local, id).info.archived);
  const auto retry = r.send();
  CHECK_FALSE(retry.created);
  CHECK(retry.info.archived);
  archiveProposal(r.local, id, false);
  CHECK_FALSE(readProposal(r.local, id).info.archived);
  auto next = r.send("Other");
  CHECK(next.created);
  CHECK(next.info.id != id);
  CHECK(listProposals(r.local).size() == 2);
  CHECK(r.disk() == disk);
  CHECK_FALSE(r.local.dirty());
  CHECK_FALSE(r.local.changedOnDisk());
}

TEST_CASE("studio proposals: a saved advance, a local edit and an agent change merge in one undo") {
  Inbox r;
  auto id = r.submit();
  r.local.setParam({3, kPan}, .25f);
  r.local.commitEdit();
  REQUIRE(r.local.save(r.error));
  auto current = r.local.revision();
  const auto disk = r.disk();
  CHECK(current != r.agent.revision());
  auto local = r.local.song();
  local.names[2] = "Live";
  REQUIRE(r.local.setSong(local, "live edit", r.error));
  r.local.commitEdit();
  r.local.autosaveIfNeeded();
  const auto label = r.local.undoLabel();
  auto view = r.local.reviewProposal(id);
  INFO(view.error);
  REQUIRE(view.ready());
  REQUIRE(view.proposal());
  CHECK(view.merging);
  CHECK(view.changes.size() == 1);
  CHECK(json::parse(view.previewDocument(false))["song"]["bpm"] == 120);
  auto next = json::parse(view.previewDocument(true));
  CHECK(next["song"]["track_names"][2] == "Live");
  CHECK(next["song"]["bpm"] == 99);
  CHECK(r.local.song() == local);
  REQUIRE(r.local.acceptExternal(view, r.error));
  CHECK(r.local.undoLabel() == "apply proposal");
  CHECK(r.local.song().bpm == 99);
  CHECK(r.local.song().names[2] == "Live");
  CHECK(r.local.param({3, kPan}) == .25f);
  CHECK(r.local.dirty());
  CHECK(r.disk() == disk);
  CHECK(current == r.local.revision());
  CHECK(listProposals(r.local).empty());
  CHECK(listProposals(r.local, true).size() == 1);
  CHECK_FALSE(r.local.reviewProposal(id).ready());
  CHECK(r.local.undo() == "apply proposal");
  CHECK(r.local.song() == local);
  CHECK(r.local.undoLabel() == label);
  CHECK(r.local.reviewProposal(id).ready());
  CHECK(r.local.redo() == "apply proposal");
  REQUIRE(r.local.save(r.error));
  CHECK(r.local.revision() != current);
  REQUIRE(r.agent.load("Desk", r.error));
  CHECK(r.local.song() == r.agent.song());
  CHECK_FALSE(r.agent.reviewProposal(id).ready());
}

TEST_CASE("studio proposals: stale reviews are rejected without changing live controls") {
  Inbox r;
  auto id = r.submit();
  auto view = r.local.reviewProposal(id);
  REQUIRE(view.ready());
  SUBCASE("local control") {
    r.local.setParam({1, kFader}, -12);
  }
  SUBCASE("local document generation") {
    REQUIRE(r.local.load("Desk", r.error));
  }
  SUBCASE("remote save") {
    REQUIRE(r.agent.save(r.error));
    CHECK_FALSE(r.local.reviewProposal(id).ready());
    CHECK_THROWS(r.send("Changed"));
  }
  SUBCASE("new foreign recovery") {
    r.agent.autosaveIfNeeded();
    auto path = r.local.paths().autosaveFile("Desk");
    REQUIRE(fs::exists(path));
    fs::last_write_time(path, fs::file_time_type::clock::now() + std::chrono::seconds(3));
    REQUIRE(r.local.hasRecovery("Desk"));
  }
  SUBCASE("another client archived the proposal") {
    archiveProposal(r.agent, id);
  }
  SUBCASE("damaged request") {
    std::ofstream file(r.file(id), std::ios::app);
    file << "\n";
  }
  SUBCASE("metadata changed") {
    std::string bytes;
    REQUIRE(readFile(r.file(id), bytes));
    bytes.replace(bytes.find("Slower"), 6, "Faster");
    REQUIRE(writeFileAtomic(r.file(id), bytes, r.error));
  }
  SUBCASE("proposal moved to a symbolic link") {
    auto path = r.file(id);
    fs::rename(path, r.root / "moved");
    fs::create_symlink(r.root / "moved", path);
    CHECK_THROWS(readProposal(r.agent, id));
  }
  SUBCASE("missing proposal") {
    fs::remove(r.file(id));
  }
  auto saved = r.disk();
  auto live = r.local.song();
  auto level = r.local.param({1, kFader});
  CHECK_FALSE(r.local.acceptExternal(view, r.error));
  CHECK_FALSE(r.error.empty());
  CHECK(r.local.song() == live);
  CHECK(r.local.param({1, kFader}) == level);
  CHECK(r.disk() == saved);
}

TEST_CASE("studio proposals: concurrent edits to the same field or note cell stay separate") {
  Inbox r;
  auto song = r.local.song();
  SUBCASE("parameter") {
    song.bpm = 181;
  }
  SUBCASE("cell") {
    song.patterns[0].notes.push_back({11, 0, 60, 87});
    r.edit["song"] = writeSong(r.agent.song());
    r.edit["song"]["patterns"][0]["notes"] = {{{"track", 1}, {"row", 11}, {"note", 60}, {"velocity", 17}}};
  }
  REQUIRE(r.local.setSong(song, "mine", r.error));
  auto id = r.submit();
  auto view = r.local.reviewProposal(id);
  CHECK_FALSE(view.ready());
  CHECK(view.conflicts.size() == 1);
  CHECK_FALSE(r.local.acceptExternal(view, r.error));
  CHECK(r.local.song() == song);
  CHECK(listProposals(r.local).size() == 1);
}

TEST_CASE("studio proposals: corrupt and unrelated entries cannot hide a valid proposal") {
  Inbox r;
  const auto id = r.submit();
  for (const auto* bad : {"", "../", "aaaaaaaaaaaaaaa/", "ABCDEFGHIJKLMNOP", "1234"}) {
    CHECK_THROWS(readProposal(r.local, bad));
    CHECK_THROWS(archiveProposal(r.local, bad));
    CHECK_FALSE(r.local.reviewProposal(bad).ready());
  }
  fs::path dir = proposalDirectory(r.local);
  std::ofstream(r.file("0000000000000000")) << std::string(5000, 'x');
  std::ofstream(r.file("not-a-proposal")) << "data";
  std::ofstream(dir / "other.txt") << "ignore";
  fs::create_directory(r.file("ffffffffffffffff"));
  const auto entries = listProposals(r.local);
  CHECK(entries.size() == 3);
  CHECK(std::count_if(entries.begin(), entries.end(), [](const auto& i) { return !i.error.empty(); }) == 2);
  CHECK(r.local.reviewProposal(id).ready());
  CHECK_FALSE(r.local.reviewProposal("0000000000000000").ready());
  fs::rename(dir, r.root / "moved");
  fs::create_directory_symlink(r.root / "moved", dir);
  CHECK_THROWS(r.send("Invalid directory"));
  CHECK_THROWS(readProposal(r.local, id));
  CHECK_THROWS(listProposals(r.local));
}

TEST_CASE("studio proposals: publication shares the save lock and checks the saved base") {
  Inbox r;
  auto id = r.submit();
  auto view = r.local.reviewProposal(id);
  REQUIRE(view.ready());
  {
    ProjectGuard hold(r.local.paths().projectDir("Desk"));
    REQUIRE(hold.fd >= 0);
    CHECK_THROWS(r.send("Second"));
    CHECK_THROWS(archiveProposal(r.local, id));
    CHECK_FALSE(r.local.acceptExternal(view, r.error));
  }
  r.local.setParam({1, kFader}, -2);
  REQUIRE(r.local.save(r.error));
  CHECK_THROWS(r.send("Different file"));
  CHECK(listProposals(r.local).size() == 1);
  CHECK(r.local.reviewProposal(id).ready());
}
TEST_CASE("studio proposals: details expose the changed stack, named control and automation point") {
  Inbox r;
  auto base = r.local.song();
  base.patterns[0].notes.push_back({9, 0, 60, 82});
  base.patterns[0].notes.push_back({17, 1, -1});
  base.lanes.push_back({"track1.fader", {{0, -12}, {31, -6}}});
  auto next = base;
  next.lanes[0].points.back().value = -3;
  next.patterns[0].notes.front().velocity = 108;
  next.patterns[0].notes.back().row = 18;
  auto a = r.before, b = r.before;
  a["song"] = writeSong(base);
  b["song"] = writeSong(next);
  b["saved_at"] = "later";
  b["tracks"][0]["mixer"]["pan"] = .25;
  auto rows = detailProject(a, b);
  REQUIRE(rows.size() == 5);
  auto contains = [&](std::string text) {
    return std::any_of(rows.begin(), rows.end(),
                       [&](const auto& line) { return line.find(text) != std::string::npos; });
  };
  CHECK(contains("T1 r9   60 v82 g"));
  CHECK(contains("→ 60 v108 g"));
  CHECK(contains("T2 r17   cut → —"));
  CHECK(contains("T2 r18   — → cut"));
  CHECK(contains("track1.fader].points[31.0].value   -6 → -3"));
  CHECK(contains("pan   0 → 0.25"));
  CHECK_FALSE(contains("saved_at"));
}

TEST_CASE("studio proposals: reload notifications survive pending-inbox refresh") {
  Inbox r;
  ui::Context ctx(r.local, *r.human, nullptr, nullptr);
  ui::ProposalPanel panel;
  panel.poll(ctx, true);
  CHECK(panel.pending() == 0);
  r.submit();
  panel.poll(ctx, false);
  CHECK(panel.pending() == 1);
  CHECK(ctx.flash.find("proposal waiting") != std::string::npos);
  ctx.flash = "Reloaded Desk";
  REQUIRE(r.local.load("Desk", r.error));
  panel.poll(ctx, true);
  CHECK(ctx.flash == "Reloaded Desk");
  CHECK(panel.pending() == 1);
}

TEST_CASE("studio proposals: keyboard review, archive, restoration, application and undo") {
  Inbox r;
  CHECK(r.snapshot({"^P"}).find("inbox is empty") != std::string::npos);
  auto id = r.submit();
  auto disk = r.disk();
  auto view = r.snapshot({"^K", "propos", "Return"});
  CHECK(view.find("PROPOSALS") != std::string::npos);
  CHECK(view.find("Slower") != std::string::npos);
  CHECK(view.find("120 → 99") != std::string::npos);
  CHECK(r.snapshot({"^P", "d"}, 60, 24).find("bpm   120 → 99") != std::string::npos);
  CHECK(r.snapshot({"^P", "x", "Tab"}, 128, 36).find("x  Restore") != std::string::npos);
  CHECK(readProposal(r.local, id).info.archived);
  r.snapshot({"^P", "Tab", "x", "Tab", "Escape"});
  CHECK_FALSE(readProposal(r.local, id).info.archived);
  CHECK_FALSE(r.local.dirty());
  CHECK(r.snapshot({"^P", "Return"}).find("Applied proposal") != std::string::npos);
  CHECK(r.local.song().bpm == 99);
  CHECK(r.local.dirty());
  CHECK(r.disk() == disk);
  CHECK(readProposal(r.local, id).info.archived);
  r.snapshot({"^Z"});
  CHECK(r.local.song().bpm == 120);
  r.snapshot({"^P", "Tab", "Return", "^S"});
  CHECK(r.local.song().bpm == 99);
  CHECK_FALSE(r.local.dirty());
  CHECK(r.disk() != disk);
}

TEST_CASE("studio proposals: only a ready preview offers acceptance") {
  Inbox r;
  r.submit();
  auto original = r.local.song();
  auto mine = original;
  mine.bpm = 110;
  REQUIRE(r.local.setSong(mine, "mine", r.error));
  r.local.commitEdit();
  auto view = r.snapshot({"^P", "Return"});
  CHECK(view.find("Overlapping edits") != std::string::npos);
  CHECK(view.find("Enter  Apply") == std::string::npos);
  CHECK(r.local.song() == mine);
  CHECK(listProposals(r.local).size() == 1);
  r.snapshot({"^P", "Escape", "^Z"});
  CHECK(r.local.song() == original);
  r.snapshot({"^P", "Return", "^Z"});
  CHECK(r.local.song() == original);
}
}  // namespace

TEST_CASE("studio proposals: edits cannot silently reroute a controller or automation to another device") {
  Inbox r;
  r.local.setInsert(0, 0, EffectType::Compressor);
  r.local.setEngine(0, EngineType::Plaits);
  REQUIRE(r.local.save(r.error));
  REQUIRE(r.agent.load("Desk", r.error));
  r.before = json::parse(r.agent.toJson());
  r.edit = {{"revision", r.agent.revision()}};
  bool independent = false;
  SUBCASE("song automation, shared key") {
    auto song = r.local.song();
    song.lanes = {{"track1.fx1.on", {{0, 1}}}};
    r.edit["song"] = writeSong(song);
  }
  SUBCASE("pattern automation") {
    auto song = r.local.song();
    song.patterns.front().lanes = {{"track1.fx1.ratio", {{0, 4}}}};
    r.edit["song"] = writeSong(song);
  }
  SUBCASE("MIDI control") {
    r.edit["cc"] = {{{"cc", 41}, {"target", "track1.fx1.on"}}};
  }
  SUBCASE("modulation") {
    r.edit["routes"] = {{{"track", 1}, {"route", 1}, {"target", "track1.fx1.ratio"}}};
  }
  SUBCASE("synth") {
    auto song = r.local.song();
    song.lanes = {{"track1.plaits.poly", {{0, 4}}}};
    r.edit["song"] = writeSong(song);
  }
  SUBCASE("fader automation remains independent") {
    auto song = r.local.song();
    song.lanes = {{"track1.fader", {{0, -4}}}};
    r.edit["song"] = writeSong(song);
    independent = true;
  }
  const auto proposal = r.submit();
  r.local.setInsert(0, 0, EffectType::Chorus);
  r.local.setEngine(0, EngineType::Chip);
  auto view = r.local.reviewProposal(proposal);
  CHECK(view.ready() == independent);
  if (independent) {
    REQUIRE(r.local.acceptExternal(view, r.error));
    CHECK(r.local.song().lanes.front().target == "track1.fader");
  } else {
    CHECK_FALSE(view.conflicts.empty());
    CHECK_FALSE(r.local.acceptExternal(view, r.error));
  }
  CHECK(r.local.track(0).engine == EngineType::Chip);
  CHECK(r.local.insert(0, 0) == EffectType::Chorus);
}
