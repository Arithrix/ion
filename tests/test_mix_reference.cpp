#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <limits>
#include <nlohmann/json.hpp>
#include <random>

#include "audio/wav.h"
#include "library/audio_excerpt.h"
#include "studio/mix_reference.h"
#include "studio/monitor.h"

namespace {
using namespace ion;
namespace fs = std::filesystem;
struct Control {
  fs::path path = fs::temp_directory_path() / ("ion-match-" + std::to_string(std::random_device{}()) + ".wav");
  wav::Audio capture;
  explicit Control(unsigned rate = kSampleRate, unsigned channels = 2) {
    capture.sampleRate = rate;
    capture.channels = channels;
    capture.samples.resize(4 * rate * channels);
    // Reproducible non-musical measurement noise with a single overload.
    std::minstd_rand noise(813);
    for (auto& s : capture.samples) s = static_cast<float>(int(noise() % 1000) - 500) / 5000;
    capture.samples[rate * channels / 2] = 1.2f;
    save();
  }
  void save() const {
    std::string error;
    REQUIRE(wav::write(path, capture, error));
  }
  ~Control() { fs::remove(path); }
};
TEST_CASE("studio reference: a level difference survives metering and nulls on the matched bus") {
  Control source;
  ReferenceAudio mix;
  mix.stereo = source.capture.samples;
  for (auto& sample : mix.stereo) sample *= .5f;
  mix.end = 32;
  auto r = compareReference(mix, source.path, 0.);
  CHECK(mix.stereo[kSampleRate] == .6f);
  REQUIRE(r.audio->measurable());
  CHECK(r.audio->frames() == 4 * kSampleRate);
  CHECK(r.matchDb(0) == 0);
  CHECK(r.matchDb(1) == doctest::Approx(-6.0206));
  CHECK(r.stats[1].truePeak >= 1.2f);
  CHECK(r.stats[0].truePeak == doctest::Approx(r.stats[1].truePeak * .5));
  CHECK(r.stats[1].history.size() == 40);
  CHECK(r.stats[0].history.at(5).peak == .6f);
  CHECK(r.stats[0].peakFrame == r.stats[1].peakFrame);
  CHECK(r.headroom < 0);
  CHECK(*std::max_element(r.audio->side[1].stereo.begin(), r.audio->side[1].stereo.end()) <= .891252f);
  CHECK(r.warnings.empty());
  auto report = referenceReport(r);
  REQUIRE(report.at("bands").size() == 13);
  CHECK(report.at("loudness_delta_lu").get<double>() == doctest::Approx(-6.0206));
  for (const auto& band : report["bands"]) {
    for (auto column : {"mid", "side", "stereo"}) {
      const auto& channel = band[column];
      CHECK(channel.at("delta_db").get<double>() == doctest::Approx(-6.0206));
      CHECK(std::abs(channel.at("matched_delta_db").get<double>()) < .0001);
    }
  }
  CHECK(r.bandDb(0, 3, SpectrumChannel::Left, true) == doctest::Approx(r.bandDb(1, 3, SpectrumChannel::Left, true)));
  OutputMonitor output;
  std::vector<float> a(8192), b(a);
  output.comparison().play(r.audio, false, true);
  output.apply(a.data(), a.size() / 2);
  output.comparison().select(true);
  output.comparison().rewind();
  output.apply(b.data(), b.size() / 2);
  float error = 0;
  for (std::size_t i = 512; i < a.size(); ++i) error = std::max(error, std::abs(a[i] - b[i]));
  CHECK(error < 1e-6f);
  CHECK(output.comparison().position() == 4096);
  CHECK(std::abs(a[4088]) > 1e-5);
}
TEST_CASE("studio reference: compare only overlapping audio and handle missing power") {
  Control source;
  for (std::size_t i = 0; i < source.capture.samples.size(); i += 2)
    source.capture.samples[i + 1] = -source.capture.samples[i];
  source.save();
  ReferenceAudio mix;
  mix.stereo = source.capture.samples;
  for (std::size_t i = 0; i < mix.stereo.size(); i += 2) mix.stereo[i + 1] = mix.stereo[i];
  auto r = compareReference(mix, source.path, 2.5);
  REQUIRE(r.audio->frames() == 72000);
  CHECK(r.audio->side[0].frames() == 72000);
  CHECK(r.audio->side[1].frames() == 72000);
  CHECK(r.mixFrames == 4 * kSampleRate);
  CHECK(!r.warnings.empty());
  CHECK(r.stats[0].correlation == doctest::Approx(1));
  CHECK(r.stats[1].correlation == doctest::Approx(-1));
  auto report = referenceReport(r);
  CHECK(report["mix"]["side_dbfs"].is_null());
  CHECK(report["reference"]["mid_dbfs"].is_null());
  CHECK(report["bands"][4]["side"]["delta_db"].is_null());
  std::fill(mix.stereo.begin(), mix.stereo.end(), 0.f);
  auto shortPair = compareReference(mix, source.path, 3.99);
  CHECK(shortPair.audio->frames() == 480);
  CHECK_FALSE(shortPair.audio->measurable());
  auto silent = referenceReport(shortPair);
  CHECK(silent["loudness_delta_lu"].is_null());
  CHECK(silent["mix"]["correlation"].is_null());
  CHECK(silent["mix"]["peak_seconds"].is_null());
  CHECK(silent["reference"]["match_db"].is_null());
  CHECK(shortPair.matchDb(0) == 0.);
}
TEST_CASE("studio reference: off-rate seek retains phase and respects bounds and cancellation") {
  Control mono(44100, 1);
  auto full = readExcerpt(mono.path, 0, 5 * kSampleRate);
  auto cut = readExcerpt(mono.path, 2.0625, 21897);
  CHECK(cut.rate == 44100);
  CHECK(cut.channels == 1);
  CHECK(cut.duration == 4.);
  REQUIRE(cut.stereo.size() == 2 * 21897);
  const std::size_t start = (2 * kSampleRate + 3000) * 2;
  REQUIRE(full.stereo.size() >= start + cut.stereo.size());
  double error = 0;
  for (std::size_t i = 0; i < cut.stereo.size(); ++i) {
    error = std::max(error, std::abs(static_cast<double>(cut.stereo[i]) - full.stereo[start + i]));
  }
  CHECK(error < 1e-5);
  std::atomic<bool> stop{true};
  CHECK_THROWS(readExcerpt(mono.path, 1, 400, &stop));
  CHECK_THROWS(readExcerpt(mono.path, 0, 0));
  CHECK_THROWS(readExcerpt(mono.path, 4, 12));
  CHECK_THROWS(readExcerpt(mono.path, 1, 30 * kSampleRate + 1));
  CHECK_THROWS(readExcerpt(mono.path, std::numeric_limits<double>::quiet_NaN(), 1));
  CHECK_THROWS(compareReference({}, mono.path, 0));
  ReferenceAudio invalid;
  invalid.stereo = {.05f, std::numeric_limits<float>::infinity()};
  CHECK_THROWS(compareReference(invalid, mono.path, 0, &stop));
  CHECK_THROWS(compareReference(invalid, mono.path, 0));
  invalid.stereo.pop_back();
  CHECK_THROWS(compareReference(invalid, mono.path, 0));
}
}  // namespace
