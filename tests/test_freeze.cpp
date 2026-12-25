#include <doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <random>

#include "engine/fm/fm_engine.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/freeze.h"

using namespace ion;
namespace fs = std::filesystem;
using Freeze = Session::Freeze;

namespace {
struct Rig {
  fs::path root = fs::temp_directory_path() / ("ion-freeze-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Config config;
  Session session{*module, Paths::under(root), config};

  Rig() {
    session.newProject("Cold");
    edit({{"song", {{"bpm", 140}, {"swing", .1}}},
          {"tracks", {{{"track", 1}, {"sound", "felt_tines"}, {"inserts", {{{"type", "delay"}, {"params", {{"mix", .3}}}}}}},
                      {{"track", 2}, {"sound", "rubber"}}}},
          {"ops", {{{"op", "pattern"}, {"pattern", "01"}, {"rows", 16}},
                   {{"op", "steps"}, {"pattern", "01"}, {"track", 1}, {"line", "C4 - E4 - G4 . B4 - D4 - . . [Am7] - - -"}},
                   {{"op", "steps"}, {"pattern", "01"}, {"track", 2}, {"line", "C2 . C2 . . C2 . . G1 . . . C2 . . ."}}}}});
  }
  ~Rig() { fs::remove_all(root); }
  void edit(const nlohmann::json& j) {
    applyEdit(session, j);
    settle();
  }
  void settle() {
    REQUIRE(session.waitForSamples(10000));
    std::vector<float> buf(2 * 256);
    for (int i = 0; i < 8; ++i) {
      module->process(buf.data(), 256);
      session.tick();
    }
  }
  // The first track over the song's first 1.5 seconds, and the most voices heard at once.
  std::vector<float> hear(int* voices = nullptr) {
    session.stop();
    std::vector<float> buf(2 * 256), stem(2 * kBlockSize), out;
    for (int i = 0; i < 400; ++i) module->process(buf.data(), 256);  // let everything ring out
    session.play({0, LoopMode::Once});
    int most = 0;
    for (int i = 0; i < 1125; ++i) {
      module->process(buf.data(), kBlockSize);
      module->copyStem(0, stem.data());
      session.tick();
      most = std::max(most, module->status().trackVoices[0].load());
      out.insert(out.end(), stem.begin(), stem.end());
    }
    session.stop();
    if (voices) *voices = most;
    return out;
  }
  // As renderFreeze does, but in this process.
  void freeze(int track) {
    const auto job = planFreeze(session, track);
    auto other = std::make_unique<Module>();
    Session s(*other, session.paths(), config);
    s.setBackground(true);
    s.newProject(session.name());
    std::string error;
    REQUIRE_MESSAGE(s.fromJson(job.document, error), error);
    PrintFile file(session.paths().projectDir(session.name()), job.source, makePrint(*other, s, job.source), nullptr, "frozen");
    session.setFrozen(track, {file.publish(), job.key});
    file.commit();
    settle();
  }
};
double difference(const std::vector<float>& a, const std::vector<float>& b) {
  double most = 0;
  for (std::size_t i = 0; i < a.size(); ++i) most = std::max(most, std::abs(double(a[i]) - b[i]));
  return most;
}
}  // namespace

TEST_CASE("freeze: a frozen track sounds the same with its instrument at rest") {
  Rig r;
  auto& s = r.session;
  int voices = 0;
  const auto live = r.hear(&voices);
  CHECK(voices > 0);
  CHECK(s.freezeState(0) == Freeze::Off);
  r.freeze(0);
  CHECK(s.freezeState(0) == Freeze::On);
  CHECK(fs::exists(s.paths().projectDir("Cold") / s.track(0).frozen.file));
  const auto frozen = r.hear(&voices);
  CHECK(voices == 0);
  CHECK(difference(live, frozen) < 2e-3);

  // The fader and effects are still there to move.
  s.setParam({0, kFader}, -60);
  r.settle();
  CHECK(s.freezeState(0) == Freeze::On);
  CHECK(difference(frozen, r.hear()) > .01);
  s.setParam({0, kFader}, 0);

  // Turning a knob of the instrument brings it back, and undoing that rests it again.
  s.setParam(engineParamRef(0, FmEngine::kBright), 20);
  r.settle();
  CHECK(s.freezeState(0) == Freeze::Changed);
  r.hear(&voices);
  CHECK(voices > 0);
  s.undo();
  r.settle();
  CHECK(s.freezeState(0) == Freeze::On);
  r.hear(&voices);
  CHECK(voices == 0);

  // So do its notes and the tempo; another track's notes don't.
  r.edit({{"ops", {{{"op", "steps"}, {"pattern", "01"}, {"track", 2}, {"mode", "replace"}, {"line", "C3"}}}}});
  CHECK(s.freezeState(0) == Freeze::On);
  r.edit({{"song", {{"bpm", 141}}}});
  CHECK(s.freezeState(0) == Freeze::Changed);
  s.undo();
  CHECK(s.freezeState(0) == Freeze::On);

  // Undo past the freeze, and forward again.
  s.setFrozen(0, {});
  s.tick();
  CHECK(s.freezeState(0) == Freeze::Off);
  s.undo();
  r.settle();
  CHECK(s.freezeState(0) == Freeze::On);
}

TEST_CASE("freeze: the recording is part of the project and follows its track") {
  Rig r;
  auto& s = r.session;
  r.freeze(1);
  std::string error;
  REQUIRE(s.save(error));
  REQUIRE(s.load("Cold", error));
  r.settle();
  CHECK(s.freezeState(1) == Freeze::On);
  // A copy of the project has its own.
  REQUIRE(s.saveAs("Colder", error));
  CHECK(fs::exists(s.paths().projectDir("Colder") / s.track(1).frozen.file));
  // Without the file the track plays live.
  fs::remove(s.paths().projectDir("Colder") / s.track(1).frozen.file);
  REQUIRE(s.load("Colder", error));
  r.settle();
  CHECK(s.freezeState(1) == Freeze::Missing);
  int voices = 0;
  r.hear(&voices);
  CHECK(voices > 0);
}

TEST_CASE("freeze: says why a track can't be frozen") {
  Rig r;
  auto& s = r.session;
  CHECK(s.freezeProblem(0).empty());
  CHECK(s.freezeProblem(4).find("no notes") != std::string::npos);
  CHECK_THROWS(planFreeze(s, 4));
  // An envelope on the fader follows notes a frozen track doesn't play.
  s.setModTarget(0, 0, ParamRef{0, kFader});
  s.setParam(routeRef(0, 0, kRouteSource), kSrcEnv1);
  s.setParam(routeRef(0, 0, kRouteDepth), 50);
  CHECK(s.freezeProblem(0).find("Fader") != std::string::npos);
}
