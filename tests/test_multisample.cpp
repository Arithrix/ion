// Instruments sampled note by note.
#include <doctest.h>
#include <unistd.h>

#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <numbers>

#include "audio/wav.h"
#include "engine/sampler/sampler_engine.h"
#include "library/multisample.h"
#include "project/session.h"
#include "studio/agent.h"

using namespace ion;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
struct Desk {
  fs::path root = fs::temp_directory_path() / ("ion-multi-" + std::to_string(::getpid()));
  Paths paths = Paths::under(root);
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, paths, config};
  Desk() {
    s.setBackground(true);
    s.newProject("Multi");
  }
  ~Desk() { fs::remove_all(root); }
  void tone(const std::string& name, int note) {
    wav::Audio a;
    a.channels = 1;
    a.sampleRate = 48000;
    const double hz = 440 * std::pow(2, (note - 69) / 12.0);
    for (int i = 0; i < 36000; ++i) a.samples.push_back(0.4f * static_cast<float>(std::sin(2 * std::numbers::pi * hz * i / 48000)));
    fs::create_directories(root / "pad");
    std::string error;
    REQUIRE(wav::write(root / "pad" / name, a, error));
  }
};
Sample flat(float level, int frames = 48000) {
  Sample s;
  s.frames = frames;
  s.data.assign(static_cast<std::size_t>(frames + 2 * Sample::kGuard), 0);
  for (int i = 0; i < frames; ++i) s.data[static_cast<std::size_t>(Sample::kGuard + i)] = level;
  return s;
}
}  // namespace

TEST_CASE("multisample: notes in file names") {
  const auto at = [](const char* stem) {
    const auto n = noteInName(stem);
    return n ? n->name + "|" + std::to_string(n->pitch) + "|" + std::to_string(n->take) : std::string();
  };
  CHECK(at("filterpad_C3") == "filterpad|60|0");
  CHECK(at("alphasub_F#1") == "alphasub|42|0");
  CHECK(at("alphasub_A#2_02") == "alphasub|58|2");
  CHECK(at("Soft Keys Bb2") == "Soft Keys|58|0");
  CHECK(at("bass-C-1") == "bass|12|0");
  CHECK(at("C4") == "|72|0");
  CHECK(at("kick2") == "");
  CHECK(at("KIC2") == "");
  CHECK(at("polyvoxvib_A") == "");
  CHECK(at("loop_120") == "");
}

TEST_CASE("multisample: every key plays the nearest note") {
  SamplerEngine e;
  const Sample low = flat(0.1f), mid = flat(0.2f), high = flat(0.4f);
  const Sample* all[] = {&low, &mid, &high};
  for (int i = 0; i < 3; ++i) {
    e.setZoneRoot(i, 48 + 12 * i);
    e.setSample(i, all[i]);
  }
  e.setParam(SamplerEngine::kVelAmp, 0);
  const auto level = [&](uint8_t note) {
    e.allNotesOff();
    e.noteOn(note, 127);
    float l[64]{}, r[64]{};
    for (int i = 0; i < 40; ++i) {
      std::fill(std::begin(l), std::end(l), 0.f);
      e.render(l, r, 64);
    }
    return std::lround(l[60] * 10);
  };
  const auto a = level(30), b = level(60), c = level(100);
  CHECK(b == 2 * a);
  CHECK(c == 4 * a);
  CHECK(level(53) == a);
  CHECK(level(54) == b);  // halfway goes to the higher one
  CHECK(level(65) == b);
  CHECK(level(66) == c);
  e.setParam(SamplerEngine::kRoot, 72);  // an octave down: C4 is now the middle one
  CHECK(level(72) == b);
  std::vector<const Sample*> held;
  e.heldSamples(held);
  CHECK(held.size() == 3);
}

TEST_CASE("multisample: a folder becomes one instrument, saved, undone and replaced") {
  Desk d;
  // Named an octave above what they sound.
  for (const auto& [name, note] : {std::pair{"pad_C2.wav", 36}, {"pad_F#2.wav", 42}, {"pad_C3.wav", 48}, {"pad_F#3.wav", 54}, {"pad_C4.wav", 60}})
    d.tone(name, note);
  d.tone("other.wav", 60);
  const auto found = findMultisample(d.paths, d.root / "pad" / "pad_C3.wav");
  REQUIRE(found.zones.size() == 5);
  CHECK(found.name == "pad");
  CHECK(found.zones[0].root == 36);
  CHECK(found.zones[4].root == 60);
  CHECK(findMultisample(d.paths, d.root / "pad" / "other.wav").zones.empty());

  applyEdit(d.s, {{"tracks", {{{"track", 2}, {"multisample", (d.root / "pad").string()}}}}});
  REQUIRE(d.s.waitForSamples(20000));
  CHECK(d.s.zoneCount(1) == 5);
  CHECK(d.s.padName(1, 0) == "pad · 5 notes");
  CHECK(d.s.song().names[1] == "pad");
  for (int i = 0; i < 5; ++i) CHECK(d.s.padStatus(1, i) == Session::PadStatus::Ready);

  const auto saved = d.s.toJson();
  std::string error;
  d.s.newProject("Again");
  REQUIRE(d.s.fromJson(saved, error));
  REQUIRE(d.s.waitForSamples(20000));
  CHECK(d.s.zoneCount(1) == 5);
  CHECK(d.s.track(1).pads[3].root == 54);
  auto before = nlohmann::json::parse(saved), after = nlohmann::json::parse(d.s.toJson());
  before.erase("saved_at");
  after.erase("saved_at");
  CHECK(after == before);

  // One file replaces them all, and undo brings them back.
  d.s.commitEdit();
  d.s.setPadSample(1, 0, (d.root / "pad" / "other.wav").string());
  CHECK(d.s.zoneCount(1) == 0);
  CHECK(d.s.track(1).pads[3].sample.empty());
  REQUIRE(!d.s.undo().empty());
  CHECK(d.s.zoneCount(1) == 5);
  REQUIRE(d.s.waitForSamples(20000));
  CHECK(d.s.padStatus(1, 4) == Session::PadStatus::Ready);

  CHECK_THROWS(applyEdit(d.s, {{"tracks", {{{"track", 3}, {"multisample", d.root.string()}}}}}));
}
