#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "audio/wav.h"
#include "engine/fx/dynamics.h"
#include "project/changes.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/effect_preset.h"
#include "ui/app.h"

using namespace ion;
using nlohmann::json;
namespace {
struct MixRig {
  Config cfg;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("ion-mix-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m, Paths::under(root), cfg};
  std::string error;
  MixRig() { s.newProject("Mix"); }
  ~MixRig() { std::filesystem::remove_all(root); }
  float run(int blocks = 12) {
    float data[2 * kBlockSize]{};
    float peak = 0;
    for (int i = 0; i < blocks; ++i) {
      m->process(data, kBlockSize);
      if (i >= blocks / 2)
        for (float v : data) peak = std::max(peak, std::abs(v));
    }
    s.tick();
    return peak;
  }
  std::string view(std::vector<std::string> keys, ui::ScreenId id = ui::ScreenId::Master, int w = 80, int h = 24) {
    return ui::snapshot(s, *m, id, w, h, false, false, 0, keys);
  }
  void calibration() {
    // Sparse impulses let the test check gain inside steady-state blocks.
    std::filesystem::create_directories(root);
    wav::Audio input;
    input.samples.resize(96000);
    for (std::size_t i = 0; i < input.samples.size(); i += 128) input.samples[i] = input.samples[i + 1] = .1f;
    auto file = root / "calibration.wav";
    REQUIRE(wav::write(file, input, error));
    auto song = s.song();
    song.patterns[0].clips.push_back({file.string(), 0, 0, 16});
    REQUIRE(s.setSong(song, "Calibration", error));
    REQUIRE(s.waitForSamples());
    s.commitEdit();
  }
};
constexpr ParamRef level{0, kFader}, eq{0, kB1Freq}, pan{0, kPan};
json project(const Session& s) {
  auto data = json::parse(s.toJson());
  data.erase("saved_at");
  return data;
}
}  // namespace

TEST_CASE("studio mixes: snapshot all rack types, matching controls, layout moves and isolated undo") {
  MixRig r;
  auto& s = r.s;
  s.setEngine(0, EngineType::Chip);
  for (int i = 1; i < kEffectTypes; ++i) s.setInsert(i - 1, 0, static_cast<EffectType>(i));
  s.setParam(insertParamRef(0, 0, Compressor::kRatio), 6);
  s.setParam(level, -7.5f);
  s.setParam(eq, 800);
  s.setParam({kMasterScope, kLimitCeiling}, -1.5f);
  s.setParam({kDelayScope, kSendB}, -24);
  s.commitEdit();
  auto original = captureMix(s, "Desk");
  s.storeMix(original);
  s.commitEdit();
  REQUIRE(s.save(r.error));
  auto stored = project(s);
  CHECK(stored.at("mixes").size() == 1);
  CHECK_FALSE(stored["mixes"][0]["params"].contains("track1.chip.poly"));
  CHECK_FALSE(stored["mixes"][0]["params"].contains("delay.fx1.mix"));
  CHECK_FALSE(stored["mixes"][0]["params"].contains("master.pan"));
  CHECK_FALSE(stored["mixes"][0]["params"].contains("track1.lfo1.rate"));
  CHECK(readMixes(stored.at("mixes")) == s.mixes());
  CHECK(s.load("Mix", r.error));
  CHECK(s.savedMix("Desk") == original);
  s.moveInsert(0, 0, 1);
  s.commitEdit();
  CHECK(compareMix(s, s.savedMix("Desk")).skipped.empty());
  CHECK(compareMix(s, s.savedMix("Desk")).changes.empty());
  CHECK(s.savedMix("Desk").inserts[0][1] == EffectType::Compressor);
  s.undo();
  CHECK(s.savedMix("Desk") == original);
  s.setParam(level, -12);
  s.commitEdit();
  auto before = s.undoSteps();
  s.recallMix("Desk");
  s.commitEdit();
  CHECK(s.undoSteps() == before + 1);
  CHECK(s.param(level) == -7.5f);
  s.nudgeParam(level, 1, false);
  s.commitEdit();
  CHECK(s.undoSteps() == before + 2);
  s.undo();
  CHECK(s.param(level) == -7.5f);
  CHECK(s.undo().find("Desk") != std::string::npos);
  CHECK(s.param(level) == -12);
  s.redo();
  CHECK(s.param(level) == -7.5f);
  s.setInsert(0, 0, EffectType::Drive);
  s.setParam(level, -15);
  CHECK(compareMix(s, s.savedMix("Desk")).skipped == std::vector<std::string>{"track1.fx1"});
  CHECK_THROWS(s.recallMix("Desk"));
  CHECK(s.param(level) == -15);
  s.recallMix("Desk", {}, true);
  CHECK(s.param(level) == -7.5f);
  CHECK(s.insert(0, 0) == EffectType::Drive);
  CHECK(s.track(0).engine == EngineType::Chip);
}

TEST_CASE("studio mixes: scoped blends follow controls exactly and avoid sweeping discrete choices") {
  MixRig r;
  auto& s = r.s;
  auto mix = captureMix(s, "Alternative");
  patchMix(mix, {{"track1.eq.b1.freq", 1600},
                 {"track1.fader", -12},
                 {"track1.pan", -.8f},
                 {"track1.mute", 1},
                 {"track2.pan", .6f},
                 {"master.fader", -3}});
  s.storeMix(mix);
  s.recallMix("Alternative", {0, MixPart::Eq, .5f});
  CHECK(s.param(eq) == doctest::Approx(800));
  CHECK(s.param(level) == 0);
  CHECK(s.param(pan) == 0);
  s.recallMix("Alternative", {0, MixPart::Levels, .25f});
  CHECK(s.param(eq) == doctest::Approx(800));
  CHECK(s.param(pan) == doctest::Approx(-.2));
  CHECK(s.param({0, kMute}) == 0);
  CHECK(s.param({1, kPan}) == 0);
  CHECK(s.param({kMasterScope, kFader}) == 0);
  const auto& pi = *s.paramInfo(level);
  CHECK(toNormalized(pi, s.param(level)) == doctest::Approx(.75 * toNormalized(pi, 0) + .25 * toNormalized(pi, -12)));
  s.recallMix("Alternative", {0, MixPart::Levels, .5f});
  CHECK(s.param({0, kMute}) == 1);
  CHECK_THROWS(s.recallMix("Alternative", {2, MixPart::All, NAN}));
  for (const auto& info : mixerParams()) {
    for (int i = 0; i <= 100; ++i) {
      float partial = mixValue(info, info.min, info.max, static_cast<float>(i) * .01f);
      CHECK(partial >= info.min);
      CHECK(partial <= info.max);
      if (info.curve == Curve::Choice || info.curve == Curve::Toggle) CHECK(partial == (i < 50 ? info.min : info.max));
    }
  }
}

TEST_CASE("studio mixes: compare on the playing audio path, preserve controller edits and give automation priority") {
  MixRig r;
  auto& s = r.s;
  r.calibration();
  s.addMapping(0, 74, level);
  auto mix = captureMix(s, "Quiet");
  patchMix(mix, {{"track1.fader", -12}});
  s.storeMix(mix);
  s.commitEdit();
  REQUIRE(s.save(r.error));
  r.run();
  auto stable = project(s);
  const auto steps = s.undoSteps();
  s.play();
  const auto first = r.run(32);
  REQUIRE(first > .02f);
  s.previewMix("Quiet");
  const auto second = r.run(32);
  CHECK(second / first == doctest::Approx(faderGain(-12)).epsilon(.005));
  CHECK(s.param(level) == 0);
  CHECK(r.m->params().get(level) == 0);
  CHECK(s.previewingMix());
  CHECK_FALSE(s.dirty());
  CHECK(project(s) == stable);
  s.stopMixPreview();
  CHECK(r.run(32) / first == doctest::Approx(1).epsilon(.005));
  CHECK(s.undoSteps() == steps);
  s.previewMix("Quiet", {0, MixPart::Levels, .5f});
  CHECK(r.run(32) / first == doctest::Approx(faderGain(mixValue(*s.paramInfo(level), 0, -12, .5f))).epsilon(.005));
  s.previewMix("Quiet");
  s.sendMidi({0xb0, 74, 90});
  CHECK(r.run(32) / first == doctest::Approx(faderGain(-12)).epsilon(.005));
  float fromCc = fromNormalized(*s.paramInfo(level), 90.f / 127);
  CHECK(s.param(level) == doctest::Approx(fromCc));
  s.stopMixPreview();
  CHECK(r.run(32) / first == doctest::Approx(faderGain(fromCc)).epsilon(.005));
  CHECK(s.undoSteps() == steps);
  auto song = s.song();
  song.lanes = {{"track1.fader", {{0, -6}}}};
  REQUIRE(s.setSong(song, "Automation", r.error));
  s.commitEdit();
  s.previewMix("Quiet");
  r.run(2);  // republish the new timeline
  CHECK(r.run(32) / first == doctest::Approx(faderGain(-6)).epsilon(.005));
  auto diff = compareMix(s, s.savedMix("Quiet"));
  REQUIRE(diff.changes.size() == 1);
  CHECK(diff.changes[0].automated);
  song.lanes.clear();
  REQUIRE(s.setSong(song, "No automation", r.error));
  s.commitEdit();
  r.run(2);
  CHECK(r.run(32) / first == doctest::Approx(faderGain(-12)).epsilon(.005));
  s.undo();
  CHECK_FALSE(s.previewingMix());
}

TEST_CASE("studio mixes: valid agent variations stay independent, reject broken files before reset") {
  MixRig r;
  auto& s = r.s;
  applyEdit(s, json::parse(R"({"params":{"track1.fader":-9},"mixes":[
    {"action":"store","name":"Original"},{"action":"store","name":"Shade","params":{"track1.pan":-0.2}},
    {"action":"store","name":"Darker","from":"Shade","params":{"track1.fader":-15}}]})"));
  REQUIRE(s.mixes().size() == 3);
  CHECK(s.param(level) == -9);
  CHECK(s.param(pan) == 0);
  auto info = describeMixes(s, "Darker");
  CHECK(info[0]["changes"] == 2);
  CHECK(info[0]["diff"][0]["param"] == "track1.fader");
  applyEdit(s, json::parse(R"({"mixes":[{"action":"rename","name":"Darker","to":"Desk"},
     {"action":"recall","name":"Desk","scope":"track1","part":"levels"},{"action":"remove","name":"Shade"}]})"));
  REQUIRE(s.mixes().size() == 2);
  CHECK(s.param(level) == -15);
  CHECK(s.param(pan) == doctest::Approx(-.2));
  s.commitEdit();
  auto good = project(s);
  for (auto change :
       {R"({"action":"store","name":"Desk"})", R"({"action":"store","name":" "})",
        R"({"action":"recall","name":"Desk","amount":-0.1})", R"({"action":"recall","name":"Desk","part":"other"})",
        R"({"action":"store","name":"New","params":{"track1.fader":9}})",
        R"({"action":"store","name":"New","params":{"track1.lfo1.rate":3}})"}) {
    CHECK_THROWS(applyEdit(s, {{"mixes", json::array({json::parse(change)})}}));
    CHECK(project(s) == good);
  }
  for (int i = 0; i < 8; ++i) {
    auto bad = good;
    auto& item = bad["mixes"][0];
    if (i == 0) item["params"]["track1.fader"] = -200;
    if (i == 1) item["params"].erase("track1.fader");
    if (i == 2) item["params"]["master.fx1.unknown"] = 0;
    if (i == 3) item["inserts"]["master.fx1"] = "bad";
    if (i == 4) item["inserts"].erase("reverb.fx1");
    if (i == 5) item["name"] = "Desk";
    if (i == 6) item["name"] = "Bad\nName";
    if (i == 7) item["extra"] = true;
    CHECK_FALSE(s.fromJson(bad.dump(), r.error));
    CHECK(project(s) == good);
  }
  for (int i = 2; i < kMaxMixes; ++i) s.storeMix(captureMix(s, "Mix " + std::to_string(i)));
  CHECK_THROWS(s.storeMix(captureMix(s, "Extra")));
  CHECK(s.mixes().size() == 16);
  s.newProject("Empty");
  CHECK(s.mixes().empty());
}

TEST_CASE("studio mixes: merge independent saved balances but keep competing versions of one name atomic") {
  MixRig r;
  auto& s = r.s;
  const auto base = project(s);
  s.storeMix(captureMix(s, "One"));
  const auto a = project(s);
  s.renameMix("One", "Two");
  const auto b = project(s);
  std::vector<std::string> conflicts;
  auto both = mergeProjects(base, a, b, conflicts);
  CHECK(conflicts.empty());
  CHECK(both["mixes"].size() == 2);
  CHECK(summarizeProject(base, both).size() == 2);
  auto x = both, y = both;
  x["mixes"][0]["params"]["track1.fader"] = -9;
  y["mixes"][0]["params"]["track2.fader"] = -12;
  mergeProjects(both, x, y, conflicts);
  REQUIRE(conflicts.size() == 1);
  CHECK(conflicts.front() == "mixes[One]");
  CHECK(summarizeProject(both, y).size() == 1);
}

TEST_CASE("studio mixes: a large offline batch drains controls without running the transport") {
  MixRig r;
  r.s.setBackground(true);
  r.s.storeMix(captureMix(r.s, "Base"));
  auto alt = captureMix(r.s, "Alt");
  for (uint8_t t = 0; t < kTrackCount; ++t) {
    for (int i = 0; i < kMixerParamCount; ++i) {
      const ParamRef ref{t, static_cast<uint16_t>(i)};
      if (const auto* info = r.s.paramInfo(ref)) alt.params[t][i] = info->def == info->max ? info->min : info->max;
    }
  }
  r.s.storeMix(alt);
  json edit = {{"mixes", json::array()}};
  for (int i = 0; i < 63; ++i) edit["mixes"].push_back({{"action", "recall"}, {"name", i % 2 ? "Base" : "Alt"}});
  applyEdit(r.s, edit);
  CHECK(r.s.param(level) == 6);
  r.m->drainCommands();
  CHECK(r.m->caughtUp());
  CHECK(r.m->params().get(level) == 6);
  CHECK_FALSE(r.m->transport().playing.load());
  CHECK(r.m->status().callbackFrames.load() == 0);
  CHECK(r.s.takeMessage().find("lost") == std::string::npos);
}

TEST_CASE("studio mixes: both entry points handle blank and named saves, compare, recall and confirmation") {
  MixRig r;
  auto& s = r.s;
  CHECK(r.view({"V"}).find("No saved mixes") != std::string::npos);
  r.view({"V", "n", "Return", "Escape"});
  REQUIRE(s.mixes().size() == 1);
  CHECK(s.mixes().front().name == "Mix 1");
  r.view({"V", "r", "Soft", "Return", "Escape"}, ui::ScreenId::Mixer);
  CHECK(s.mixes().front().name == "Soft");
  s.setParam(level, -18);
  s.setParam({1, kFader}, -12);
  s.commitEdit();
  auto preview = r.view({"V", " ", "1", "f", "ShiftLeft"});
  CHECK(preview.find("80%") != std::string::npos);
  CHECK(preview.find("track1.fader") != std::string::npos);
  CHECK(preview.find("track2.fader") == std::string::npos);
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param(level) == -18);
  r.view({"V", " ", "1", "f", "Return", "Escape"});
  CHECK(s.param(level) == 0);
  CHECK(s.param({1, kFader}) == -12);
  s.undo();
  CHECK(s.param(level) == -18);
  r.view({"V", "u", "NO", "Return"});
  CHECK(s.savedMix("Soft").params[0][kFader] == 0);
  r.view({"V", "u", "YES", "Return"});
  CHECK(s.savedMix("Soft").params[0][kFader] == -18);
  r.view({"V", "x", "YES", "Return"});
  CHECK(s.mixes().empty());
  s.undo();
  CHECK(s.savedMix("Soft").params[0][kFader] == -18);
}

TEST_CASE("studio mixes: mouse blend, list wheel and audition do not commit until applied") {
  MixRig r;
  auto& s = r.s;
  s.storeMix(captureMix(s, "Original"));
  s.setParam(pan, .5f);
  s.storeMix(captureMix(s, "Right"));
  s.setParam(pan, -.5f);
  s.commitEdit();
  const auto view = r.view({"V", "wheeldown:7,4", "drag:51,20,62,20", "b"});
  CHECK(view.find("Hearing B") != std::string::npos);
  CHECK(view.find("Compare · Right") != std::string::npos);
  CHECK(view.find("50%") != std::string::npos);
  CHECK(s.param(pan) == -.5f);
  r.view({"V", "dclick:7,5", "drag:51,20,62,20", "Return"});
  CHECK(s.param(pan) == doctest::Approx(0));
  s.undo();
  CHECK(s.param(pan) == -.5f);
}

TEST_CASE("studio effect presets: all factories and local settings use complete validated controls") {
  MixRig r;
  auto& s = r.s;
  int total = 0;
  for (int i = 1; i < kEffectTypes; ++i) {
    const auto type = static_cast<EffectType>(i);
    s.setInsert(0, 0, type);
    const auto bank = factoryEffects(type);
    const auto catalog = effectCatalog(type);
    CHECK(catalog.size() == bank.size());
    REQUIRE(bank.size() >= 4);
    for (const auto& p : bank) {
      CAPTURE(p.id);
      ++total;
      CHECK(&p == &factoryEffect(type, p.id));
      CHECK(p.values.size() == effectParams(type).size());
      CHECK(!catalog.at(p.id).at("params").contains("key"));
      s.recallEffectPreset(0, 0, p);
      CHECK(effectDifferences(s, 0, 0, p).empty());
      saveEffectPreset(s, 0, 0, p.name);
      CHECK_THROWS(saveEffectPreset(s, 0, 0, p.name));
      r.m->drainCommands();
    }
    int skipped = 0;
    auto locals = localEffects(s.paths(), type, skipped);
    CHECK(skipped == 0);
    CHECK(locals.size() == bank.size());
    for (const auto& p : locals) {
      auto it = std::find_if(bank.begin(), bank.end(), [&](auto& orig) { return orig.name == p.name; });
      REQUIRE(it != bank.end());
      CHECK(p.id.empty());
      CHECK(p.values == it->values);
    }
  }
  CHECK(total == 37);
  CHECK_THROWS(factoryEffects(EffectType::None));
  CHECK_THROWS(factoryEffect(EffectType::Transient, "de_ess"));
  CHECK_THROWS(saveEffectPreset(s, 0, 0, "../outside"));
  CHECK_THROWS(saveEffectPreset(s, 0, 2, "Empty"));
}

TEST_CASE("studio effect presets: stream comparison, automation, undo and fixed sends") {
  MixRig r;
  auto& s = r.s;
  r.calibration();
  s.setInsert(0, 0, EffectType::DynamicEq);
  const auto gain = insertParamRef(0, 0, DynamicEq::kGain);
  const auto key = insertParamRef(0, 0, DynamicEq::kKey);
  const auto shape = insertParamRef(0, 0, DynamicEq::kShape);
  s.setParam(shape, DynamicEq::Wide);
  s.setParam(gain, -6);
  s.setParam(key, 4);
  s.commitEdit();
  REQUIRE(s.save(r.error));
  const auto before = project(s);
  const auto& clear = factoryEffect(EffectType::DynamicEq, "default");
  r.run();
  s.play();
  const auto first = r.run(64);
  REQUIRE(first > .005f);
  s.previewEffectPreset(0, 0, clear);
  CHECK(r.run(64) / first == doctest::Approx(1.99526).epsilon(.01));
  CHECK(s.previewingMix());
  CHECK_FALSE(s.dirty());
  CHECK(project(s) == before);
  CHECK(r.m->params().get(key) == 4);
  s.stopMixPreview();
  CHECK(r.run(64) / first == doctest::Approx(1.).epsilon(.01));
  auto song = s.song();
  song.lanes = {{"track1.fx1.gain", {{0, -3}}}};
  REQUIRE(s.setSong(song, "Automation", r.error));
  s.commitEdit();
  const auto changes = effectDifferences(s, 0, 0, clear, .5f);
  REQUIRE(changes.size() == 2);
  CHECK(changes.back().automated);
  s.previewEffectPreset(0, 0, clear, .25f);
  r.run(2);
  CHECK(r.run(64) / first == doctest::Approx(1.41254).epsilon(.01));
  auto check = project(s);
  int steps = s.undoSteps();
  s.recallEffectPreset(0, 0, clear, .25f);
  s.commitEdit();
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param(key) == 4);
  CHECK(s.param(gain) == -4.5f);
  CHECK(s.param(shape) == DynamicEq::Wide);
  CHECK(s.undoSteps() == steps + 1);
  s.undo();
  CHECK(project(s) == check);
  const auto wet = insertParamRef(kDelayScope, 0, Delay::kMix);
  const auto dry = s.param(wet);
  s.recallEffectPreset(kDelayScope, 0, factoryEffect(EffectType::Delay, "slap"));
  CHECK(s.param(wet) == dry);
  CHECK(s.param(insertParamRef(kDelayScope, 0, Delay::kTime)) == 94);
}

TEST_CASE("studio effect presets: browser searches, stores, blends and releases comparison on exit") {
  MixRig r;
  auto& s = r.s;
  s.setInsert(0, 0, EffectType::DynamicEq);
  auto frequency = insertParamRef(0, 0, DynamicEq::kFrequency);
  s.setParam(frequency, 170);
  s.commitEdit();
  auto view = [&](std::vector<std::string> keys, int width = 80) { return r.view(keys, ui::ScreenId::Fx, width); };
  view({"n", "Mine", "Return"});
  CHECK(view({"h", "Tab"}).find("Mine") != std::string::npos);
  CHECK(view({"h", "/", "de-ess", "Return", " ", "ShiftLeft"}, 60).find("80%") != std::string::npos);
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param(frequency) == 170);
  view({"h", "Down", "b", "Return"});
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param(frequency) == 6200);
  s.undo();
  CHECK(s.param(frequency) == 170);
  s.redo();
  CHECK(s.param(frequency) == 6200);
  view({"h", "Tab", "Return"});
  CHECK(s.param(frequency) == 170);
  view({"h", "Down", "b", "M"});
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param(frequency) == 170);
  view({"h", "Down", "b", "Escape"});
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param(frequency) == 170);
}

TEST_CASE("studio effect presets: malformed settings and directories are excluded without partial application") {
  MixRig r;
  auto& s = r.s;
  namespace fs = std::filesystem;
  s.setInsert(0, 0, EffectType::Transient);
  saveEffectPreset(s, 0, 0, "Original");
  const auto path = s.paths().presetsDir / "effects" / "transient";
  const auto source = path / "Original.json";
  std::string valid;
  REQUIRE(readFile(source, valid));
  auto populate = [&](const std::string& name, const std::string& content) {
    REQUIRE(writeFileAtomic(path / (name + ".json"), content, r.error));
  };
  populate("Bad", "{");
  populate("Large", std::string(26000, ' ') + valid);
  populate("Empty", "{}");
  auto state = json::parse(valid);
  auto copy = state;
  copy["params"]["attack"] = 90;
  populate("Range", copy.dump());
  copy = state;
  copy["params"]["target"] = .5;
  populate("Choice", copy.dump());
  copy = state;
  copy["params"]["key"] = 2;
  populate("Key", copy.dump());
  copy = state;
  copy["params"]["mix"] = true;
  populate("Bool", copy.dump());
  copy = state;
  copy["params"].erase("attack");
  populate("Missing", copy.dump());
  copy = state;
  copy["type"] = "delay";
  populate("Wrong", copy.dump());
  fs::create_directory(path / "Folder.json");
  fs::create_symlink(source, path / "Link.json");
  int skipped = 0;
  auto bank = localEffects(s.paths(), EffectType::Transient, skipped);
  REQUIRE(bank.size() == 1);
  CHECK(skipped == 11);
  CHECK(bank.front().name == "Original");
  const auto before = project(s);
  auto invalid = bank.front();
  invalid.values.front() = -1;
  invalid.values.back() = 12345;
  CHECK_THROWS(s.recallEffectPreset(0, 0, invalid));
  CHECK_THROWS(s.previewEffectPreset(0, 0, invalid));
  CHECK_FALSE(s.previewingMix());
  CHECK(project(s) == before);
  CHECK_THROWS(s.recallEffectPreset(0, 1, bank.front()));
}

TEST_CASE("studio effect presets: agent override order and bypass, routing and fixed return safety") {
  MixRig r;
  auto& s = r.s;
  const auto key = insertParamRef(0, 0, DynamicEq::kKey);
  const auto freq = insertParamRef(0, 0, DynamicEq::kFrequency);
  const auto shape = insertParamRef(0, 0, DynamicEq::kShape);
  s.setInsert(0, 0, EffectType::DynamicEq);
  s.setParam(key, 5);
  s.setParam(insertOnRef(0, 0), 0);
  auto edit = json::parse(R"({"inserts":[{"scope":"track1","slot":1,"type":"dynamic_eq","preset":"de_ess","amount":0.6},
                  {"scope":"delay","slot":1,"type":"delay","preset":"slap"}],
                  "params":{"track1.fx1.frequency":5300}})");
  applyEdit(s, edit);
  CHECK(s.param(key) == 5);
  CHECK(s.param(freq) == 5300);
  CHECK(s.param(shape) == DynamicEq::HighShelf);
  CHECK(s.param(insertOnRef(0, 0)) == 0);
  CHECK(s.param(insertParamRef(kDelayScope, 0, Delay::kTime)) == 94);
  for (const auto& bad : {R"({"scope":"delay","slot":1,"type":"delay","preset":"slap","on":false})",
                          R"({"scope":"delay","slot":1,"type":"dynamic_eq","preset":"de_ess"})",
                          R"({"scope":"track1","slot":1,"type":"dynamic_eq","preset":"Mine"})",
                          R"({"scope":"track1","slot":1,"type":"transient","preset":"de_ess"})",
                          R"({"scope":"track1","slot":1,"type":"transient","amount":0.2})",
                          R"({"scope":"track1","slot":1,"type":"transient","preset":"round","amount":false})",
                          R"({"scope":"track1","slot":1,"type":"transient","preset":"round","amount":1.01})"})
    CHECK_THROWS(applyEdit(s, {{"inserts", json::array({json::parse(bad)})}}));
}
