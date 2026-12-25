#include "engine/fx/dynamics.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "engine/engine.h"

namespace ion {
namespace {
constexpr float sr = static_cast<float>(kSampleRate);
constexpr float fine = 1.f / 120.f, coarse = 1.f / 16.f;
constexpr double butterworth = std::numbers::sqrt2;
const char* const shapes[] = {"Bell", "Low shelf", "Hi shelf", "Wide"};
const char* const target[] = {"Stereo", "Mid", "Side", "Left", "Right"};
const char* const source[] = {"Self",    "Track 1", "Track 2", "Track 3", "Track 4",
                              "Track 5", "Track 6", "Track 7", "Track 8"};
const char* const detectors[] = {"Peak", "RMS"};

constexpr ParamInfo frequency(const char* key, const char* label, float lo, float hi, float v) {
  return {key, label, lo, hi, v, Curve::Log, Unit::Hz, fine, coarse};
}
constexpr ParamInfo dbParam(const char* key, const char* label, float lo, float hi, float v) {
  return {key, label, lo, hi, v, Curve::Linear, Unit::Db, .25f, 2};
}
constexpr ParamInfo threshold(const char* key, const char* label, float v) {
  return dbParam(key, label, -72, 0, v);
}
constexpr ParamInfo ratio(const char* key, const char* label, float v) {
  return {key, label, 1, 20, v, Curve::Log, Unit::Ratio, fine, coarse};
}
constexpr ParamInfo timing(const char* key, const char* label, float lo, float hi, float v) {
  return {key, label, lo, hi, v, Curve::Log, Unit::Ms, fine, coarse};
}
const ParamInfo keyParam{"key", "Sidechain", 0, 8, 0, Curve::Choice, Unit::None, 1, 1, source};
const ParamInfo stereoParam{"target", "Process", 0, 4, 0, Curve::Choice, Unit::None, 1, 1, target};
const ParamInfo detectorParam{"detector", "Detector", 0, 1, 0, Curve::Choice, Unit::None, 1, 1, detectors};
const ParamInfo mixParam{"mix", "Mix", 0, 1, 1, Curve::Linear, Unit::Percent, .01f, .1f};
constexpr auto outputParam = dbParam("output", "Output", -18, 12, 0);
constexpr auto kneeParam = dbParam("knee", "Knee", 0, 24, 6);
static_assert(DynamicEq::kParamCount < kInsertStride && Multiband::kParamCount < kInsertStride &&
              Transient::kParamCount < kInsertStride);
const std::array<ParamInfo, DynamicEq::kParamCount> dynEq{
    {{"shape", "Shape", 0, 3, 0, Curve::Choice, Unit::None, 1, 1, shapes},
     frequency("frequency", "Frequency", 20, 20000, 3500),
     {"q", "Q", .3f, 16, 1.4f, Curve::Log, Unit::None, fine, coarse},
     dbParam("gain", "Static gain", -12, 12, 0),
     dbParam("range", "Range", -18, 12, -4),
     threshold("threshold", "Threshold", -24),
     ratio("ratio", "Ratio", 3),
     timing("attack", "Attack", .05f, 200, 3),
     timing("release", "Release", 5, 2000, 110),
     kneeParam,
     stereoParam,
     detectorParam,
     keyParam,
     mixParam}};
const std::array<ParamInfo, Multiband::kParamCount> multi{
    {frequency("low_cut", "Low split", 40, 750, 160), frequency("high_cut", "High split", 1000, 14000, 3200),
     threshold("low_threshold", "Low thr", -18), ratio("low_ratio", "Low ratio", 2),
     dbParam("low_gain", "Low gain", -18, 12, 0), threshold("mid_threshold", "Mid thr", -18),
     ratio("mid_ratio", "Mid ratio", 2), dbParam("mid_gain", "Mid gain", -18, 12, 0),
     threshold("high_threshold", "High thr", -18), ratio("high_ratio", "High ratio", 2),
     dbParam("high_gain", "High gain", -18, 12, 0), dbParam("range", "Max cut", 0, 24, 6),
     timing("attack", "Attack", .1f, 200, 15), timing("release", "Release", 10, 2000, 180), kneeParam, detectorParam,
     keyParam, mixParam, outputParam}};
const std::array<ParamInfo, Transient::kParamCount> shaper{
    {dbParam("attack", "Attack", -18, 12, 3), dbParam("sustain", "Sustain", -18, 12, 0),
     timing("time", "Focus", 2, 100, 20), timing("recovery", "Recovery", 30, 1000, 130),
     threshold("floor", "Floor", -52), frequency("low_cut", "Key low", 20, 800, 30),
     frequency("high_cut", "Key high", 1500, 20000, 18000), stereoParam, keyParam, mixParam, outputParam}};
}  // namespace
std::span<const ParamInfo> DynamicEq::paramTable() {
  return dynEq;
}
std::span<const ParamInfo> Multiband::paramTable() {
  return multi;
}
std::span<const ParamInfo> Transient::paramTable() {
  return shaper;
}

namespace {
float gain(float db) {
  return std::exp2(.166096404744368f * db);
}
float level(float x) {
  return 6.020599913f * std::log2(std::max(1.e-6f, x));
}
double warped(float hz) {
  return std::tan(std::numbers::pi * hz / sr);
}
float speed(float ms) {
  return -std::expm1(-1000.f / (sr * ms));
}
float over(float in, float thresholdDb, float ratioVal, float knee, float limit) {
  const float x = in - thresholdDb;
  const float excess = x <= -.5f * knee ? 0 : x >= .5f * knee ? x : (x + .5f * knee) * (x + .5f * knee) / (2 * knee);
  return std::min(limit, excess * (1.f - 1.f / ratioVal));
}
float amplitude(float l, float r) {
  return std::max(std::abs(l), std::abs(r));
}
float follower(float state, float sample, float up, float down) {
  return state + (sample - state) * (sample > state ? up : down);
}
constexpr double glide = .008;
void listenKey(float& l, float& r, int choice) {
  switch (choice) {
    case DynamicEq::Mid:
      l = r = .5f * (l + r);
      break;
    case DynamicEq::Side:
      l = r = .5f * (l - r);
      break;
    case DynamicEq::Left:
      r = l;
      break;
    case DynamicEq::Right:
      l = r;
      break;
    default:
      break;
  }
}
// Work on the wet-minus-dry contributions so an unmodified component is
// bit-identical at zero range. Isolate the desired M/S or L/R component.
void add(float& l, float& r, float dl, float dr, int choice, float mix) {
  if (choice == DynamicEq::Mid) dl = dr = .5f * (dl + dr);
  if (choice == DynamicEq::Side) {
    dl = .5f * (dl - dr);
    dr = -dl;
  }
  if (choice == DynamicEq::Left) dr = 0;
  if (choice == DynamicEq::Right) dl = 0;
  l += mix * dl;
  r += mix * dr;
}
}  // namespace

namespace dynamics {
Filter::Outputs Filter::run(float x, double g, double k) {
  // State-variable low, unity-centre band and high outputs. Keep double
  // integrator state for narrow resonators at low corner frequencies.
  const double band = (z1 + g * (x - z2)) / (1. + g * (g + k));
  const double low = z2 + g * band;
  z1 = 2 * band - z1;
  z2 = 2 * low - z2;
  return {static_cast<float>(low), static_cast<float>(k * band), static_cast<float>(x - k * band - low)};
}
std::array<float, 2> Split::run(float x, double g) {
  const auto f = first.run(x, g, butterworth);
  return {low.run(f.low, g, butterworth).low, high.run(f.high, g, butterworth).high};
}
std::array<float, 3> Bands::run(float x, double g1, double g2) {
  // Linkwitz-Riley 4th order. The sum of either split is an all-pass,
  // x - 2*band. Apply the upper split's phase to the low branch as well.
  auto a = bottom.run(x, g1);
  auto b = top.run(a[1], g2);
  return {a[0] - 2 * match.run(a[0], g2, butterworth).band, b[0], b[1]};
}

float Detector::read(float l, float r, bool rms) {
  const float in = amplitude(l, r);
  peak = std::max(peak * .99739922f, in);     // 8 ms decay
  power += .0020811647f * (in * in - power);  // 10 ms mean square, linked
  const float detected = rms ? std::sqrt(std::max(0.f, power)) : peak;
  meter = std::max(detected, meter * .99986112f);  // 150 ms display decay
  return level(detected);
}
float Detector::smooth(float desired, float attack, float release) {
  action = follower(action, desired, attack, release);
  return action;
}

Processor::Processor(std::span<const ParamInfo> params) : params_(params) {
  for (std::size_t i = 0; i < params.size(); ++i) v_[i] = p_[i] = params[i].def;
}
void Processor::setParam(int index, float value) {
  if (index < 0 || index >= static_cast<int>(params_.size()) || !std::isfinite(value)) return;
  const auto& pi = params_[index];
  p_[index] = std::clamp(value, pi.min, pi.max);
}
float Processor::smooth(int i) {
  return v_[i] += .008f * (p_[i] - v_[i]);
}
void Processor::resetValues() {
  v_ = p_;
  meter_ = {};
}
float Processor::reduction() const {
  return std::max({0.f, -meter_.changes[0], -meter_.changes[1], -meter_.changes[2]});
}
int Processor::memoryBlocks() const {
  // A detector fed by another track must be warm even during silent gaps
  // in the destination. Let tails and long releases decay before sleeping.
  if (keyTrack() >= 0) return 1 << 21;
  for (std::size_t i = 0; i < 3; ++i)
    if (std::abs(meter_.changes[i]) > .001f || meter_.levels[i] > -100.f) return 1 << 21;
  return 24;
}
}  // namespace dynamics

DynamicEq::DynamicEq() : Processor(paramTable()) {
  reset();
}
void DynamicEq::reset() {
  resetValues();
  detector_ = {};
  analysis_ = {};
  eq_ = {};
  g_ = warped(p_[kFrequency]);
  lastKey_ = keyTrack();
}
void DynamicEq::processKeyed(float* l, float* r, std::size_t frames, const float* kl, const float* kr, EffectTap* tap) {
  const int shape = choice(kShape), channel = choice(kTarget);
  const bool external = kl && kr;
  const bool rms = choice(kDetector) != 0;
  const double desired = warped(p_[kFrequency]);
  const float attack = speed(p_[kAttack]), release = speed(p_[kRelease]);
  if (lastKey_ != keyTrack()) {
    analysis_ = {};
    lastKey_ = keyTrack();
  }
  for (std::size_t i = 0; i < frames; ++i) {
    g_ += glide * (desired - g_);
    const double k = 1. / smooth(kQ);
    auto pick = [&](int ch, float x) {
      auto y = analysis_[ch].run(x, g_, k);
      return shape == LowShelf ? y.low : shape == HighShelf ? y.high : y.band;
    };
    float keyL = pick(0, external ? kl[i] : l[i]), keyR = pick(1, external ? kr[i] : r[i]);
    if (!external) listenKey(keyL, keyR, channel);
    if (tap) {
      tap->left[i] = keyL;
      tap->right[i] = keyR;
    }
    const float db = detector_.read(keyL, keyR, rms);
    const float range = smooth(kRange);
    const float amount = over(db, p_[kThreshold], p_[kRatio], p_[kKnee], std::abs(range));
    const float change = std::copysign(std::min(std::abs(range), detector_.smooth(amount, attack, release)), range);
    const float factor = gain(smooth(kGain) + change);
    const float a = std::sqrt(factor);
    const double shift = std::sqrt(a);
    auto delta = [&](int ch, float x) {
      if (shape == Wide) return x * (factor - 1);
      if (shape == Bell) return eq_[ch].run(x, g_, k).band * (factor - 1);
      // Reciprocal low and high shelves. Keep the centre at the configured
      // frequency as gain moves. Detector Q is independent of shelf slope.
      const auto y = eq_[ch].run(x, shape == LowShelf ? g_ / shift : g_ * shift, butterworth);
      return (factor - 1) * (shape == LowShelf ? y.low : y.high) + (a - 1) * y.band;
    };
    add(l[i], r[i], delta(0, l[i]), delta(1, r[i]), channel, smooth(kMix));
    meter_.changes[0] = change;
  }
  meter_.levels[0] = level(detector_.meter);
}

Multiband::Multiband() : Processor(paramTable()) {
  reset();
}
void Multiband::reset() {
  resetValues();
  bands_ = {};
  keyed_ = {};
  detector_ = {};
  g1_ = warped(p_[kLowCut]);
  g2_ = warped(p_[kHighCut]);
  lastKey_ = keyTrack();
}
void Multiband::processKeyed(float* l, float* r, std::size_t frames, const float* kl, const float* kr, EffectTap* tap) {
  const bool external = kl && kr;
  const bool rms = choice(kDetector) != 0;
  const double desired1 = warped(p_[kLowCut]), desired2 = warped(p_[kHighCut]);
  const float attack = speed(p_[kAttack]), release = speed(p_[kRelease]);
  if (lastKey_ != keyTrack()) {
    keyed_ = {};
    lastKey_ = keyTrack();
  }
  for (std::size_t i = 0; i < frames; ++i) {
    g1_ += glide * (desired1 - g1_);
    g2_ += glide * (desired2 - g2_);
    const auto left = bands_[0].run(l[i], g1_, g2_), right = bands_[1].run(r[i], g1_, g2_);
    const auto a = external ? keyed_[0].run(kl[i], g1_, g2_) : left;
    const auto b = external ? keyed_[1].run(kr[i], g1_, g2_) : right;
    float outL = 0, outR = 0;
    const float mix = smooth(kMix), output = gain(smooth(kOutput));
    for (int j = 0; j < 3; ++j) {
      auto& env = detector_[j];
      const int index = kLowThreshold + j * 3;
      const float db = env.read(a[j], b[j], rms);
      const float amount = over(db, p_[index], p_[index + 1], p_[kKnee], p_[kRange]);
      const float change = -env.smooth(amount, attack, release);
      // The uncompressed contribution has the very same crossover phase.
      const float scale = std::lerp(1.f, gain(smooth(index + 2) + change), mix) * output;
      outL += left[j] * scale;
      outR += right[j] * scale;
      if (tap && tap->band == j) {
        tap->left[i] = left[j] * scale;
        tap->right[i] = right[j] * scale;
      }
      meter_.changes[j] = change;
    }
    if (tap && tap->band == 3) {
      tap->left[i] = outL - (left[0] + left[1] + left[2]);
      tap->right[i] = outR - (right[0] + right[1] + right[2]);
    }
    l[i] = outL;
    r[i] = outR;
  }
  for (int j = 0; j < 3; ++j) meter_.levels[j] = level(detector_[j].meter);
}

Transient::Transient() : Processor(paramTable()) {
  reset();
}
void Transient::reset() {
  resetValues();
  fast_ = slow_ = activity_ = meterLevel_ = 0;
  hp_ = {};
  lp_ = {};
  g1_ = warped(p_[kLowCut]);
  g2_ = warped(p_[kHighCut]);
  lastKey_ = keyTrack();
}
void Transient::processKeyed(float* l, float* r, std::size_t frames, const float* kl, const float* kr, EffectTap* tap) {
  const bool external = kl && kr;
  const int channel = choice(kTarget);
  const float rise = speed(p_[kTime]), slowRelease = speed(p_[kRecovery]);
  const float fastRise = speed(.08f), fastRelease = speed(8);
  const float floor = gain(p_[kFloor]);
  const double desired1 = warped(p_[kLowCut]), desired2 = warped(p_[kHighCut]);
  if (lastKey_ != keyTrack()) {
    hp_ = {};
    lp_ = {};
    lastKey_ = keyTrack();
  }
  for (std::size_t i = 0; i < frames; ++i) {
    g1_ += glide * (desired1 - g1_);
    g2_ += glide * (desired2 - g2_);
    auto filter = [&](float x, int ch) {
      const float high = hp_[ch].run(x, g1_, butterworth).high;
      return lp_[ch].run(high, g2_, butterworth).low;
    };
    float keyL = filter(external ? kl[i] : l[i], 0), keyR = filter(external ? kr[i] : r[i], 1);
    if (!external) listenKey(keyL, keyR, channel);
    if (tap) {
      tap->left[i] = keyL;
      tap->right[i] = keyR;
    }
    const float input = amplitude(keyL, keyR);
    fast_ = follower(fast_, input, fastRise, fastRelease);
    slow_ = follower(slow_, fast_, rise, slowRelease);
    const float active = std::clamp((fast_ - floor) / (floor * 3), 0.f, 1.f);
    const float onset = std::clamp((fast_ - slow_) / (fast_ + floor), 0.f, 1.f);
    const float wanted = active * std::lerp(smooth(kSustain), smooth(kAttack), onset);
    activity_ += .10f * (wanted - activity_);
    meterLevel_ = std::max(input, meterLevel_ * .99986112f);
    const float change = gain(activity_) - 1;
    add(l[i], r[i], l[i] * change, r[i] * change, channel, smooth(kMix));
    const float output = gain(smooth(kOutput));
    l[i] *= output;
    r[i] *= output;
  }
  meter_.levels[0] = level(meterLevel_);
  meter_.changes[0] = activity_;
}
}  // namespace ion
