// Faults found in the 2.0 audit: each was heard or measured before its fix.
#include "doctest.h"

#include <limits>
#include <numbers>

#include "engine/chip/chip_engine.h"
#include "engine/drum/drum_engine.h"
#include "engine/fm/fm_engine.h"
#include "engine/modulation.h"
#include "engine/plaits/plaits_engine.h"
#include "support/rig.h"

using namespace ion;
using ion::test::emptySong;
using ion::test::Rig;

namespace {
TargetLookup only(ParamRef ref, EngineType type) {
  return [=](const std::string&) -> std::optional<std::pair<ParamRef, const ParamInfo*>> {
    return {{ref, &engineParams(type)[ref.index - kEngineParamBase]}};
  };
}
struct Tone final : Engine {
  bool broken = false;
  double phase = 0;
  EngineType type() const override { return EngineType::Chip; }
  void noteOn(uint8_t, uint8_t) override {}
  void noteOff(uint8_t) override {}
  void controlChange(uint8_t, uint8_t) override {}
  void pitchBend(int) override {}
  void allNotesOff() override {}
  void setParam(int, float) override {}
  int voiceCount() const override { return 1; }
  void render(float* l, float* r, std::size_t n) override {
    for (std::size_t i = 0; i < n; ++i) l[i] = r[i] = .2f * static_cast<float>(std::sin(phase += .05));
    if (std::exchange(broken, false)) l[0] = std::numeric_limits<float>::quiet_NaN();
  }
};
}  // namespace

TEST_CASE("faults: a parameter lock reaches the note on its own row") {
  // First half of the sample at 0.1, second half at 0.5. Odd rows start in the second.
  std::vector<float> data(48000);
  for (std::size_t i = 0; i < data.size(); ++i) data[i] = i < 24000 ? .1f : .5f;
  const auto sample = makeSample(data.data(), nullptr, 48000, {});
  Rig r;
  r.engine(0, std::make_unique<DrumEngine>());
  r.sample(0, 0, sample.get());
  r.param(engineParamRef(0, DrumEngine::param(0, DrumEngine::kChoke)), 1);
  Song s = emptySong(8);
  for (int row = 0; row < 5; ++row) s.patterns[0].notes.push_back({row, 0, 36, 127});
  s.lanes = {{"start", {{0, 0, Shape::Hold}, {1, 600, Shape::Hold}, {2, 0, Shape::Hold}, {3, 600, Shape::Hold}, {4, 0, Shape::Hold}}}};
  normalizeSong(s);
  r.run(64);
  r.out.clear();
  const auto start = engineParamRef(0, DrumEngine::param(0, DrumEngine::kStart));
  auto t = compileTimeline(s, only(start, EngineType::Drum));
  std::vector<int> at;
  for (int row = 0; row < 5; ++row) at.push_back(static_cast<int>(t->rows[static_cast<std::size_t>(row)].frame));
  r.timeline(std::move(t));
  r.play();
  r.run(48000);
  const float low = std::fabs(r.left(at[0] + 1548));
  for (int row = 0; row < 5; ++row) {
    CAPTURE(row);
    CHECK(std::fabs(r.left(at[static_cast<std::size_t>(row)] + 1548)) == doctest::Approx(row % 2 ? 5 * low : low).epsilon(.05));
  }
  r.sample(0, 0, nullptr);
  r.run(4800);
}

TEST_CASE("faults: an automated voice count doesn't silence FM") {
  auto play = [](bool lane) {
    Rig r;
    r.engine(0, std::make_unique<FmEngine>());
    r.run(64);
    Song s = emptySong();
    s.patterns[0].notes = {{0, 0, 60, 110, 12.0}};
    if (lane) s.lanes = {{"poly", {{0, 8, Shape::Hold}}}};
    normalizeSong(s);
    r.timeline(compileTimeline(s, only(engineParamRef(0, FmEngine::kPoly), EngineType::Fm)));
    r.play();
    r.run(48000);
    return r.peak(24000, 48000);
  };
  const float plain = play(false);
  CHECK(plain > .001f);
  CHECK(play(true) == doctest::Approx(plain));
}

TEST_CASE("faults: stopping, entering or looping inside a recording doesn't click") {
  std::vector<float> wave(480000);
  for (std::size_t i = 0; i < wave.size(); ++i)
    wave[i] = .5f * static_cast<float>(std::cos(2 * std::numbers::pi * 50 * static_cast<double>(i) / 48000));
  const std::shared_ptr<const Sample> sample = makeSample(wave.data(), nullptr, 480000, {});
  Song s = emptySong(64);
  Clip c;
  c.file = "x";
  c.length = 64;
  s.clips = {c};
  normalizeSong(s);
  auto media = [&](const std::string&) { return sample; };
  Rig r;
  r.timeline(compileTimeline(s, {}, media));
  r.play();
  r.run(64 * 300);
  const float natural = r.step(1000, r.frames());
  CHECK(natural > .001f);
  int from = r.frames() - 10;
  SUBCASE("stop") {
    r.stop();
    r.run(6400);
    CHECK(r.peak(r.frames() - 3200, r.frames()) == 0);
  }
  SUBCASE("start inside the clip") {
    r.stop();
    r.run(640);
    r.play({6, LoopMode::Song});
    r.run(6400);
    CHECK(r.peak(r.frames() - 3200, r.frames()) > .1f);
  }
  SUBCASE("loop a range") {
    PlayRequest p;
    p.mode = LoopMode::Range;
    p.end = 3;
    r.play(p);
    r.run(48000);
    from = 64 * 300 + 1000;
  }
  SUBCASE("edit while it plays") {
    s.clips[0].length = 2;
    r.timeline(compileTimeline(s, {}, media));
    r.run(6400);
  }
  CHECK(r.step(from, r.frames()) < natural + .02f);
}

TEST_CASE("faults: held notes survive a tempo edit whatever their delay") {
  for (double delay : {0., .1, .3, .7})
    for (double bpm : {97., 121., 133., 140.}) {
      CAPTURE(delay);
      CAPTURE(bpm);
      Rig r;
      r.engine(0, std::make_unique<ChipEngine>());
      Song s = emptySong(64);
      s.patterns[0].notes = {{1, 0, 60, 110, 40.0, delay}};
      normalizeSong(s);
      r.timeline(compileTimeline(s));
      r.play();
      r.run(64 * 300);
      REQUIRE(r.m->status().trackVoices[0].load() == 1);
      s.bpm = bpm;
      r.timeline(compileTimeline(s));
      r.run(64 * 200);
      CHECK(r.m->status().trackVoices[0].load() == 1);
    }
}

TEST_CASE("faults: a synced LFO keeps its cycle in 3/4") {
  Rig r;
  Song s = emptySong(48);
  s.beatsPerBar = 3;
  normalizeSong(s);
  r.param(lfoRef(0, 0, kLfoSync), 1);
  r.param(lfoRef(0, 0, kLfoDivision), 3);  // two beats
  r.param(lfoRef(0, 0, kLfoShape), kLfoSawUp);
  r.timeline(compileTimeline(s));
  r.play({0, LoopMode::Song});
  float previous = 0;
  std::vector<double> wraps;
  for (int b = 0; b < 48000 * 6 / 64; ++b) {
    r.run(64);
    const float v = r.m->status().modSources[0][0].load();
    if (v < previous - .2f) wraps.push_back(b * 64 / 24000.);
    previous = v;
  }
  REQUIRE(wraps.size() >= 4);
  for (std::size_t i = 1; i < wraps.size(); ++i) CHECK(wraps[i] - wraps[i - 1] == doctest::Approx(2).epsilon(.01));
}

TEST_CASE("faults: switching a duck off lets it release") {
  Rig r;
  r.engine(0, std::make_unique<Tone>());
  r.engine(1, std::make_unique<Tone>());
  r.param({1, kFader}, -96);
  r.param({0, kDuckSource}, 2);
  r.run(48000);
  const float ducked = r.peak(47000, 48000);
  r.param({0, kDuckSource}, 0);
  r.run(48000);
  CHECK(r.peak(90000, 96000) > ducked * 1.2f);
  CHECK(r.step(47000, 96000) < .012f);
}

TEST_CASE("faults: one bad sample doesn't silence effects for good") {
  for (int fx = 0; fx < kEffectTypes; ++fx) {
    CAPTURE(fx);
    Rig r;
    auto tone = std::make_unique<Tone>();
    auto* source = tone.get();
    r.engine(0, std::move(tone));
    if (fx) r.insert(0, 0, static_cast<EffectType>(fx));
    r.param({0, kSendA}, -12);
    r.param({0, kSendB}, -12);
    r.run(48000);
    const float before = r.peak(24000, 48000);
    source->broken = true;
    r.run(96000);
    CHECK(r.m->status().healed.load() >= 1);
    CHECK(r.peak(120000, 144000) == doctest::Approx(before).epsilon(.15));
  }
}

TEST_CASE("faults: Plaits noise is the same every time, whatever else plays") {
  auto play = [](bool other) {
    Rig r;
    r.engine(0, std::make_unique<PlaitsEngine>());
    if (other) r.engine(1, std::make_unique<PlaitsEngine>());
    r.param(engineParamRef(0, PlaitsEngine::kModel), 16);
    r.param(engineParamRef(1, PlaitsEngine::kModel), 14);
    r.param({1, kMute}, 1);
    Song s = emptySong();
    for (int row = 0; row < 16; row += 4) {
      s.patterns[0].notes.push_back({row, 0, 48, 100, 2});
      if (other) s.patterns[0].notes.push_back({row, 1, 48, 100, 2});
    }
    normalizeSong(s);
    r.run(4800);
    r.timeline(compileTimeline(s));
    r.play();
    r.run(48000);
    return r.out;
  };
  const auto a = play(false);
  CHECK(a == play(false));
  CHECK(a == play(true));
}
