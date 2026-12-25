#include <dlfcn.h>
#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <random>
#include <vector>

#include "studio/loudness_range.h"
#include "studio/meter.h"

using namespace ion;
namespace {
double fullRange(std::vector<double> values) {
  const auto db = [](double power) { return -.691 + 10. * std::log10(power); };
  std::erase_if(values, [&](double p) { return !(p > 0) || db(p) < -70.; });
  if (values.empty()) return -1;
  const double average = std::accumulate(values.begin(), values.end(), 0.) / static_cast<double>(values.size());
  std::erase_if(values, [&](double p) { return db(p) < db(average) - 20.; });
  std::sort(values.begin(), values.end());
  auto percentile = [&](double f) {
    return db(values[static_cast<size_t>(std::llround(f * static_cast<double>(values.size() - 1)))]);
  };
  return percentile(.95) - percentile(.10);
}
}  // namespace

TEST_CASE("studio loudness: bounded range estimator agrees with full sorted short-term samples") {
  LoudnessRange range;
  range.push(0.);
  range.push(1e-20);
  CHECK(range.value() == -1);
  std::mt19937 random(100);
  std::vector<double> reference;
  for (int i = 0; i < 8000; i++) {
    double dB = static_cast<double>(random() % 663) * .1 - 74.;
    auto power = std::pow(10., (dB + .691) * .1);
    reference.push_back(power);
    range.push(power);
    if (i % 113 == 0) CHECK(std::abs(range.value() - fullRange(reference)) < .001);
  }
  range.reset();
  CHECK(range.value() == -1);
  range.push(.125);
  CHECK(range.value() == doctest::Approx(0));
}

TEST_CASE("studio loudness: wide two-channel test levels, relative gating and metering reset") {
  ProgrammeMeter meter;
  // Compare levels with the local libebur128 runtime where available.
  void* lib = dlopen("libebur128.so.1", RTLD_LAZY);
  using State = void*;
  auto symbol = [&](const char* name) { return lib ? dlsym(lib, name) : nullptr; };
  auto init = reinterpret_cast<State (*)(unsigned int, unsigned long, int)>(symbol("ebur128_init"));
  auto feed = reinterpret_cast<int (*)(State, const float*, std::size_t)>(symbol("ebur128_add_frames_float"));
  auto read = reinterpret_cast<int (*)(State, double*)>(symbol("ebur128_loudness_range"));
  auto close = reinterpret_cast<void (*)(State*)>(symbol("ebur128_destroy"));
  State other = init && feed && read && close ? init(2, 48000, 11) : nullptr;
  std::array<float, 9600> block{};
  uint32_t seed = 1;
  for (int window = 0; window < 800; ++window) {
    // Pseudorandom calibration samples only. Third level falls below the
    // relative gate. The retained plateaus are fifteen dB apart.
    const double db = window < 200 ? -20. : window < 400 ? -35. : window < 600 ? -58. : -20.;
    const double gain = std::pow(10., db / 20.);
    for (auto& sample : block) {
      seed = seed * 1664525u + 1013904223u;
      sample = static_cast<float>(gain * (static_cast<double>(seed) / 2147483648. - 1));
    }
    for (size_t i = 0; i < block.size(); i += 2) meter.push(block[i], block[i + 1]);
    if (other) REQUIRE(feed(other, block.data(), 4800) == 0);
    if (window == 28) CHECK(meter.range() == -1);
  }
  CHECK(std::abs(meter.range() - 15.f) < .6);
  CHECK(std::abs(meter.finalRange() - 15.f) < .6);
  if (other) {
    double reference = 0;
    REQUIRE(read(other, &reference) == 0);
    CHECK(std::abs(meter.range() - reference) < .25);
    close(&other);
  }
  if (lib) dlclose(lib);
  CHECK(meter.maxMomentary() >= meter.maxShortTerm());
  CHECK(meter.maxShortTerm() > meter.integrated());
  MasterReadings readout;
  meter.publish(readout);
  CHECK(readout.range.load() == meter.range());
  CHECK(readout.maxShortTerm.load() == meter.maxShortTerm());
  meter.reset();
  CHECK(meter.range() == -1.f);
  CHECK(meter.maxMomentary() == -120.f);
  CHECK(meter.maxShortTerm() == -120.f);
}

TEST_CASE("studio loudness: intersample peak delay is accounted for even at the end of a file") {
  ProgrammeMeter m;
  for (int i = 0; i < 11000; ++i) m.push(0, 0);
  m.push(0, .8f);
  m.push(0, .8f);
  CHECK(m.samplePeakFrame() == 11000);
  m.flushPeaks();
  CHECK(m.truePeak() > .9f);
  CHECK(m.truePeakFrame() == doctest::Approx(11000.5));
  CHECK(m.samplePeakFrame() == 11000);
  CHECK(m.range() == -1);
  m.reset();
  CHECK(m.truePeak() == 0);
  CHECK(m.truePeakFrame() == 0.);
}

#include "engine/fx/effects.h"
#include "studio/monitor.h"

TEST_CASE("studio monitor: mono side and isolated channels ramp independently of callback size") {
  OutputMonitor monitor;
  std::array<float, 514> data{};
  auto input = [&](int n) {
    for (int i = 0; i < n; ++i) {
      data[2 * i] = .5f;
      data[2 * i + 1] = -.25f;
    }
    monitor.apply(data.data(), static_cast<size_t>(n));
  };
  input(257);
  CHECK(data.front() == .5f);
  CHECK(data.back() == -.25f);
  monitor.select(Listen::Mono);
  input(16);
  CHECK(data[0] > .49f);
  input(224);
  CHECK(data[446] == .125f);
  CHECK(data[447] == .125f);
  for (auto [mode, expected] :
       {std::pair{Listen::Left, .5f}, std::pair{Listen::Right, -.25f}, std::pair{Listen::Side, .375f}}) {
    monitor.select(mode);
    input(257);
    CHECK(data[512] == expected);
    CHECK(data[513] == expected);
    CHECK(*std::max_element(data.begin(), data.end()) < .5001f);
    CHECK(*std::min_element(data.begin(), data.end()) > -.2501f);
  }
  monitor.dim(true);
  input(257);
  CHECK(data[513] == doctest::Approx(.375f * .12589254f));
  monitor.reset();
  input(257);
  CHECK(data[512] == .5f);
  CHECK(data[513] == -.25f);
}

TEST_CASE("studio monitor: limiter reports the worst attenuation in each block") {
  Limiter limit;
  limit.configure(-9.f, 10.f);
  std::array<float, 512> left{}, right{};
  right[4] = 1;
  limit.process(left.data(), right.data(), right.size());
  CHECK(limit.ceiling() == doctest::Approx(faderGain(-9)));
  CHECK(limit.peakReduction() == doctest::Approx(9).epsilon(.001));
  CHECK(limit.peakReduction() > limit.reduction() + 1.f);
  CHECK(limit.peakOffset() >= 4);
  CHECK(limit.peakOffset() <= 4 + Limiter::kLookahead);
  CHECK(right[4 + Limiter::kLookahead] == doctest::Approx(faderGain(-9)));
  limit.reset();
  CHECK(limit.peakReduction() == 0.f);
}
