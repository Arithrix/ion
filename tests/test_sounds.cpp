#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "project/session.h"
#include "studio/sounds.h"

namespace {
using namespace ion;
namespace fs = std::filesystem;
struct SoundRig {
  fs::path root = fs::temp_directory_path() / ("ion-sounds-" + std::to_string(std::random_device{}()));
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m, Paths::under(root), cfg};
  SoundRig() {
    fs::create_directories(root);
    s.newProject("Trial");
    play(4);
  }
  ~SoundRig() { fs::remove_all(root); }
  double play(int blocks) {
    std::array<float, 512> buffer{};
    double sum = 0;
    for (int i = 0; i < blocks; ++i) {
      m->process(buffer.data(), 256);
      for (float v : buffer) sum += double(v) * v;
    }
    s.tick();
    REQUIRE(std::isfinite(sum));
    return sum;
  }
};
}  // namespace

TEST_CASE("studio sounds: every factory patch produces finite, audible output from an isolated test key") {
  std::set<std::string> ids, families;
  std::set<EngineType> engines;
  auto all = factorySounds();
  REQUIRE(all.size() == 72);
  for (const auto& sound : all) {
    CAPTURE(sound.id);
    CHECK(ids.insert(sound.id).second);
    families.insert(sound.family);
    engines.insert(sound.engine);
    CHECK_NOTHROW(sound.check());
    CHECK(matchesSound(sound, sound.name));
    CHECK_FALSE(matchesSound(sound, "missing_word"));
    CHECK_FALSE(sound.model().empty());
    CHECK(sound.voices() >= 1);
    CHECK(sound.voices() <= 16);
    auto probe = prepareSound(sound, 0);
    auto& synth = *probe->synth;
    const int key = sound.family == "Drums" || sound.family == "Bass" ? 40 : 60;
    synth.setTempo(120);
    synth.noteOn(static_cast<uint8_t>(key), 92);
    double energy = 0, peak = 0, tail = 0;
    constexpr int blocks = 750;
    for (int i = 0; i < blocks * 4; ++i) {
      float left[kBlockSize]{}, right[kBlockSize]{};
      if (i == blocks) synth.noteOff(static_cast<uint8_t>(key));
      synth.render(left, right, kBlockSize);
      for (std::size_t j = 0; j < kBlockSize; ++j) {
        double sum = left[j] * double(left[j]) + right[j] * double(right[j]);
        if (i < blocks) energy += sum;
        if (i >= blocks * 4 - 75) tail += sum;
        peak = std::max({peak, std::abs(double(left[j])), std::abs(double(right[j]))});
      }
    }
    double rms = std::sqrt(energy / double(2 * kSampleRate));
    tail = std::sqrt(tail / double(150 * kBlockSize));
    if (std::getenv("ION_SOUND_LEVELS"))
      std::printf("%s %s %s %.2f %.2f %.2f\n", sound.id.c_str(), sound.family.c_str(), engineKey(sound.engine),
                  20 * std::log10(std::max(1e-10, rms)), 20 * std::log10(std::max(1e-10, peak)),
                  20 * std::log10(std::max(1e-10, tail)));
    CAPTURE(rms);
    CAPTURE(peak);
    CAPTURE(tail);
    CHECK(std::isfinite(rms));
    CHECK(std::isfinite(tail));
    CHECK(peak < 1.5);
    CHECK(peak > .002);
    CHECK(rms > .0002);
    CHECK(tail < .0001);
  }
  CHECK(families.size() == 8);
  CHECK(engines.size() == 4);
}

TEST_CASE("studio sounds: shared user presets are complete, guarded, and never replace saved names") {
  SoundRig rig;
  auto& s = rig.s;
  auto& paths = s.paths();
  auto original = resolveSound(paths, "felt_tines");
  CHECK_THROWS(resolveSound(paths, "not_a_sound"));
  CHECK_THROWS(resolveSound(paths, "user:../escape"));
  CHECK_THROWS(captureSound(s, 0, "Missing"));
  s.setParam({3, kFader}, -11);
  s.setChannel(3, 8);
  s.commitEdit();
  int steps = s.undoSteps();
  s.applySound(3, original);
  s.commitEdit();
  rig.play(8);
  CHECK(s.undoSteps() == steps + 1);
  CHECK(s.track(3).channel == 8);
  CHECK(s.param({3, kFader}) == -11);
  CHECK(sameSound(s, 3, original));
  auto sound = captureSound(s, 3, "Personal 1");
  CHECK(sound.voice == original.voice);
  CHECK(sound.values == original.values);
  saveSound(paths, sound);
  CHECK_THROWS(saveSound(paths, sound));
  auto back = resolveSound(paths, sound.id);
  CHECK(back.voice == original.voice);
  CHECK(back.values == original.values);
  CHECK(sameSound(s, 3, back));
  CHECK(s.undo().find("Felt Tines") != std::string::npos);
  CHECK(s.track(3).engine == EngineType::None);
  CHECK_FALSE(s.redo().empty());
  CHECK(sameSound(s, 3, back));
  s.applySound(3, resolveSound(paths, "amber_halo"));
  s.setPlaitsPatches(3, {syx::initVoice(), *original.voice});
  auto saved = captureSound(s, 3, "Bank");
  saveSound(paths, saved);
  auto bank = resolveSound(paths, saved.id);
  CHECK(bank.patches == saved.patches);
  CHECK_NOTHROW(prepareSound(bank, 3));
  CHECK_THROWS(prepareSound(bank, kMaxTracks));
  CHECK_THROWS(prepareSound(bank, 0, std::array{128}));
  std::string err;
  auto file = paths.presetFile("studio", "Bank");
  fs::create_symlink(file, paths.presetFile("studio", "Link"));
  CHECK_THROWS(resolveSound(paths, "user:Link"));
  for (auto payload :
       {"{}", "{\"ion_sound\":1,\"ion_sound\":1}", "{\"ion_sound\":1,\"engine\":\"fm\",\"params\":{}}"}) {
    REQUIRE(writeFileAtomic(file, payload, err));
    CHECK_THROWS(resolveSound(paths, "user:Bank"));
    int rejected = 0;
    CHECK(soundLibrary(paths, &rejected).size() == factorySounds().size() + 1);
    CHECK(rejected == 2);
  }
}

TEST_CASE("studio sounds: play live over empty or occupied strips, switch on a held key, leave the document alone") {
  SoundRig rig;
  auto& s = rig.s;
  const auto& paths = s.paths();
  auto trial = resolveSound(paths, "pure_bars");
  auto other = resolveSound(paths, "paper_pulse");
  auto before = s.track(0);
  auto steps = s.undoSteps();
  s.auditionSound(prepareSound(trial, 0, std::array{60}));
  CHECK(rig.play(32) > .01);
  rig.play(620);
  CHECK(rig.play(32) < .001);
  s.sendMidi({0x90, 60, 97});
  CHECK(rig.play(24) > .01);
  s.auditionSound(prepareSound(other, 0));
  rig.play(5);
  CHECK(rig.play(24) > .01);
  s.sendMidi({0xb0, 64, 127});
  s.sendMidi({0x80, 60, 0});
  rig.play(80);
  CHECK(rig.play(24) > .0001);
  s.auditionSound(prepareSound(resolveSound(paths, "amber_halo"), 0));
  rig.play(90);
  CHECK(rig.play(24) > .001);
  s.sendMidi({0xb0, 64, 0});
  rig.play(450);
  CHECK(rig.play(24) < .0001);
  s.auditionSound(nullptr);
  rig.play(620);
  CHECK(rig.play(24) < .001);
  CHECK(s.track(0) == before);
  CHECK(s.undoSteps() == steps);

  s.applySound(0, trial);
  s.commitEdit();
  rig.play(4);
  steps = s.undoSteps();
  s.trackMidi(0, {0x90, 60, 90});
  rig.play(12);
  for (int i = 0; i < 30; ++i) {
    s.auditionSound(prepareSound(i % 2 ? other : trial, 0));
    if (i % 3 == 2) rig.play(2);
  }
  CHECK(rig.play(12) > .01);
  s.auditionSound(nullptr);
  rig.play(6);
  CHECK(rig.play(20) > .01);
  s.trackMidi(0, {0x80, 60, 0});
  s.auditionSound(prepareSound(other, 0, std::array{60}));
  rig.play(2);
  s.panic();
  rig.play(20);
  CHECK(rig.play(40) < .001);
  s.auditionSound(nullptr);
  CHECK(sameSound(s, 0, trial));
  CHECK(s.undoSteps() == steps);
  CHECK(rig.m->status().droppedMidi.load() == 0);
}

TEST_CASE("studio sounds: sustain, repeated keys, reset and all notes off across the three synths") {
  for (auto name : {"paper_pulse", "amber_halo", "rubber"}) {
    CAPTURE(name);
    SoundRig rig;
    auto& s = rig.s;
    auto patch = resolveSound(s.paths(), name);
    patch.set("amp.sustain", 1);
    patch.set("amp.release", 35);
    patch.set("amp.attack", 1);
    s.applySound(0, patch);
    rig.play(4);
    auto cc = [&](uint8_t id, uint8_t v) { s.sendMidi({0xb0, id, v}); };
    auto press = [&] {
      s.sendMidi({0x90, 60, 90});
      rig.play(11);
    };
    auto lift = [&] { s.sendMidi({0x80, 60, 0}); };
    auto ringing = [&] {
      rig.play(18);
      CHECK(rig.play(14) > .00001);
    };
    auto quiet = [&] {
      rig.play(240);
      CHECK(rig.play(12) < .00001);
    };
    press();
    cc(64, 64);
    lift();
    ringing();
    press();
    cc(64, 0);
    ringing();  // the pedal must not cut a physically held reattack
    lift();
    quiet();
    press();
    cc(64, 127);
    lift();
    cc(121, 0);
    quiet();
    press();
    cc(64, 127);
    lift();
    cc(123, 0);
    quiet();
    press();
    cc(64, 127);
    lift();
    s.panic();
    quiet();
    press();
    cc(64, 63);
    lift();
    quiet();
  }
}
