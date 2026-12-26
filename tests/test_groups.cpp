#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/changes.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/controls.h"
#include "studio/groups.h"
#include "ui/app.h"

using namespace ion;
using nlohmann::json;
namespace {
constexpr uint16_t g1 = kFirstGroup, g2 = g1 + 1;
using Block = std::array<float, kBlockSize>;
using StereoBlock = std::array<float, 2 * kBlockSize>;

struct Calibration final : Engine {
  float level;
  explicit Calibration(float amount) : level(amount) {}
  EngineType type() const override { return EngineType::Plaits; }
  void noteOn(uint8_t, uint8_t) override {}
  void noteOff(uint8_t) override {}
  void controlChange(uint8_t, uint8_t) override {}
  void pitchBend(int) override {}
  void allNotesOff() override {}
  void setParam(int, float) override {}
  void render(float* left, float* right, std::size_t frames) override {
    for (std::size_t i = 0; i < frames; ++i) {
      left[i] += level;
      right[i] += .5f * level;
    }
  }
  int voiceCount() const override { return 1; }
};
struct RouterRig {
  Config config;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("ion-groups-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session session{*module, Paths::under(root), config};
  StereoBlock result{};
  std::string error;
  RouterRig() { session.newProject("Groups"); }
  ~RouterRig() { std::filesystem::remove_all(root); }
  void feed(int t, float level) {
    Command c;
    c.type = Command::Type::SetEngine;
    c.track = static_cast<uint16_t>(t);
    c.engine = new Calibration(level);
    REQUIRE(module->pushCommand(c));
  }
  void run(int count = 4) {
    for (int i = 0; i < count; ++i) module->process(result.data(), kBlockSize);
    session.tick();
  }
  StereoBlock stem(int scope, bool direct = false) const {
    StereoBlock out{};
    if (direct)
      module->copyMixStem(scope, out.data());
    else
      module->copyStem(scope, out.data());
    return out;
  }
  auto view(const std::vector<std::string>& keys, ui::ScreenId screen = ui::ScreenId::Mixer, int width = 80) {
    return ui::snapshot(session, *module, screen, width, 24, false, false, 0, keys);
  }
};
void approx(double actual, double expected, double tolerance = 1.e-6) {
  CAPTURE(actual);
  CAPTURE(expected);
  CHECK(std::abs(actual - expected) <= tolerance);
}
}  // namespace

TEST_CASE("studio groups: randomized transitions conserve each track at every sample") {
  GroupRouting router;
  GroupRouting::Controls controls{};
  std::minstd_rand random(21);
  Block l{}, r{}, sourceL{}, sourceR{}, directL{}, directR{};
  StereoBlock direct{};
  for (int block = 0; block < 1200; ++block) {
    if (block % 137 == 0) router.reset();
    // Alternately exercise exact binary inputs and arbitrary floats. A fused
    // multiply-add in the live sum can round once, versus twice for files.
    const float divisor = block % 2 ? 1000.f : 1024.f;
    const float tolerance = block % 2 ? 1.e-6f : 0.f;
    for (int t = 0; t < kNewTracks; ++t) controls[t][kOutput] = static_cast<float>(random() % (kGroupCount + 1));
    router.prepare(controls, kNewTracks);
    l.fill(0);
    r.fill(0);
    sourceL.fill(0);
    sourceR.fill(0);
    directL.fill(0);
    directR.fill(0);
    for (int t = 0; t < kNewTracks; ++t) {
      Block a{}, b{};
      for (std::size_t i = 0; i < kBlockSize; ++i) {
        a[i] = static_cast<float>(int(random() % 1000) - 500) / divisor;
        b[i] = static_cast<float>(int(random() % 1000) - 500) / divisor;
        sourceL[i] += a[i];
        sourceR[i] += b[i];
        direct[2 * i] = a[i];
        direct[2 * i + 1] = b[i];
      }
      router.sum(t, a.data(), b.data(), l.data(), r.data());
      router.directOnly(t, direct.data());
      for (std::size_t i = 0; i < kBlockSize; ++i) {
        directL[i] += direct[2 * i];
        directR[i] += direct[2 * i + 1];
      }
    }
    for (std::size_t i = 0; i < kBlockSize; ++i) {
      CHECK(std::abs(l[i] - directL[i]) <= tolerance);
      CHECK(std::abs(r[i] - directR[i]) <= tolerance);
      for (int g = 0; g < kGroupCount; ++g) {
        l[i] += router.input(g).left[i];
        r[i] += router.input(g).right[i];
      }
      CHECK(std::abs(l[i] - sourceL[i]) <= tolerance);
      CHECK(std::abs(r[i] - sourceR[i]) <= tolerance);
    }
  }
}

TEST_CASE("studio groups: member solo opens its path, group solo is a union and mute wins") {
  GroupRouting router;
  GroupRouting::Controls controls{};
  controls[0][kOutput] = controls[1][kOutput] = 1;
  controls[2][kOutput] = 2;
  controls[g1][kMute] = 1;
  router.prepare(controls, kNewTracks);
  CHECK(router.track(0).audible);
  CHECK_FALSE(router.track(0).sends);
  CHECK_FALSE(router.audible(0));
  CHECK(router.track(2).sends);
  controls[g1][kMute] = 0;
  controls[0][kSolo] = 1;
  router.prepare(controls, kNewTracks);
  CHECK(router.track(0).sends);
  CHECK(router.audible(0));
  CHECK_FALSE(router.track(1).audible);
  CHECK_FALSE(router.audible(1));
  controls[g2][kSolo] = 1;
  router.prepare(controls, kNewTracks);
  CHECK(router.audible(0));
  CHECK(router.audible(1));
  CHECK(router.track(2).audible);
  CHECK_FALSE(router.track(3).audible);
  controls[g1][kSolo] = 1;
  controls[0][kMute] = 1;
  router.prepare(controls, kNewTracks);
  CHECK_FALSE(router.track(0).audible);
  CHECK(router.track(1).audible);
  CHECK(router.track(2).sends);
  CHECK_FALSE(router.track(3).sends);
}

TEST_CASE("studio groups: actual strip signals, pan, solo, fader and sum-compatible stem taps") {
  RouterRig rig;
  auto& s = rig.session;
  rig.feed(0, .0625f);
  rig.feed(1, .125f);
  rig.feed(2, .03125f);
  rig.run();
  double master = rig.result[0];
  REQUIRE(master > 0);
  approx(master, .21875);
  s.setParam({0, kOutput}, 1);
  s.setParam({1, kOutput}, 1);
  rig.run(1);
  const auto track = rig.stem(0), direct = rig.stem(0, true), group = rig.stem(g1);
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    approx(track[2 * i], .0625);
    approx(group[2 * i] + direct[2 * i] + rig.stem(1, true)[2 * i], .1875);
    if (i) CHECK(direct[2 * i] < direct[2 * i - 2]);
  }
  rig.run();
  approx(rig.result[0], master);
  approx(rig.stem(0, true)[0], 0);
  approx(rig.stem(0)[0], .0625);
  approx(rig.stem(g1)[0], .1875);
  approx(rig.stem(g2)[0], 0);
  s.setParam({g1, kFader}, -6);
  rig.run();
  double half = std::pow(10., -.3);
  approx(rig.result[0], .1875 * half + .03125);
  CHECK(rig.module->status().groups[0].peakLeft.load() > 0);
  s.setParam({g1, kSolo}, 1);
  rig.run();
  approx(rig.result[0], .1875 * half);
  s.setParam({g1, kSolo}, 0);
  s.setParam({1, kSolo}, 1);
  rig.run();
  approx(rig.result[0], .125 * half);
  s.setParam({g1, kMute}, 1);
  rig.run();
  approx(rig.result[0], 0);
  s.setParam({g1, kMute}, 0);
  s.setParam({g1, kPan}, -1);
  rig.run();
  CHECK(rig.result[0] > 0.);
  CHECK(rig.result[1] == 0.f);
  s.setParam({g1, kPan}, 1);
  rig.run();
  CHECK(rig.result[1] > 0.);
  CHECK(rig.result[0] == 0.f);
}

TEST_CASE("studio groups: shared editor contracts, saved mixes and first insert are independent of returns") {
  RouterRig rig;
  auto& s = rig.session;
  const auto base = json::parse(s.toJson());
  auto edit = json::parse(R"({
     "tracks":[{"track":1,"output":"group1"},{"track":2,"output":"group1"}],
     "song":{"group_names":["Bus A","Bus B","Bus C",""]},
     "inserts":[{"scope":"group1","slot":1,"type":"compressor","on":true}],
     "params":{"group1.fx1.ratio":4,"group1.fader":-7,"group1.send.a":-18,"track3.output":2},
     "cc":[{"cc":78,"target":"group1.fader"}],
     "mixes":[{"action":"store","name":"Baseline"}]
  })");
  applyEdit(s, edit);
  CHECK(s.param({0, kOutput}) == 1);
  CHECK(s.param({1, kOutput}) == 1);
  CHECK(s.param({2, kOutput}) == 2);
  CHECK(s.song().groupNames[0] == "Bus A");
  CHECK(s.insert(g1, 0) == EffectType::Compressor);
  CHECK_FALSE(s.insertFixed(g1, 0));
  CHECK(s.insertFixed(kDelayScope, 0));
  CHECK(s.insertFixed(kReverbScope, 0));
  CHECK(s.param({g1, kFader}) == -7);
  CHECK(s.param({g1, kSendA}) == -18);
  CHECK(findControl(s, "group1.fader") == ParamRef{g1, kFader});
  CHECK(findControl(s, "group4.solo").has_value());
  CHECK(findControl(s, "group3.send.pre").has_value());
  CHECK_FALSE(findControl(s, "master.output"));
  CHECK_FALSE(findControl(s, "group1.output"));
  CHECK_FALSE(findControl(s, "reverb.output"));
  CHECK_FALSE(findControl(s, "group4.limit.ceiling"));
  CHECK_FALSE(findControl(s, "group5.fader"));
  auto info = describeSession(s);
  CHECK(info["tracks"][0]["output"] == "group1");
  CHECK(info["groups"][0]["name"] == "Bus A");
  CHECK(info["groups"][0]["tracks"] == json::array({1, 2}));
  auto project = json::parse(s.toJson());
  CHECK(project["groups"]["group1"]["mixer"]["fader"] == -7);
  CHECK(project["groups"]["group1"]["inserts"][0]["type"] == "compressor");
  CHECK(project["cc"][0]["target"] == "group1.fader");
  s.newProject("Clean");
  CHECK(s.insert(g1, 0) == EffectType::None);
  CHECK(s.param({g1, kFader}) == 0);
  REQUIRE(s.fromJson(project.dump(), rig.error));
  CHECK(s.insert(g1, 0) == EffectType::Compressor);
  CHECK(s.param({g1, kFader}) == -7);
  s.setParam({g1, kFader}, -15);
  s.setParam({0, kOutput}, 3);
  s.commitEdit();
  s.recallMix("Baseline");
  CHECK(s.param({g1, kFader}) == -7);
  CHECK(s.param({0, kOutput}) == 1);
  s.undo();
  CHECK(s.param({0, kOutput}) == 3);
  CHECK(s.param({g1, kFader}) == -15);
  for (auto text : {R"({"tracks":[{"track":1,"output":"delay"}]})", R"({"tracks":[{"track":1,"output":"group5"}]})",
                    R"({"params":{"group2.output":1}})", R"({"params":{"track2.output":1.4}})",
                    R"({"params":{"master.output":2}})", R"({"song":{"group_names":["bad"]}})"})
    CHECK_THROWS(applyEdit(s, json::parse(text)));
  std::vector<std::string> conflicts;
  auto a = base;
  a["song"]["group_names"][2] = "Solo";
  a["groups"]["group2"]["mixer"]["pan"] = .75;
  auto b = base;
  b["song"]["group_names"][0] = "Shared";
  b["groups"]["group2"]["mixer"]["fader"] = -9;
  auto merged = mergeProjects(base, a, b, conflicts);
  REQUIRE(conflicts.empty());
  CHECK(merged["groups"]["group2"]["mixer"]["pan"] == .75);
  CHECK(merged["groups"]["group2"]["mixer"]["fader"] == -9);
  CHECK(merged["song"]["group_names"][0] == "Shared");
  CHECK(merged["song"]["group_names"][2] == "Solo");
  b["groups"]["group2"]["mixer"]["pan"] = .25;
  mergeProjects(base, a, b, conflicts);
  CHECK_FALSE(conflicts.empty());
}

TEST_CASE("studio groups: older Studio files and snapshots receive a direct route and neutral groups") {
  RouterRig rig;
  auto& s = rig.session;
  s.storeMix(captureMix(s, "Old"));
  auto doc = json::parse(s.toJson());
  doc.erase("groups");
  doc["song"].erase("group_names");
  for (auto& track : doc["tracks"]) track["mixer"].erase("output");
  auto& params = doc["mixes"][0]["params"];
  for (auto it = params.begin(); it != params.end();) {
    if (it.key().starts_with("group") || it.key().ends_with(".output"))
      it = params.erase(it);
    else
      ++it;
  }
  REQUIRE(s.fromJson(doc.dump(), rig.error));
  CHECK(s.param({0, kOutput}) == 0);
  s.setParam({0, kOutput}, 4);
  s.setParam({g2, kWidth}, .25f);
  s.recallMix("Old");
  CHECK(s.param({g2, kWidth}) == 1);
  CHECK(s.param({0, kOutput}) == 0);
  auto current = json::parse(s.toJson());
  auto broken = current;
  broken["mixes"][0]["params"].erase("group2.width");
  CHECK_FALSE(s.fromJson(broken.dump(), rig.error));
  broken = current;
  broken["groups"]["group4"]["mixer"]["output"] = 2;
  CHECK_FALSE(s.fromJson(broken.dump(), rig.error));
  broken = current;
  broken["groups"]["group7"] = json::object();
  CHECK_FALSE(s.fromJson(broken.dump(), rig.error));
  broken = current;
  broken["groups"]["group3"]["mixer"]["fader"] = 22;
  CHECK_FALSE(s.fromJson(broken.dump(), rig.error));
}

TEST_CASE("studio groups: routing matrix batches checked strips and moves focus through FX and Bus") {
  RouterRig rig;
  auto& s = rig.session;
  rig.run();
  auto output = [&](int t) { return s.param({static_cast<uint16_t>(t), kOutput}); };
  const auto matrix = rig.view({"o", "x", "Down", "x", "Right", "Right", "Return"});
  CAPTURE(matrix);
  CHECK(matrix.find("Track outputs") != std::string::npos);
  CHECK(output(0) == 2);
  CHECK(output(1) == 2);
  CHECK(output(2) == 0);
  rig.view({"^Z"});
  CHECK(output(0) == 0);
  CHECK(output(1) == 0);
  rig.view({"^Y"});
  CHECK(output(0) == 2);
  CHECK(output(1) == 2);
  const auto desk = rig.view({"o", "n", "A", "u", "x", "Return", "g", "m", "s"});
  CHECK(s.song().groupNames[1] == "Aux");
  CHECK(desk.find("Aux") != std::string::npos);
  CHECK(s.param({g2, kMute}) == 1);
  CHECK(s.param({g2, kSolo}) == 1);
  CHECK(s.param({0, kMute}) == 0);
  const auto rack = rig.view({"g", "F", "a", "Return", "B", "Right", "M", "Down"});
  CAPTURE(rack);
  CHECK(s.insert(g2, 0) != EffectType::None);
  CHECK(s.param({g2, kTrim}) > 0);
  CHECK(s.param({g2, kFader}) < 0);
  CHECK(s.param({0, kFader}) == 0);
  rig.view({"g", "4", "Down"});
  CHECK(s.param({3, kFader}) < 0);
  CHECK(s.param({g1, kFader}) == 0);
  rig.view({"G", "Down", "a", "Return"}, ui::ScreenId::Fx);
  CHECK(s.insert(kDelayScope, 0) == EffectType::Delay);
  CHECK(s.insert(kDelayScope, 1) != EffectType::None);
  rig.view({"o", "*", "0", "Return"});
  for (int t = 0; t < kNewTracks; ++t) CHECK(output(t) == 0);
}

TEST_CASE("studio groups: routing matrix opens the chosen output for learn and automation") {
  RouterRig rig;
  auto screen = rig.view({"o", "7", "Right", "Return", "U"});
  CAPTURE(screen);
  CHECK(screen.find("Output") != std::string::npos);
  CHECK(rig.session.param({6, kOutput}) == 1);
  CHECK(rig.session.param({0, kOutput}) == 0);
  auto compact = rig.view({"g", "Down", "Right"}, ui::ScreenId::Mixer, 64);
  CHECK(rig.session.param({g2, kFader}) > 0);
  CHECK(compact.find("GROUPS") != std::string::npos);
  CHECK(rig.session.param({1, kFader}) == 0);
}
