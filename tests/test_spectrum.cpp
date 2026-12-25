#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

#include "studio/spectrum.h"

using namespace ion;

namespace {
double calibration(double hz, std::size_t sample) {
  return std::sin(2 * std::numbers::pi * hz * static_cast<double>(sample) / kSampleRate);
}
void near(double x, double expected, double tolerance = 1e-9) {
  CAPTURE(x);
  CAPTURE(expected);
  CHECK(std::abs(x - expected) <= tolerance);
}
}  // namespace

TEST_CASE("studio spectrum: packed real FFT has independent stereo and mid/side calibration") {
  SpectrumWindow spectrum;
  const double hz = 128 * kBinHz;
  for (double ratio : {1., 0., -.5, -1.}) {
    spectrum.clear();
    for (std::size_t i = 0; i < kSpectrumSize; ++i) {
      const double l = calibration(hz, i) * .5;
      spectrum.feed(static_cast<float>(l), static_cast<float>(l * ratio));
    }
    spectrum.transform();
    const auto& data = spectrum.bins();
    const auto& bin = data[128];
    near(bin.left, .25, 1e-7);
    near(bin.right, .25 * ratio * ratio, 1e-7);
    near(bin.mid, .0625 * (1 + ratio) * (1 + ratio), 1e-7);
    near(bin.side, .0625 * (1 - ratio) * (1 - ratio), 1e-7);
    near(bin.mid + bin.side, bin.power(SpectrumChannel::Stereo));
    auto peak = spectrumPeak(data, SpectrumChannel::Left);
    near(peak.hz, hz, .0001);
    near(peak.db, -6.020599913, .00001);
    near(spectrumDb(data, SpectrumChannel::Left, hz, hz), peak.db);
    CHECK(spectrumDb(data, SpectrumChannel::Left, 100, 200) < -130);
    CHECK(spectrumDb(data, SpectrumChannel::Left, hz + 1, hz + 1) < peak.db);
    if (ratio == 1) CHECK(spectrumPeak(data, SpectrumChannel::Side).hz == 0);
    if (ratio == -1) CHECK(spectrumPeak(data, SpectrumChannel::Mid).hz == 0);
    if (ratio == 0) CHECK(spectrumPeak(data, SpectrumChannel::Right).hz == 0);
  }
  spectrum.clear();
  CHECK(spectrum.buffered() == 0);
  CHECK(spectrumPeak(spectrum.bins(), SpectrumChannel::Stereo).db == -144);
}

TEST_CASE("studio spectrum: inter-bin maxima, edge frequencies and non-finite inputs") {
  SpectrumWindow spectrum;
  for (std::size_t i = 0; i < kSpectrumSize + 241; ++i)
    spectrum.feed(static_cast<float>(.1 * calibration(1000., i)), i % 2 ? .25f : -.25f);
  spectrum.transform();
  const auto& bins = spectrum.bins();
  auto peak = spectrumPeak(bins, SpectrumChannel::Left);
  near(peak.hz, 1000, .2);
  near(peak.db, -20, .2);
  near(bins.back().right, .0625);
  CHECK(spectrumPeak(bins, SpectrumChannel::Right, 0, 24000).hz == 24000.);
  CHECK(spectrumDb(bins, SpectrumChannel::Right, 24001, 48000) == -144);
  CHECK(spectrumDb(bins, SpectrumChannel::Right, -20, -1) == -144);
  CHECK(spectrumDb(bins, SpectrumChannel::Right, 40, 39) == -144);
  CHECK(spectrumPeak(bins, SpectrumChannel::Right, 1, 3).hz == 0);
  spectrum.clear();
  for (std::size_t i = 0; i < kSpectrumSize; ++i)
    spectrum.feed(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity());
  spectrum.transform();
  CHECK(spectrumPeak(bins, SpectrumChannel::Stereo).hz == 0);
  for (const auto& b : bins) CHECK(b.left + b.right + b.mid + b.side == 0);
}

TEST_CASE("studio spectrum: full-file band powers match independent time-domain RMS with edge padding") {
  std::minstd_rand random(38);
  for (int n : {0, 1, 2, 17, 64, 101, 2047, 2048, 2049, 8192, 8301, 48000}) {
    CAPTURE(n);
    std::vector<float> signal(2 * n);
    SpectrumBin exact;
    for (int i = 0; i < n; ++i) {
      float l = i == 0 ? 1.f : static_cast<float>(random() % 100) * .001f;
      float r = i == n - 1 ? -1.f : -l * .7f;
      signal[2 * i] = l;
      signal[2 * i + 1] = r;
      double m = (double(l) + r) * .5, s = (double(l) - r) * .5;
      exact += SpectrumBin{double(l) * l, double(r) * r, m * m, s * s}.scaled(1. / n);
    }
    SpectrumAnalysis analysis;
    for (int i = 0; i < n; i += 57)
      analysis.append(signal.data() + 2 * i, static_cast<std::size_t>(std::min(57, n - i)));
    const auto raw = analysis.finish();
    const auto quiet = analysis.finish(-10);
    CHECK(raw.frames == n);
    CHECK(raw.bands.size() == 13);
    SpectrumBin sum;
    double start = 0;
    for (const auto& band : raw.bands) {
      CHECK(band.lowHz == start);
      start = band.highHz;
      sum += band.energy;
    }
    CHECK(start == 24000.);
    for (auto mode : {SpectrumChannel::Mid, SpectrumChannel::Side, SpectrumChannel::Stereo, SpectrumChannel::Left,
                      SpectrumChannel::Right}) {
      near(sum.power(mode), exact.power(mode), 1e-12);
      near(raw.total.power(mode), exact.power(mode), 1e-12);
      near(quiet.total.power(mode), .1 * exact.power(mode), 1e-12);
    }
    CHECK_THROWS(analysis.append(nullptr, 0));
    CHECK_THROWS(analysis.finish(std::numeric_limits<double>::infinity()));
  }
}

TEST_CASE("studio spectrum: tap isolates selected points, generation changes and broken continuity") {
  SpectrumWindow view;
  SpectrumTap tap;
  CHECK(tap.request().scope == -1);
  CHECK_THROWS(tap.listen(kScopeCount, SpectrumPoint::BeforeEq));
  const auto tag = tap.listen(kDelayScope, SpectrumPoint::AfterEq);
  const auto first = tap.request();
  REQUIRE(first.id == tag);
  REQUIRE(first.matches(kDelayScope, SpectrumPoint::AfterEq));
  CHECK_FALSE(first.matches(kReverbScope, SpectrumPoint::AfterEq));
  CHECK_FALSE(first.matches(kDelayScope, SpectrumPoint::Output));
  std::array<float, kBlockSize> l{}, r{};
  l.fill(.5f);
  auto send = [&](int n) {
    for (int i = 0; i < n; ++i) tap.capture(tap.request(), l.data(), r.data());
  };
  constexpr int blocks = kSpectrumSize / kBlockSize;
  send(blocks - 1);
  CHECK_FALSE(view.update(tap));
  send(1);
  REQUIRE(view.update(tap));
  near(view.bins()[0].left, .25);
  near(view.elapsed(), double(kSpectrumSize) / kSampleRate);
  send(300);
  CHECK(view.update(tap));
  send(1);
  CHECK_FALSE(view.update(tap));
  CHECK(view.gaps() == 1);
  CHECK(view.buffered() == kBlockSize);
  near(view.bins()[0].left, 0);
  CHECK(tap.listen(kDelayScope, SpectrumPoint::AfterEq) != tag);
  tap.capture(first, l.data(), r.data());
  CHECK_FALSE(view.update(tap));
  CHECK(view.buffered() == 0);
  CHECK(view.gaps() == 0);
  send(blocks);
  REQUIRE(view.update(tap));
  tap.stop();
  tap.capture(first, l.data(), r.data());
  CHECK_FALSE(tap.pop().has_value());
  CHECK_FALSE(view.update(tap));
  near(view.bins()[0].left, 0);
}
