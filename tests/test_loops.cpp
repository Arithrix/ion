// Audio loops that follow the song's tempo at their own pitch.
#include <doctest.h>

#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <numbers>

#include "audio/wav.h"
#include "library/sample_index.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/bounce.h"
#include "studio/stretch.h"

using namespace ion;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
struct Desk {
  fs::path root = fs::temp_directory_path() / ("ion-loops-" + std::to_string(::getpid()));
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  Desk() {
    s.setBackground(true);
    s.newProject("Loops");
  }
  ~Desk() { fs::remove_all(root); }
  // Two seconds of 441 Hz with a loud click-like burst at its start.
  std::string tone(const std::string& name, double seconds = 2) {
    wav::Audio a;
    a.channels = 1;
    a.sampleRate = 44100;
    for (int i = 0; i < static_cast<int>(44100 * seconds); ++i)
      a.samples.push_back((i < 2205 ? 0.6f : 0.2f) * static_cast<float>(std::sin(2 * std::numbers::pi * 441 * i / 44100)));
    fs::create_directories(root / "in");
    const auto path = root / "in" / name;
    std::string error;
    REQUIRE(wav::write(path, a, error));
    return path.string();
  }
};
// Crossings a second near the middle of [from, from + 0.5 s).
double pitchOf(const std::vector<float>& x, int channels, double from) {
  int n = 0;
  const auto a = static_cast<std::size_t>(from * 48000), b = a + 24000;
  for (std::size_t i = a; i < b; ++i)
    n += x[i * static_cast<std::size_t>(channels)] <= 0 && x[(i + 1) * static_cast<std::size_t>(channels)] > 0;
  return n * 2;
}
}  // namespace

TEST_CASE("loops: tempo, beats and keys from what's known of a file") {
  CHECK(loopLength(8, 120)->beats == 16);
  CHECK(loopLength(8, 120)->seconds == 0);
  CHECK(loopLength(7.99, 120)->beats == 16);
  CHECK(loopLength(9.3, 120)->beats == 16);  // a tail
  CHECK(loopLength(9.3, 120)->seconds == 8);
  CHECK_FALSE(loopLength(8, 0));
  CHECK(keyShift("Am", "C") == 0);
  CHECK(keyShift("C", "Am") == 0);
  CHECK(keyShift("Am", "C#m") == 4);
  CHECK(keyShift("A", "D#") == 6);
  CHECK(keyShift("G", "C#") == 6);
  CHECK(keyShift("C", "G") == -5);
}

TEST_CASE("loops: the loop operation places a file in time") {
  Desk d;
  const auto file = d.tone("120_A_tone.wav");
  applyEdit(d.s, {{"song", {{"bpm", 100}}},
                  {"ops",
                   {{{"op", "pattern"}, {"pattern", "01"}, {"rows", 32}},
                    {{"op", "loop"}, {"pattern", "01"}, {"track", 1}, {"file", file}},
                    {{"op", "loop"}, {"pattern", "01"}, {"track", 2}, {"file", file}, {"key", "B"}, {"row", 8}, {"length", 8}},
                    {{"op", "loop"}, {"scope", "song"}, {"track", 3}, {"file", file}, {"beats", 2}}}}});
  const auto& clips = d.s.song().patterns[0].clips;
  REQUIRE(clips.size() == 2);
  CHECK(clips[0].mode == ClipMode::Stretch);
  CHECK(clips[0].beats == 4);
  CHECK(clips[0].length == 32);
  CHECK(clips[1].pitch == 2);
  REQUIRE(d.s.song().clips.size() == 1);
  CHECK(d.s.song().clips[0].length == 8);
  const auto unknown = d.tone("mystery.wav");
  CHECK_THROWS_WITH(applyEdit(d.s, {{"ops", {{{"op", "loop"}, {"pattern", "01"}, {"track", 1}, {"file", unknown}}}}}),
                    doctest::Contains("4 beats is 120.0 bpm"));
  applyEdit(d.s, {{"ops", {{{"op", "loop"}, {"pattern", "01"}, {"track", 1}, {"file", unknown}, {"bpm", 120}, {"replace", true}}}}});
  CHECK(d.s.song().patterns[0].clips.size() == 2);
  // It's stored and read back.
  std::string error;
  REQUIRE(d.s.save(error));
  REQUIRE(d.s.load("Loops", error));
  CHECK(d.s.song().patterns[0].clips.back().beats == 4);
}

TEST_CASE("loops: a stretched loop keeps its pitch and stays on the beat at every section's tempo") {
  if (!canStretch()) return;
  Desk d;
  const auto file = d.tone("120_A_tone.wav");
  applyEdit(d.s, {{"song", {{"bpm", 90}}},
                  {"params", {{"track1.fader", 0}}},
                  {"ops",
                   {{{"op", "pattern"}, {"pattern", "01"}, {"rows", 32}},
                    {{"op", "loop"}, {"pattern", "01"}, {"track", 1}, {"file", file}},
                    {{"op", "order"}, {"action", "insert"}, {"entry", {{"pattern", "01"}, {"bpm", 150}}}}}}});
  CHECK(d.s.samplesLoading() > 0);
  REQUIRE(d.s.waitForSamples(20000));
  const auto timeline = d.s.timeline(d.s.song());
  REQUIRE(timeline->regions.size() == 2);
  CHECK(timeline->regions[0].sample->frames == 128000);  // 4 beats at 90
  CHECK(timeline->regions[1].sample->frames == 76800);   // and at 150
  CHECK(timeline->regions[0].speed == 1);
  std::vector<float> out;
  BounceOptions options;
  options.analyze = true;
  options.tail = 0;
  bounce(*d.module, d.s, options, &out);
  const double second = 8 * 60 / 90.0;
  REQUIRE(out.size() >= static_cast<std::size_t>((second + 3) * 48000) * 2);
  CHECK(pitchOf(out, 2, 1) == doctest::Approx(441).epsilon(0.01));
  CHECK(pitchOf(out, 2, second + 0.5) == doctest::Approx(441).epsilon(0.01));
  // The burst that starts the loop comes back every four beats.
  const auto loud = [&](double at) {
    float top = 0;
    for (auto i = static_cast<std::size_t>(at * 48000) * 2; i < static_cast<std::size_t>((at + 0.03) * 48000) * 2; ++i) top = std::max(top, std::abs(out[i]));
    return top;
  };
  CHECK(loud(4 * 60 / 90.0 + 0.005) > 1.8f * loud(4 * 60 / 90.0 - 0.25));
  CHECK(loud(second + 4 * 60 / 150.0 + 0.005) > 1.8f * loud(second + 4 * 60 / 150.0 - 0.25));

  // At its own tempo it plays the file itself; a tempo no longer used is forgotten.
  applyEdit(d.s, {{"song", {{"bpm", 120}}}, {"ops", {{{"op", "order"}, {"action", "remove"}, {"index", 1}}}}});
  REQUIRE(d.s.waitForSamples(20000));
  const auto same = d.s.timeline(d.s.song());
  REQUIRE(same->regions.size() == 1);
  CHECK(same->regions[0].sample == d.s.clipSample(file));
}
