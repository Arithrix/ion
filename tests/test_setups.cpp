#include <doctest.h>

#include <cmath>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/kits.h"
#include "studio/setup.h"
#include "studio/sounds.h"

namespace {
using namespace ion;
using nlohmann::json;
namespace fs = std::filesystem;
struct SetupRig {
  fs::path root = fs::temp_directory_path() / ("ion-setup-" + std::to_string(std::random_device{}()));
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  SetupRig() {
    fs::create_directories(root);
    s.newProject("New");
    process(5);
  }
  ~SetupRig() { fs::remove_all(root); }
  double process(int blocks) {
    double sum = 0;
    for (int i = 0; i < blocks; ++i) {
      std::array<float, 512> data{};
      module->process(data.data(), 256);
      for (float v : data) sum += v * static_cast<double>(v);
    }
    REQUIRE(std::isfinite(sum));
    s.tick();
    return sum;
  }
};
}  // namespace

TEST_CASE("studio setups: the complete catalog loads playable devices, round trips and undoes as one edit") {
  auto catalog = setupCatalog();
  std::set<std::string> patches, kits;
  REQUIRE(catalog["setups"].size() == 6);
  for (auto& item : catalog["setups"]) {
    SetupRig rig;
    auto& s = rig.s;
    const auto id = item.at("id").get<std::string>();
    const int base = setupIndex(id);
    CAPTURE(id);
    auto detail = setupCatalog(id).at("setups").at(0);
    REQUIRE(detail.at("parts").size() == 8);
    applyEdit(s, item.at("edit"));
    REQUIRE(s.waitForSamples(10000));
    rig.process(10);
    CHECK(s.undoSteps() == 1);
    for (int t = 0; t < kTrackCount; ++t) {
      auto& part = detail.at("parts").at(t);
      CAPTURE(t);
      CHECK(s.song().names[t] == setupRole(t).name);
      CHECK(s.track(t).channel == t);
      CHECK(s.param({static_cast<uint8_t>(t), kFader}) == setupRole(t).level);
      CHECK(part.at("engine") == engineKey(s.track(t).engine));
      if (auto sound = setupSound(base, t)) {
        CHECK(sameSound(s, t, *sound));
        CHECK(part.at("sound") == sound->id);
        CHECK(sound->voices() == part.at("voices").get<int>());
        if (t == 0 || t == 3) CHECK(sound->voices() >= 8);
        CHECK(patches.insert(sound->id).second);
      } else {
        CHECK(s.track(t).engine == EngineType::Drum);
        CHECK(kits.insert(part.at("kit").get<std::string>()).second);
        CHECK(s.padStatus(t, 0) == Session::PadStatus::Ready);
      }
    }
    for (int t = 0; t < kTrackCount; ++t) s.trackMidi(t, {0x90, static_cast<uint8_t>(setupRole(t).auditionNote), 95});
    CHECK(rig.process(85) > .01);
    s.panic();
    rig.process(10);
    CHECK(s.song().patterns.front().notes.empty());
    CHECK_FALSE(s.song().harmony.draft.size());
    CHECK(s.undo().find("Studio setup") != std::string::npos);
    rig.process(3);
    for (int t = 0; t < kTrackCount; ++t) {
      CHECK(s.track(t).engine == EngineType::None);
      CHECK(s.song().names[t].empty());
      CHECK(s.param({static_cast<uint8_t>(t), kFader}) == 0);
    }
    CHECK_FALSE(s.canUndo());
    s.redo();
    rig.process(5);
    std::string error;
    REQUIRE(s.save(error));
    auto saved = s.song();
    s.newProject("Another");
    REQUIRE(s.load("New", error));
    REQUIRE(s.waitForSamples(10000));
    rig.process(3);
    CHECK(s.song() == saved);
    CHECK(sameSound(s, 0, *setupSound(base, 0)));
    CHECK(s.padName(kSetupDrums, 0) == drumName({setupKit(base), 0}));
    CHECK_THROWS(s.applySetup({}));
  }
  CHECK(kits.size() == 6);
  CHECK(patches.size() == 42);
}

TEST_CASE("studio setups: protect hardware, clips, occupied instruments and custom controls") {
  SetupRig rig;
  auto& s = rig.s;
  s.setEngine(6, EngineType::Acid);
  auto song = s.song();
  song.bpm = 143.5;
  song.midiOut.tracks[2].channel = 2;
  song.names[0] = "Piano";
  song.patterns.front().clips.emplace_back().file = "missing.wav";
  song.patterns.front().clips.back().track = 1;
  song.clips.emplace_back().file = "missing.wav";
  song.clips.back().track = 5;
  song.harmony.draft.emplace_back().quality = "ninth";
  std::string error;
  REQUIRE(s.setSong(song, "Existing", error));
  s.setChannel(0, 12);
  s.setParam({0, kFader}, -2);
  s.setParam({0, kSendB}, -96);
  s.setParam({3, kPan}, -.5f);
  s.setParam({7, kSendB}, -17);
  s.commitEdit();
  auto state = setupOccupancy(s);
  CHECK(state[0] == Occupied::Free);
  CHECK(state[1] == Occupied::Audio);
  CHECK(state[2] == Occupied::Output);
  CHECK(state[5] == Occupied::Audio);
  CHECK(state[6] == Occupied::Instrument);
  auto before = s.song();
  CHECK_THROWS(s.applySetup(readSetup({{"id", "loft"}, {"tracks", {1, 2, 3}}})));
  CHECK_THROWS(s.applySetup(readSetup({{"id", "loft"}, {"variants", {{"6", "prism"}}}})));
  CHECK(s.song() == before);
  CHECK(s.track(0).engine == EngineType::None);
  const auto choice = readSetup({{"id", "pixel"}, {"variants", {{"1", "loft"}}}});
  CHECK(s.applySetup(choice) == 4);
  CHECK(sameSound(s, 0, *setupSound(0, 0)));
  CHECK(s.track(0).channel == 12);
  CHECK(s.song().names[0] == "Piano");
  CHECK(s.song().bpm == 143.5);
  CHECK(s.song().harmony == before.harmony);
  CHECK(s.song().patterns == before.patterns);
  CHECK(s.song().clips == before.clips);
  CHECK(s.song().midiOut == before.midiOut);
  CHECK(s.track(1).engine == EngineType::None);
  CHECK(s.track(2).engine == EngineType::None);
  CHECK(s.track(5).engine == EngineType::None);
  CHECK(s.track(6).engine == EngineType::Acid);
  CHECK(s.param({0, kFader}) == -2);
  CHECK(s.param({0, kSendB}) == setupRole(0).reverb);
  CHECK(s.param({3, kPan}) == -.5f);
  CHECK(s.param({7, kSendB}) == -17);
  s.undo();
  CHECK(s.song() == before);
  CHECK(s.param({0, kSendB}) == -96);
}

TEST_CASE("studio setups: hearing a trial patch and balance leaves the project unchanged") {
  SetupRig rig;
  auto& s = rig.s;
  auto choice = readSetup({{"id", "tape"}, {"tracks", {1, 3}}, {"variants", {{"3", "pulse"}}}});
  auto data = s.song();
  s.previewSetupBalance(0, choice);
  std::array<int, 1> note{60};
  s.auditionSound(prepareSound(*setupSound(choice.source(0), 0), 0, note));
  CHECK(rig.process(48) > .01);
  CHECK(s.previewingMix());
  CHECK(s.param({0, kFader}) == 0);
  CHECK(s.track(0).engine == EngineType::None);
  choice.balance = false;
  s.previewSetupBalance(0, choice);
  s.auditionSound(nullptr);
  rig.process(12);
  CHECK_FALSE(s.previewingMix());
  CHECK_FALSE(s.dirty());
  CHECK(s.song() == data);
  CHECK(s.undoSteps() == 0);
  CHECK(s.applySetup(choice) == 2);
  CHECK(s.param({0, kFader}) == 0);
  CHECK(s.param({2, kSendB}) == kFaderMinDb);
  CHECK(s.track(1).engine == EngineType::None);
  CHECK(s.padName(2, 0) == "Sub Kick");
  CHECK_THROWS(s.previewSetupBalance(2, choice));
}
