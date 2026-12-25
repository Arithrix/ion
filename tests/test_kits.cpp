#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "project/session.h"
#include "studio/kits.h"

namespace {
using namespace ion;
namespace fs = std::filesystem;
struct KitRig {
  fs::path root = fs::temp_directory_path() / ("ion-kits-" + std::to_string(std::random_device{}()));
  Config cfg;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session session{*module, Paths::under(root), cfg};
  KitRig() {
    fs::create_directories(root);
    session.newProject("Drums");
    run(5);
  }
  ~KitRig() { fs::remove_all(root); }
  double run(int times) {
    double sum = 0;
    std::array<float, 512> out{};
    for (int i = 0; i < times; ++i) {
      module->process(out.data(), 256);
      for (auto f : out) sum += double(f) * f;
    }
    session.tick();
    REQUIRE(std::isfinite(sum));
    return sum;
  }
};
}  // namespace

TEST_CASE("studio drum kits: concurrent construction, all pad names and one-shot levels") {
  std::vector<std::future<SampleLoader::Ptr>> jobs;
  for (int i = 0; i < 6; ++i) jobs.push_back(std::async(std::launch::async, [] { return drumSample({4, 13}); }));
  for (auto& j : jobs) CHECK(j.get() == drumSample({4, 13}));
  std::set<std::string> ids;
  REQUIRE(kitCatalog()["count"] == 6);
  for (int k = 0; k < 6; ++k) {
    auto kit = kDrumKits[k];
    CHECK(kitIndex(kit.id) == k);
    auto table = kitCatalog(kit.id)["kits"].at(0);
    REQUIRE(table["pads"].size() == 16);
    for (int i = 0; i < 16; ++i) {
      DrumKey key{k, i};
      auto id = drumId(key);
      CAPTURE(id);
      CHECK(drumKey(id) == key);
      CHECK(ids.insert(id).second);
      CHECK(table["pads"][i]["drum"] == id);
      CHECK(builtinDrum(drumReference(key)) == key);
      CHECK_FALSE(builtinDrum(id));
      CHECK_FALSE(builtinDrum(drumReference(key) + "xx"));
      auto sample = drumSample(key);
      REQUIRE(sample);
      std::string error;
      CHECK(SampleLoader::loadNow(sample->path, error) == sample);
      CHECK(error.empty());
      CHECK(sample->frames == std::llround(kSampleRate * drumSeconds(key)));
      REQUIRE(sample->frames >= 2048);
      CHECK(sample->seconds() < 4.);
      CHECK((sample->channels == 1 || sample->channels == 2));
      if (i == 0) CHECK(sample->channels == 1);
      CHECK(sample->peak >= .18f);
      CHECK(sample->peak <= .7f);
      CHECK(*std::max_element(sample->overview.begin(), sample->overview.end()) == sample->peak);
      CHECK(std::all_of(sample->data.begin(), sample->data.end(), [](float v) { return std::isfinite(v); }));
      for (int ch = 0; ch < sample->channels; ++ch) {
        const float* data = sample->channel(ch);
        for (int n = 0; n <= Sample::kGuard; ++n) {
          CHECK(data[-n] == 0);
          CHECK(data[sample->frames - 1 + n] == 0);
        }
      }
      double power = 0, start = 0, dc = 0, width = 0;
      double tail = 0, edge = 0;
      for (int64_t n = 0; n < sample->frames; ++n) {
        const double a = sample->channel(0)[n], b = sample->channel(sample->channels - 1)[n];
        const auto y = (a + b) * .5;
        power += y * y;
        dc += y;
        width += (a - b) * (a - b);
        if (n < 4800) start += y * y;
        if (n > sample->frames - 120) tail = std::max(tail, std::abs(y));
        if (n < 6) edge = std::max(edge, std::abs(y));
      }
      auto frames = static_cast<double>(sample->frames);
      if (std::getenv("ION_KIT_LEVELS"))
        std::printf("%-19s  %5.3fs  peak %5.2f  rms %6.2f  first %6.2f  width %5.3f  dc %8.6f  end %.5f  start %.4f\n",
                    id.c_str(), sample->seconds(), sample->peak, 10. * std::log10(power / frames),
                    10. * std::log10(start / 4800), width / power, dc / frames, tail, edge);
      CHECK(power / frames > .000006);
      CHECK(start / 4800 > .00002);
      CHECK(width < power * .5);
      CHECK(std::abs(dc) / frames < .001);
      CHECK(tail < .012);
    }
  }
  CHECK(ids.size() == 96);
  CHECK_THROWS(kitIndex("bad"));
  CHECK_THROWS(drumKey("arc"));
  CHECK_THROWS(drumReference({-1, 1}));
  CHECK_THROWS(drumSample({0, 16}));
}

TEST_CASE("studio drum kits: kit, keep keys, fill, sounds only and single-pad swap") {
  KitRig rig;
  auto& s = rig.session;
  auto ctrl = [](int i, int type) { return engineParamRef(1, DrumEngine::param(i, type)); };
  KitSelection arc;
  auto plan = planKit(s, 1, arc);
  CHECK(plan.assigned == 16);
  CHECK(plan.replacing == 0);
  for (int i = 0; i < 16; ++i) CHECK(plan.trigger(i) == 36 + i);
  s.applyKit(1, arc);
  s.commitEdit();
  REQUIRE(s.waitForSamples(10000));
  REQUIRE(s.track(1).engine == EngineType::Drum);
  CHECK(s.track(1).kit == "Arc");
  for (int i = 0; i < 16; ++i) {
    CHECK(s.padSample(1, i) == drumSample({0, i}));
    CHECK(s.padName(1, i) == drumName({0, i}));
    CHECK(s.param(ctrl(i, DrumEngine::kChoke)) == (hatGroup(i) ? 1 : 0));
  }
  s.setParam(ctrl(0, DrumEngine::kNote), 27);
  s.setParam(ctrl(0, DrumEngine::kTune), 4);
  s.setPadSample(1, 4, {});
  s.commitEdit();
  KitSelection dust{2, KitLoad::Fill};
  auto fill = planKit(s, 1, dust);
  CHECK(fill.assigned == 1);
  CHECK(fill.replacing == 0);
  s.applyKit(1, dust);
  s.commitEdit();
  CHECK(s.param(ctrl(0, DrumEngine::kNote)) == 27);
  CHECK(s.param(ctrl(0, DrumEngine::kTune)) == 4);
  CHECK(s.padName(1, 4) == "Dust Snap");
  CHECK(s.padName(1, 0) == "Arc Kick");
  CHECK(planKit(s, 1, dust).assigned == 0);
  dust.mode = KitLoad::One;
  dust.piece = 12;
  dust.pad = 0;
  s.applyKit(1, dust);
  s.commitEdit();
  CHECK(s.padName(1, 0) == "Dust Bell");
  CHECK(s.param(ctrl(0, DrumEngine::kTune)) == 4);
  CHECK(s.param(ctrl(0, DrumEngine::kNote)) == 27);
  s.undo();
  CHECK(s.padName(1, 0) == "Arc Kick");
  s.redo();
  CHECK(s.padName(1, 0) == "Dust Bell");
  s.applyKit(1, {1, KitLoad::Sounds});
  CHECK(s.padName(1, 0) == "Sub Kick");
  CHECK(s.param(ctrl(0, DrumEngine::kTune)) == 4);
  s.applyKit(1, {5, KitLoad::Kit});
  CHECK(s.param(ctrl(0, DrumEngine::kTune)) == 0);
  CHECK(s.param(ctrl(0, DrumEngine::kNote)) == 27);
  arc.resetKeys = true;
  s.applyKit(1, arc);
  CHECK(s.param(ctrl(0, DrumEngine::kNote)) == 36);
  CHECK_THROWS(s.applyKit(1, {6}));
  CHECK_THROWS(s.applyKit(1, {1, KitLoad::One, 16, 5}));
  std::string error;
  REQUIRE(s.saveKit(1, "Saved kit", error));
  REQUIRE(s.save(error));
  REQUIRE(s.collectSamples(error) == 0);
  s.newProject("Other");
  s.setEngine(0, EngineType::Drum);
  REQUIRE(s.loadKit(0, s.paths().kitFile("Saved kit"), error));
  REQUIRE(s.waitForSamples(10000));
  CHECK(s.padSample(0, 3) == drumSample({0, 3}));
  REQUIRE(s.load("Drums", error));
  REQUIRE(s.waitForSamples(10000));
  CHECK(s.padSample(1, 6) == drumSample({0, 6}));
  CHECK(s.track(1).kit == "Saved kit");
}

TEST_CASE("studio drum kits: independent audition holds its own samples without editing a strip") {
  KitRig rig;
  auto& s = rig.session;
  CHECK(rig.run(4) == 0);
  for (int k = 0; k < 6; ++k) {
    auto plan = planKit(s, 2, {k});
    for (int i = 0; i < 16; ++i) {
      CAPTURE(k);
      CAPTURE(i);
      s.auditionSound(previewKit(plan, i, 117));
      CHECK(rig.run(22) > .01);
      s.auditionSound(nullptr);
      rig.run(12);
    }
  }
  CHECK(s.track(2).engine == EngineType::None);
  CHECK_FALSE(s.dirty());
  s.auditionSound(previewKit(planKit(s, 2, {4})));
  rig.run(24);
  s.trackMidi(2, {0x90, 36, 115});
  CHECK(rig.run(32) > 1);
  s.trackMidi(2, {0x80, 36, 0});
  s.auditionSound(nullptr);
  rig.run(320);
  CHECK(rig.run(8) == 0);
}

TEST_CASE("studio drum kits: local audition hits preserve other tails and attacks and respect hat choke") {
  KitRig rig;
  auto plan = planKit(rig.session, 3, {1});
  SoundAudition preview;
  auto reference = previewKit(plan);
  const int track = plan.track;
  auto compare = [&](int blocks) {
    for (int block = 0; block < blocks; ++block) {
      std::array<float, kBlockSize> l{}, r{}, directL{}, directR{};
      preview.render(track, l.data(), r.data(), l.size());
      reference->synth->render(directL.data(), directR.data(), l.size());
      REQUIRE(l == directL);
      REQUIRE(r == directR);
    }
  };
  auto hit = [&](int pad, int target) {
    auto local = std::make_unique<SoundPreview>();
    local->track = target;
    local->strike[plan.trigger(pad)] = 97;
    preview.select(local.release());
    if (target == track) reference->synth->noteOn(static_cast<uint8_t>(plan.trigger(pad)), 97);
  };
  preview.select(previewKit(plan).release());
  std::array<uint8_t, 128> held{}, velocity{};
  held[36] = 1;
  velocity[36] = 110;
  preview.start(held, velocity, false, 0, 0);
  compare(1);      // A held synth key must not retrigger as a drum.
  hit(10, track);  // Open hat starts while the original is fading down.
  compare(2);
  hit(0, track);
  compare(12);
  hit(6, track);
  hit(3, track);
  hit(9, 1);  // Stale audition from a different strip is ignored.
  preview.reclaim();
  compare(37);
  preview.select(nullptr);
  std::array<float, kBlockSize> l{}, r{};
  for (std::size_t i = 0; i <= kSampleRate / 125 / kBlockSize; ++i) preview.render(track, l.data(), r.data(), l.size());
  CHECK_FALSE(preview.blending(track));
  preview.reclaim();
}
