#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <random>

#include "audio/wav.h"
#include "project/pass_files.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/comp.h"
#include "studio/comp_edit.h"
#include "studio/timeline.h"

using namespace ion;
namespace {
constexpr auto fixture = "recordings/pass.wav";
std::shared_ptr<Sample> levelProbe(const PassSet& set, bool equal) {
  auto s = std::make_shared<Sample>();
  s->frames = set.count * set.framesPerPass;
  s->channels = 2;
  s->data.resize(2 * (s->frames + 2 * Sample::kGuard));
  for (int64_t i = 0; i < s->frames; ++i) {
    const float x = equal ? .25f : static_cast<float>(i / set.framesPerPass + 1) / 8.f;
    s->data[i + Sample::kGuard] = x;
    s->data[i + 3 * Sample::kGuard + s->frames] = -x;
  }
  return s;
}
std::array<std::vector<float>, 2> readComp(Song s, const PassSet& set, bool equal = true) {
  normalizeSong(s);
  auto data = levelProbe(set, equal);
  auto plan = compileTimeline(s, {}, [&](const std::string&) { return data; });
  std::array<std::vector<float>, 2> out;
  for (auto& x : out) x.resize(plan->duration());
  for (int i = 0; i < plan->duration(); i += 565) {
    int count = std::min<int>(565, static_cast<int>(plan->duration()) - i);
    for (const auto& a : plan->regions) a.add(out[0].data() + i, out[1].data() + i, i, count);
  }
  return out;
}
}  // namespace

TEST_CASE("studio comp: swung fine-grid fades sum to unity on the actual clip renderer") {
  for (double tempo : {89.25, 221.31, 400.}) {
    Song song;
    song.bpm = tempo;
    song.swing = .23;
    song.rowsPerBeat = tempo > 300 ? 24 : 7;
    song.patterns[0].rows = 11;
    normalizeSong(song);
    const auto t = compileTimeline(song, {}, {});
    auto g = compGrid(*t, 1, 5, 8);
    PassSet set{fixture, "01", 1, 5, 8, 3, g.at.back()};
    for (int ms : {0, 1, 5, 25, 100}) {
      CAPTURE(tempo);
      CAPTURE(ms);
      auto candidate = song;
      auto& p = candidate.patterns[0];
      CompPick choose{{1, 2, 1, 3, 3, 1, 2, 1}, ms};
      installComp(p, set, g, choose);
      CHECK(p.clips.size() == 7);
      auto restored = readSong(writeSong(candidate));
      auto original = inspectComp(restored.patterns[0], set, g);
      CHECK(original.editable());
      CHECK(original.prior.rows == choose.rows);
      auto samples = readComp(restored, set);
      const auto first = t->rows[1].frame;
      const auto from = first + g.at[1], end = first + g.at[7];
      for (int64_t i = from; i < end; ++i) {
        REQUIRE(std::abs(samples[0][i] - .25f) < 1.e-6f);
        REQUIRE(samples[1][i] == -samples[0][i]);
      }
      auto levels = readComp(candidate, set, false);
      for (int i = 0; i < set.rows; ++i) {
        auto center = first + (g.at[i] + g.at[i + 1]) / 2;
        CHECK(std::abs(levels[0][center] - static_cast<float>(choose.rows[i]) / 8.f) < 1.e-6f);
      }
      CHECK(levels[0][first - 1] == 0);
      CHECK(levels[0][first + g.at.back()] == 0);
      std::fill(choose.rows.begin(), choose.rows.end(), 2);
      installComp(p, set, g, choose, CompMode::Update);
      REQUIRE(p.clips.size() == 1);
      CHECK(p.clips[0].offset == p.clips[0].span);
      CHECK(p.clips[0].row == 1);
      CHECK(p.clips[0].length == 8);
    }
  }
}

TEST_CASE("studio comp: replace splits only the punched strip and protects manual edits") {
  Pattern p;
  p.rows = 24;
  p.clips = {{"old.wav", 3, 0, 24}, {"other.wav", 2, 0, 24}};
  const CompGrid g{3, 10, {0, 1000, 2000, 3000, 4000}};
  const PassSet set{fixture, "01", 10, 3, 4, 2, 4000};
  CompPick select{{1, 1, 0, 2}, 3};
  auto original = p;
  CHECK_THROWS(installComp(p, set, g, select));
  CHECK_THROWS(installComp(p, set, g, select, CompMode::Update));
  CHECK(p == original);
  installComp(p, set, g, select, CompMode::Replace);
  REQUIRE(p.clips.size() == 5);
  CHECK(p.clips[0].length == 10);
  CHECK(p.clips[0].trimOut == 14);
  CHECK(p.clips[1].row == 14);
  CHECK(p.clips[1].length == 10);
  CHECK(p.clips[1].trimIn == 14);
  CHECK(p.clips[2] == original.clips[1]);
  CHECK(p.clips[3].length == 2);
  CHECK(p.clips[4].length == 1);
  auto read = inspectComp(p, set, g);
  CHECK(read.overlaps == 2);
  CHECK(read.prior == select);
  p.clips[3].gain = -2;
  CHECK_FALSE(inspectComp(p, set, g).editable());
  original = p;
  CHECK_THROWS(installComp(p, set, g, select, CompMode::Update));
  CHECK(p == original);
  select.rows.assign(4, 0);
  CHECK_THROWS(installComp(p, set, g, select, CompMode::Replace));
  CHECK(p == original);
}

TEST_CASE("studio comp: random passes retain row selections through project JSON and repeated updates") {
  std::minstd_rand random(174);
  for (int i = 0; i < 400; ++i) {
    const int n = static_cast<int>(random() % 112 + 1);
    PassSet source{fixture, "01", 3, 3, n, 16, 12000};
    CompGrid g{3, 3, {0}};
    CompPick select;
    Song s;
    s.patterns[0].rows = n + 7;
    select.fadeMs = static_cast<int>(random() % 101);
    for (int j = 0; j < n; ++j) {
      g.at.push_back(g.at.back() + std::min<int>(static_cast<int>(random() % 1000 + 180), 1000));
      select.rows.push_back(static_cast<int>(random() % 17));
    }
    select.rows[0] = 1;
    installComp(s.patterns[0], source, g, select);
    normalizeSong(s);
    auto p = readSong(writeSong(s)).patterns[0];
    auto read = inspectComp(p, source, g);
    REQUIRE(read.prior.rows == select.rows);
    installComp(p, source, g, select, CompMode::Update);
    CHECK(p == s.patterns[0]);
  }
}

TEST_CASE("studio comp: invalid ranges, selections and capacity cannot modify a pattern") {
  Song song;
  song.patterns[0].rows = 144;
  auto plan = compileTimeline(song, {}, {});
  CHECK_THROWS(compGrid(*plan, 3, -1, 141));
  CHECK_THROWS(compGrid(*plan, 3, 0, 142));
  auto g = compGrid(*plan, 3, 0, 141);
  PassSet set{fixture, "01", 3, 0, 141, 2, g.at.back()};
  CompPick select;
  auto& p = song.patterns[0];
  for (int i = 0; i < 141; ++i) select.rows.push_back(1 + i % 2);
  CHECK_THROWS(installComp(p, set, g, select));
  CHECK(p.clips.empty());
  select.rows.assign(141, 3);
  CHECK_THROWS(installComp(p, set, g, select));
  select.rows.assign(141, -1);
  CHECK_THROWS(installComp(p, set, g, select));
  select.rows.assign(141, 1);
  select.fadeMs = -1;
  CHECK_THROWS(installComp(p, set, g, select));
  select.fadeMs = 101;
  CHECK_THROWS(installComp(p, set, g, select));
  select.fadeMs = 3;
  select.rows.pop_back();
  CHECK_THROWS(installComp(p, set, g, select));
  select.rows.push_back(1);
  set.count = 17;
  CHECK_THROWS(installComp(p, set, g, select));
  set.count = 2;
  g.at[1] = 0;
  CHECK_THROWS(installComp(p, set, g, select));
  CHECK(p.clips.empty());
}

namespace {
using nlohmann::json;
struct PassRig {
  Config config;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("ion-comp-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{*m, Paths::under(root), config};
  std::string error;
  std::array<float, kBlockSize * 2> out{};
  int64_t span = 0;

  PassRig() {
    std::filesystem::create_directories(root);
    s.newProject("Cycles");
    auto song = s.song();
    song.bpm = 183.4;
    song.swing = .183;
    song.rowsPerBeat = 11;
    song.patterns[0].rows = 13;
    song.order[0].repeat = 2;
    wav::Audio probe;
    probe.samples.resize(2 * 211);
    probe.samples[0] = .25f;
    probe.samples[1] = -.125f;
    probe.samples[420] = .1875f;
    probe.samples[421] = .125f;
    auto path = root / "probe.wav";
    REQUIRE(wav::write(path, probe, error));
    Clip clip{path.string(), 0, 1, 7};
    clip.fadeIn = clip.fadeOut = 0;
    song.patterns[0].clips.push_back(clip);
    REQUIRE(s.setSong(song, "testing loop capture", error));
    REQUIRE(s.waitForSamples());
    auto t = s.timeline(song);
    span = t->rows[21].frame - t->rows[14].frame;
    run(4);
  }
  ~PassRig() { std::filesystem::remove_all(root); }
  void run(int blocks) {
    for (int i = 0; i < blocks; ++i) m->process(out.data(), kBlockSize);
    s.tick();
  }
  void arm(int count = 3, int lead = 1) {
    REQUIRE_MESSAGE(s.armPasses(14, 21, 4, count, lead, error), error);
    REQUIRE(s.take());
    REQUIRE(s.take()->passFrames == span);
    REQUIRE(s.take()->capacity == span * count);
  }
  PassSet wait(int count) {
    run(static_cast<int>(span * 8 / kBlockSize) + 8);
    REQUIRE_FALSE(s.take());
    REQUIRE_FALSE(m->transport().playing.load());
    REQUIRE(s.lastPasses());
    auto set = *s.lastPasses();
    REQUIRE(set.count == count);
    REQUIRE(set.track == 4);
    REQUIRE(set.first == 1);
    REQUIRE(set.rows == 7);
    REQUIRE(set.framesPerPass == span);
    CHECK(readPassSet(s.recordingsDir(), set.file) == set);
    return set;
  }
};

void verifyImpulse(PassRig& rig, int count, float amp = 1) {
  auto set = rig.wait(count);
  wav::Audio audio;
  REQUIRE(wav::read(rig.s.resolveSample(set.file), audio, rig.error));
  REQUIRE(static_cast<int64_t>(audio.frames()) == count * rig.span);
  for (int64_t i = 0; i < rig.span * count; ++i) {
    const auto local = i % rig.span;
    CHECK(std::abs(audio.samples[i * 2] - (local == 0 ? .25f : local == 210 ? .1875f : 0.f) * amp) < 1.e-6f);
    CHECK(std::abs(audio.samples[i * 2 + 1] - (local == 0 ? -.125f : local == 210 ? .125f : 0.f) * amp) < 1.e-6f);
  }
}
}  // namespace

TEST_CASE("studio comp: live range passes use exact non-block-aligned master and track boundaries") {
  PassRig rig;
  REQUIRE(rig.span % kBlockSize != 0);
  const auto before = rig.s.song();
  rig.s.recSetup().dest = RecSetup::Dest::Sampler;
  rig.arm();
  rig.run(static_cast<int>(rig.span / kBlockSize) - 3);
  REQUIRE(rig.s.take());
  CHECK(rig.s.take()->frames.load() == 0);
  CHECK(rig.m->transport().playing.load());
  CHECK_FALSE(rig.s.armPasses(14, 21, 3, 1, 0, rig.error));
  verifyImpulse(rig, 3);
  CHECK(rig.s.song() == before);
  CHECK(rig.s.track(0).engine == EngineType::None);
  auto& r = rig.s.recSetup();
  r.source = RecSource::Tracks;
  r.tracks = 1;
  r.tap = RecTap::Post;
  rig.s.setParam({0, kFader}, -6);
  rig.s.setParam({0, kMute}, 1);
  rig.run(2);
  rig.arm(2, 0);
  verifyImpulse(rig, 2, std::pow(10.f, -.3f));
  r.tap = RecTap::Pre;
  rig.arm(2, 2);
  verifyImpulse(rig, 2);
  auto sets = listPassSets(rig.s.recordingsDir());
  CHECK(sets.size() == 3);
  CHECK(sets[1].file != sets[2].file);
  CHECK(rig.s.param({0, kMute}) == 1);
}

TEST_CASE("studio comp: early finish, immediate stop, pre-roll cancellation and edit isolation") {
  PassRig rig;
  const int blocks = static_cast<int>(rig.span / kBlockSize);
  rig.arm(4, 1);
  rig.run(2 * blocks + 5);
  rig.s.stopTake();
  verifyImpulse(rig, 2);
  rig.arm(3, 0);
  rig.run(blocks + 8);
  rig.s.stop();
  verifyImpulse(rig, 1);
  rig.arm(2, 2);
  rig.run(7);
  rig.s.stopTake();
  rig.run(2);
  CHECK_FALSE(rig.s.take());
  CHECK_FALSE(rig.m->transport().playing.load());
  CHECK_FALSE(rig.s.lastPasses());
  rig.arm(3, 0);
  rig.run(blocks + 5);
  rig.s.cancelTake();
  rig.run(3);
  CHECK_FALSE(rig.s.take());
  CHECK_FALSE(rig.m->transport().playing.load());
  CHECK_FALSE(rig.s.lastPasses());
  rig.arm(3, 0);
  rig.run(5);
  auto copy = rig.s.song();
  copy.bpm = 80;
  REQUIRE(rig.s.setSong(copy, "tempo while recording", rig.error));
  rig.run(8);
  verifyImpulse(rig, 3);
  CHECK(listPassSets(rig.s.recordingsDir()).size() == 3);
  rig.s.play();
  rig.run(1);
  CHECK(rig.m->transport().bpm.load() == 80);
}

TEST_CASE("studio comp: delayed hardware input tap preserves stereo alignment for every pass") {
  PassRig rig;
  rig.s.recSetup().source = RecSource::Input;
  auto generation = rig.m->primeInput(kBlockSize);
  rig.run(1);
  std::array<float, kBlockSize * 2> input{};
  for (int i = 0; i < 6; ++i) {
    rig.m->pushInput(input.data(), kBlockSize);
    rig.run(1);
  }
  REQUIRE(rig.m->inputReady(generation));
  rig.arm(2, 1);
  const auto n = rig.span * 3;
  for (int64_t frame = 0; frame < n + 5 * int64_t{kBlockSize}; frame += kBlockSize) {
    input.fill(0);
    for (int j = 0; j < static_cast<int>(kBlockSize); ++j) {
      auto i = (frame + j) % rig.span;
      if (i == 0 || i == rig.span - 1) {
        input[2 * j] = i ? .375f : .25f;
        input[2 * j + 1] = i ? -.0625f : -.125f;
      }
    }
    rig.m->pushInput(input.data(), kBlockSize);
    rig.run(1);
  }
  auto set = rig.wait(2);
  wav::Audio audio;
  REQUIRE(wav::read(rig.s.resolveSample(set.file), audio, rig.error));
  REQUIRE(static_cast<int64_t>(audio.frames()) == rig.span * 2);
  for (int64_t i = 0; i < rig.span * 2; ++i) {
    const auto k = i % rig.span;
    CHECK(audio.samples[i * 2] == (k == 0 ? .25f : k == rig.span - 1 ? .375f : 0.f));
    CHECK(audio.samples[i * 2 + 1] == (k == 0 ? -.125f : k == rig.span - 1 ? -.0625f : 0.f));
  }
}

TEST_CASE("studio comp: inspect, apply, persist, reopen and revise an actual take by shared JSON") {
  PassRig rig;
  auto& s = rig.s;
  auto arm = [&](int first, int end, int count, int lead) {
    return s.armPasses(first, end, 4, count, lead, rig.error);
  };
  CHECK_FALSE(arm(12, 15, 2, 0));
  CHECK_FALSE(arm(-1, 2, 2, 0));
  CHECK_FALSE(arm(2, 1, 2, 1));
  CHECK_FALSE(arm(1, 3, 17, 0));
  CHECK_FALSE(arm(1, 3, 2, 3));
  s.followClock(true);
  CHECK_FALSE(arm(1, 3, 2, 0));
  s.followClock(false);
  rig.arm(2, 1);
  auto set = rig.wait(2);
  REQUIRE(s.save(rig.error));
  auto report = takeReport(s, json::object());
  REQUIRE(report["sets"].size() == 1);
  CHECK(report["sets"][0]["file"] == set.file);
  json address = {{"file", set.file}, {"order", 0}, {"repeat", 1}};
  auto details = takeReport(s, address);
  CHECK(details["destination"]["occurrences"] == 2);
  CHECK(details["destination"]["overlaps"] == 0);
  CHECK(details["destination"]["frames"] == rig.span);
  json op = address;
  op["op"] = "comp";
  op["picks"] = {1, 2, 0, 0, 1, 2, 2};
  op["fade_ms"] = 4;
  auto apply = [&](const json& action) { applyEdit(s, {{"ops", json::array({action})}}); };
  apply(op);
  REQUIRE(s.save(rig.error));
  REQUIRE(s.load("Cycles", rig.error));
  details = takeReport(s, address);
  CHECK(details["selection"]["picks"] == op["picks"]);
  CHECK(details["selection"]["fade_ms"] == 4);
  CHECK(details["destination"]["editable"] == true);
  CHECK_THROWS(apply(op));
  op.erase("picks");
  op["take"] = 2;
  op["mode"] = "update";
  apply(op);
  CHECK(s.song().patterns[0].clips.size() == 2);
  CHECK(takeReport(s, address)["selection"]["picks"] == json::array({2, 2, 2, 2, 2, 2, 2}));
  op["take"] = 3;
  CHECK_THROWS(apply(op));
  op["take"] = 1;
  op["file"] = "../probe.wav";
  CHECK_THROWS(apply(op));
  op["file"] = set.file;
  op["bogus"] = true;
  CHECK_THROWS(apply(op));
  std::filesystem::resize_file(s.resolveSample(set.file), 128);
  CHECK_THROWS(takeReport(s, address));
  CHECK(listPassSets(s.recordingsDir()).empty());
}
