#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <numbers>
#include <random>

#include "engine/fx/dynamics.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/mix.h"
#include "ui/app.h"

using namespace ion;
using json = nlohmann::json;
namespace {
using Block = std::array<float, kBlockSize>;
using Audio = std::array<float, 2 * kBlockSize>;

void nearDb(double a, double b, double tolerance = .01) {
  CAPTURE(a);
  CAPTURE(b);
  CHECK(std::abs(a - b) < tolerance);
}

// Offline measurements only. Discard the initial transient and integrate
// whole cycles at the calibration frequencies. Nothing goes to a device.
struct Response {
  double l = 0, r = 0, input = 0, probe = 0;
  double db() const { return 10 * std::log10(l / input); }
  double rightDb() const { return 10 * std::log10(r / input); }
  double tapDb() const { return 10 * std::log10(probe / input); }
};
Response measure(Effect& e, double hz, float amplitude = .25f, float balance = 1, int band = 0, float key = -1) {
  Block l{}, r{}, a{}, b{}, k{};
  EffectTap tap{band, a.data(), b.data()};
  e.reset();
  Response sum;
  for (int block = 0; block < 600; ++block) {
    for (int j = 0; j < 64; ++j) {
      float x = static_cast<float>(std::sin(2 * std::numbers::pi * hz * (block * 64 + j) / kSampleRate));
      l[j] = amplitude * x;
      r[j] = balance * l[j];
      k[j] = key * x;
      if (block >= 225) sum.input += l[j] * l[j];
    }
    e.processKeyed(l.data(), r.data(), 64, key < 0 ? nullptr : k.data(), key < 0 ? nullptr : k.data(), &tap);
    if (block >= 225)
      for (int j = 0; j < 64; ++j) {
        sum.l += l[j] * l[j];
        sum.r += r[j] * r[j];
        sum.probe += a[j] * a[j];
      }
  }
  return sum;
}
}  // namespace

TEST_CASE("studio dynamics: bell response is exact at its centre and shelves are reciprocal") {
  DynamicEq e;
  e.setParam(e.kFrequency, 2000);
  e.setParam(e.kRange, 0);
  e.setParam(e.kGain, 6);
  for (float q : {.3f, 1.f, 4.f, 16.f}) {
    e.setParam(e.kQ, q);
    nearDb(measure(e, 2000).db(), 6);
    nearDb(measure(e, 2000).tapDb(), 0);
  }
  CHECK(measure(e, 200).db() < .001);
  for (auto shape : {e.LowShelf, e.HighShelf}) {
    e.setParam(e.kShape, shape);
    nearDb(measure(e, 2000).db(), 3);
    nearDb(measure(e, 40).db(), shape == e.LowShelf ? 6 : 0);
    nearDb(measure(e, 20000).db(), shape == e.HighShelf ? 6 : 0);
    const auto rise = measure(e, 1200).db();
    e.setParam(e.kGain, -6);
    nearDb(measure(e, 1200).db(), -rise);
    e.setParam(e.kGain, 6);
  }
}

TEST_CASE("studio dynamics: linked target processing preserves the untouched channel or component") {
  DynamicEq e;
  e.setParam(e.kShape, e.Wide);
  e.setParam(e.kRange, 0);
  e.setParam(e.kGain, -12);
  e.setParam(e.kTarget, e.Mid);
  nearDb(measure(e, 8000, .1f, -1).db(), 0);
  nearDb(measure(e, 8000).db(), -12);
  e.setParam(e.kTarget, e.Side);
  nearDb(measure(e, 8000, .1f, -1).db(), -12);
  nearDb(measure(e, 8000).db(), 0);
  e.setParam(e.kTarget, e.Left);
  auto single = measure(e, 1000);
  nearDb(single.db(), -12);
  nearDb(single.rightDb(), 0);
  e.setParam(e.kTarget, e.Right);
  single = measure(e, 1000);
  nearDb(single.db(), 0);
  nearDb(single.rightDb(), -12);
  e.setParam(e.kMix, 0);
  single = measure(e, 1000);
  CHECK(single.input == single.l);
  CHECK(single.input == single.r);
}

TEST_CASE("studio dynamics: threshold, range, external key and both detector modes") {
  DynamicEq e;
  e.setParam(e.kFrequency, 4000);
  e.setParam(e.kQ, 4);
  e.setParam(e.kThreshold, -35);
  e.setParam(e.kRange, -6);
  e.setParam(e.kKey, 6);
  CHECK(e.keyTrack() == 5);
  for (int rms : {0, 1}) {
    e.setParam(e.kDetector, static_cast<float>(rms));
    nearDb(measure(e, 4000, .01f, 1, 0, 0).db(), 0);
    auto result = measure(e, 4000, .01f, 1, 0, .5f);
    nearDb(result.db(), -6);
    nearDb(result.rightDb(), -6);
    nearDb(e.activity().changes[0], -6);
    nearDb(e.reduction(), 6);
    nearDb(e.activity().levels[0], rms ? -9.03 : -6.02, .15);
    e.setParam(e.kRange, 4);
    nearDb(measure(e, 4000, .01f, 1, 0, .5f).db(), 4);
    CHECK(e.reduction() == 0);
    e.setParam(e.kRange, -6);
  }
  e.setParam(e.kShape, e.Wide);
  nearDb(measure(e, 200, .1f, 1, 0, .5f).db(), 0);
  nearDb(measure(e, 4000, .1f, 1, 0, .5f).db(), -6);
  e.reset();
  CHECK(e.activity().levels[0] == -120.f);
  CHECK(e.activity().changes[0] == 0.f);
}

TEST_CASE("studio dynamics: three bands recombine flat from 20 Hz to 20 kHz including both crossings") {
  Multiband m;
  m.setParam(m.kRange, 0);
  for (auto split : {std::array{40, 1000}, std::array{180, 3200}, std::array{750, 14000}}) {
    m.setParam(m.kLowCut, static_cast<float>(split[0]));
    m.setParam(m.kHighCut, static_cast<float>(split[1]));
    for (int hz : {20, 40, 100, split[0], 800, 1000, split[1], 16000, 20000, 22000}) {
      CAPTURE(hz);
      auto result = measure(m, hz, .25f, -1, 3);
      nearDb(result.db(), 0, .0002);
      nearDb(result.rightDb(), 0, .0002);
      CHECK(result.probe == 0);
    }
    nearDb(measure(m, split[0]).tapDb(), -6.0206, .005);
    nearDb(measure(m, split[1], .25f, 1, 2).tapDb(), -6.0206, .005);
  }
}

TEST_CASE("studio dynamics: three independent detectors and a phase-matched mix control") {
  Multiband m;
  m.setParam(m.kLowThreshold, -50);
  m.setParam(m.kMidThreshold, 0);
  m.setParam(m.kHighThreshold, 0);
  m.setParam(m.kRange, 9);
  m.setParam(m.kKey, 1);
  nearDb(measure(m, 30, .1f, 1, 0, 0).db(), 0, .01);
  auto compressed = measure(m, 30, .1f, 1, 0, .5f);
  nearDb(compressed.db(), -9, .05);
  auto action = m.activity();
  nearDb(action.changes[0], -9);
  CHECK(action.changes[1] == 0);
  CHECK(action.changes[2] == 0);
  m.setParam(m.kMix, .5f);
  nearDb(measure(m, 30, .1f, 1, 0, .5f).db(), 20 * std::log10(.5 + .5 * std::pow(10., -.45)), .05);
  m.setParam(m.kMix, 0);
  nearDb(measure(m, 30, .1f, 1, 0, .5f).db(), 0);
  m.setParam(m.kMix, 1);
  m.setParam(m.kHighGain, 6);
  nearDb(measure(m, 20000).db(), 6, .01);
}

TEST_CASE("studio dynamics: transient focus emphasizes the start and independently attenuates the sustained part") {
  Transient t;
  t.setParam(t.kAttack, 9);
  t.setParam(t.kSustain, -6);
  t.setParam(t.kTime, 12);
  t.reset();
  float onset = 0;
  Block l{}, r{};
  for (int block = 0; block < 400; ++block) {
    for (int i = 0; i < 64; ++i)
      l[i] = r[i] = .25f * std::sin(2.f * std::numbers::pi_v<float> * static_cast<float>(i) / 8.f);
    t.process(l.data(), r.data(), 64);
    if (block < 10) onset = std::max(t.activity().changes[0], onset);
    CHECK(l == r);
  }
  CHECK(onset > 7.0f);
  nearDb(t.activity().changes[0], -6, .03);
  t.setParam(t.kKey, 1);
  nearDb(measure(t, 1000, .25f, 1, 0, 0).db(), 0);
  t.setParam(t.kMix, 0);
  nearDb(measure(t, 1000).db(), 0);
  t.reset();
  CHECK(t.reduction() == 0);
}

namespace {
struct ConstantProbe : Engine {
  float value;
  explicit ConstantProbe(float v) : value(v) {}
  EngineType type() const override { return EngineType::Plaits; }
  void noteOn(uint8_t, uint8_t) override {}
  void noteOff(uint8_t) override {}
  void controlChange(uint8_t, uint8_t) override {}
  void pitchBend(int) override {}
  void allNotesOff() override {}
  void setParam(int, float) override {}
  void render(float* l, float* r, std::size_t frames) override {
    for (std::size_t i = 0; i < frames; ++i) l[i] += value, r[i] += value;
  }
  int voiceCount() const override { return 1; }
};
struct Rig {
  Config config;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("ion-dynamics-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m, Paths::under(root), config};
  Audio result{};
  Rig() { s.newProject("Processing"); }
  ~Rig() { std::filesystem::remove_all(root); }
  void drive(int track, float value) {
    Command c;
    c.type = Command::Type::SetEngine;
    c.track = static_cast<uint16_t>(track);
    c.engine = new ConstantProbe(value);
    REQUIRE(m->pushCommand(c));
  }
  void run(int blocks) {
    for (int i = 0; i < blocks; ++i) m->process(result.data(), kBlockSize);
    s.tick();
  }
  auto view(const std::vector<std::string>& keys, int width = 80) {
    return ui::snapshot(s, *m, ui::ScreenId::Fx, width, 24, false, false, 0, keys);
  }
};
}  // namespace
TEST_CASE("studio dynamics: sidechain can come before or after the destination and ignores its fader") {
  for (int which : {0, 1}) {
    Rig r;
    r.drive(which, .1f);
    r.drive(1 - which, .5f);
    const auto source = static_cast<uint8_t>(1 - which);
    r.s.setParam({source, kMute}, 1);
    r.s.setParam({source, kFader}, -40);
    auto set = [&](int param, float v) { r.s.setParam(insertParamRef(which, 0, param), v); };
    r.s.setInsert(which, 0, EffectType::DynamicEq);
    set(DynamicEq::kShape, DynamicEq::LowShelf);
    set(DynamicEq::kQ, .707f);
    set(DynamicEq::kThreshold, -20);
    set(DynamicEq::kRange, -6);
    set(DynamicEq::kKey, source + 1);
    r.run(260);
    nearDb(r.m->status().dynamics[which][0].read().levels[0], -6.0206, .15);
    nearDb(r.m->status().dynamics[which][0].read().changes[0], -6, .01);
    nearDb(r.m->status().reduction[which][0], 6);
    Audio stem{};
    r.m->copyStem(which, stem.data());
    nearDb(20 * std::log10(stem.back() / .1f), -6, .01);
    r.s.setParam(insertOnRef(which, 0), 0);
    r.run(6);
    CHECK(r.m->status().dynamics[which][0].read().changes[0] == 0);
    r.m->copyStem(which, stem.data());
    CHECK(stem.back() == doctest::Approx(.1f));
  }
}

TEST_CASE("studio dynamics: listening to the difference never changes a captured master") {
  Take t;
  t.synced = false;
  t.bars = 0;
  t.capacity = 4096;
  t.left.resize(4096);
  t.right.resize(4096);
  Rig r;
  r.drive(0, .1f);
  r.s.setInsert(0, 0, EffectType::Multiband);
  r.s.setParam(insertParamRef(0, 0, Multiband::kRange), 0);
  r.run(250);
  const auto baseline = r.result.back();
  REQUIRE(baseline > .001);
  auto& monitor = r.m->insertMonitor();
  monitor.select(0, 0, EffectType::Multiband, InsertFeed::Delta);
  r.run(4);
  CHECK(std::abs(r.result.back()) < 1.e-6f);
  Command begin;
  begin.type = Command::Type::Record;
  begin.take = &t;
  REQUIRE(r.m->pushCommand(begin));
  r.run(18);
  Command stop;
  stop.type = Command::Type::StopRecord;
  REQUIRE(r.m->pushCommand(stop));
  r.run(4);
  REQUIRE(t.state.load() == Take::State::Done);
  REQUIRE(t.frames.load() > 200);
  CHECK(t.left[200] == doctest::Approx(baseline));
  CHECK(t.right[200] == doctest::Approx(baseline));
  CHECK(r.result.back() == 0);
  monitor.select(0, 0, EffectType::Multiband, InsertFeed::Band1);
  r.run(3);
  CHECK(r.result.back() == doctest::Approx(.05f));
  monitor.clear();
  r.run(3);
  CHECK(r.result.back() == doctest::Approx(baseline));
}

TEST_CASE("studio dynamics: all new inserts support the saved parameter and automation contract") {
  Rig r;
  auto& s = r.s;
  const auto fx = std::array{EffectType::DynamicEq, EffectType::Multiband, EffectType::Transient};
  for (int i = 0; i < 3; ++i) {
    auto type = fx[i];
    CHECK(effectFromKey(effectKey(type)) == type);
    REQUIRE(effectParams(type).size() < kInsertStride);
    s.setInsert(kMasterScope, i, type);
  }
  auto dyn = insertParamRef(kMasterScope, 0, DynamicEq::kRange);
  auto mid = insertParamRef(kMasterScope, 1, Multiband::kMidGain);
  auto punch = insertParamRef(kMasterScope, 2, Transient::kAttack);
  const auto label = s.paramKey(dyn), midLabel = s.paramKey(mid), punchLabel = s.paramKey(punch);
  CHECK(label == "master.fx1.range");
  applyEdit(s, {{"params", {{label, -5}, {midLabel, 2.5}, {punchLabel, -3}}},
                {"ops", json::array({{{"op", "point"}, {"target", label}, {"row", 0}, {"value", -2}}})}});
  REQUIRE(s.song().lanes.size() == 1);
  CHECK(s.song().lanes.front().enabled);
  s.storeMix(captureMix(s, "Base"));
  s.commitEdit();
  std::string error;
  REQUIRE(s.saveAs("Slots", error));
  REQUIRE(s.load("Slots", error));
  for (int i = 0; i < 3; ++i) CHECK(s.insert(kMasterScope, i) == fx[i]);
  CHECK(s.param(dyn) == -5.f);
  CHECK(s.param(mid) == 2.5f);
  CHECK(s.param(punch) == -3.f);
  s.moveInsert(kMasterScope, 0, 1);
  s.commitEdit();
  CHECK(s.song().lanes.front().target == "master.fx2.range");
  CHECK(s.param(insertParamRef(kMasterScope, 1, DynamicEq::kRange)) == -5.f);
  s.undo();
  CHECK(s.paramKey(dyn) == label);
  CHECK(s.song().lanes.front().target == label);
}

TEST_CASE("studio dynamics: the FX page reaches the last row and monitor switches are transient") {
  Rig r;
  r.s.setInsert(0, 0, EffectType::Multiband);
  r.s.commitEdit();
  const auto before = r.s.toJson();
  auto frame = r.view({"Return", "End", "t"});
  CHECK(frame.find("Monitor · Low") != std::string::npos);
  CHECK(frame.find("▸ Output") != std::string::npos);
  CHECK(frame.find("20/20") != std::string::npos);
  frame = r.view({"Return", "End", "t", "t", "t", "t", "Escape"});
  CHECK(frame.find("Listening to the main mix") != std::string::npos);
  auto after = json::parse(r.s.toJson()), saved = json::parse(before);
  after.erase("saved_at");
  saved.erase("saved_at");
  CHECK(after == saved);
  r.view({"Return", "End", "/", "^U", "3", "Return"});
  CHECK(r.s.param(insertParamRef(0, 0, Multiband::kOutput)) == 3.f);
  r.view({"a", "Down", "Return"});
  CHECK(r.s.insert(0, 0) == EffectType::Transient);
  CHECK(r.view({"Return", "t", "S", "F"}).find("Monitor · Detector") == std::string::npos);
}
