#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <numbers>

#include "engine/engine.h"
#include "studio/clip_clock.h"
#include "studio/timeline.h"

namespace ion {
// Tables are initialized on the thread that compiles a timeline. Every clip
// at a given downsampling ratio shares one table. The audio callback neither
// allocates nor enters the initialization path. Exact-rate clips bypass it.
struct ClipKernel {
  static constexpr int taps = 48;
  static constexpr int phases = 512;
  static constexpr int pre = taps / 2 - 1;
  std::array<std::array<float, taps>, phases + 1> weights;

  void prepare(double cutoff) {
    constexpr auto pi = std::numbers::pi;
    for (int p = 0; p <= phases; ++p) {
      auto& row = weights[p];
      double sum = 0;
      for (int n = 0; n < taps; ++n) {
        const double x = n - pre - static_cast<double>(p) / phases;
        const double window = .42 + .5 * std::cos(2 * pi * x / taps) + .08 * std::cos(4 * pi * x / taps);
        const double sinc = x == 0 ? cutoff : std::sin(pi * x * cutoff) / (pi * x);
        row[n] = static_cast<float>(sinc * window);
        sum += row[n];
      }
      for (auto& v : row) v /= static_cast<float>(sum);
    }
  }

  static constexpr int last = 72;
  static std::array<ClipKernel, last + 1> bank;
  static int index(double rate) noexcept {
    return std::clamp(static_cast<int>(std::ceil(12 * std::log2(std::max(1., rate)) - 1e-10)), 0, last);
  }
  static const ClipKernel* prepareIndex(int step) {
    static std::array<std::once_flag, last + 1> ready;
    std::call_once(ready[step], [step] { bank[step].prepare(step == 0 ? 1. : .94 * std::exp2(-step / 12.)); });
    return &bank[step];
  }
  static const ClipKernel* forRate(double rate) { return rate == 1 ? nullptr : prepareIndex(index(rate)); }
  static void prepareClockRates() {
    static std::once_flag ready;
    std::call_once(ready, [] {
      for (int i = 0; i <= last; ++i) prepareIndex(i);
    });
  }
  // Clocked Fit can visit any rate. The timeline compiler precomputes the
  // complete bank for that mode. Here a unity-rate read may be fractional.
  static const ClipKernel* clockRate(double rate) noexcept { return &bank[index(rate)]; }
};

std::array<ClipKernel, ClipKernel::last + 1> ClipKernel::bank{};

namespace {
// A moved slice can start before its hidden parent would fit in the pattern.
// Extrapolate just that hidden part using this occurrence's grid and groove.
int64_t atRow(const Timeline& t, int first, double local) {
  if (first < 0) {
    if (local >= 0) return t.frameAt(std::min<double>(t.count(), local));
    first = 0;
  }
  const auto& r = t.rows[first];
  if (local >= 0) return t.frameAt(std::min<double>(r.end, first + local));
  const double unit = 60. * kSampleRate / (r.bpm * t.rowsPerBeat);
  const auto i = static_cast<int>(std::floor(local));
  const double swing = (t.rows[first + 1].tick - r.tick) * t.rowsPerBeat / 24. - 1;
  const double offset = i % 2 ? swing : 0.;
  const double fraction = (local - i) * (1 + (i % 2 ? -swing : swing));
  return r.frame + std::llround((i + offset + fraction) * unit);
}

// Exact tracker rows expressed as pulse positions. In particular, avoid
// losing sub-row cuts to nominal sample rounding before the clock arrives.
double pulseAtRow(const Timeline& t, int first, double row) {
  if (first < 0) {
    if (row >= t.count()) return t.rows[t.count()].tick;
    if (row >= 0) {
      const int i = static_cast<int>(row);
      return std::lerp(t.rows[i].tick, t.rows[i + 1].tick, row - i);
    }
    first = 0;
  }
  const auto& r = t.rows[first];
  if (row >= r.end - first) return t.rows[r.end].tick;
  if (row >= 0) {
    const auto i = static_cast<int>(row);
    const auto& a = t.rows[first + i];
    return std::lerp(a.tick, t.rows[first + i + 1].tick, row - i);
  }
  const auto i = static_cast<int>(std::floor(row));
  const double swing = (t.rows[first + 1].tick - r.tick) * t.rowsPerBeat / 24. - 1.;
  const double local = i + (i % 2 ? swing : 0.) + (row - i) * (i % 2 ? 1 - swing : 1 + swing);
  return r.tick + 24. * local / t.rowsPerBeat;
}

double bpmAt(const Timeline& t, int first, double row) {
  if (first < 0) first = static_cast<int>(std::clamp<double>(row, 0, t.count() - 1));
  return t.rows[first].bpm;
}

inline void interpolate(const float* l, const float* r, const AudioRegion& c, const ClipKernel* kernel, double position,
                        float& a, float& b) noexcept {
  const auto x = static_cast<int64_t>(position);
  if (!kernel) {
    a = l[x];
    b = r[x];
    return;
  }
  const auto phase = static_cast<int>((position - static_cast<double>(x)) * ClipKernel::phases + .5);
  const auto& coeff = kernel->weights[phase];
  int64_t base = x - ClipKernel::pre;
  a = b = 0;
  if (base >= 0 && base + ClipKernel::taps <= c.samples) {
    for (int n = 0; n < ClipKernel::taps; ++n) {
      a += l[base + n] * coeff[n];
      b += r[base + n] * coeff[n];
    }
    return;
  }
  // Never leak data from outside the chosen region. Loops interpolate
  // through the seam, even for source windows shorter than the filter.
  for (int n = 0; n < ClipKernel::taps; ++n) {
    auto i = base + n;
    if (i < 0 || i >= c.samples) {
      if (!c.loop) continue;
      i %= c.samples;
      if (i < 0) i += c.samples;
    }
    a += l[i] * coeff[n];
    b += r[i] * coeff[n];
  }
}
}  // namespace

std::optional<StretchCopy> stretchCopy(const Clip& c, double bpm, const Sample& source) {
  if (c.mode != ClipMode::Stretch || c.beats <= 0 || bpm <= 0) return {};
  StretchCopy copy;
  copy.first = std::llround(c.offset * kSampleRate);
  if (copy.first < 0 || copy.first >= source.frames) return {};
  copy.samples = source.frames - copy.first;
  if (c.span > 0) copy.samples = std::min(copy.samples, static_cast<int64_t>(std::llround(c.span * kSampleRate)));
  copy.frames = std::llround(c.beats * 60 / bpm * kSampleRate);
  copy.pitch = c.pitch;
  constexpr int64_t kMost = 300LL * kSampleRate;
  if (copy.samples < 480 || copy.frames < 480 || copy.samples > kMost || copy.frames > kMost ||
      copy.samples > copy.frames * 16 || copy.frames > copy.samples * 16)
    return {};
  const double ratio = static_cast<double>(copy.samples) / static_cast<double>(copy.frames);
  if (std::abs(ratio - 1) < 0.001 && c.pitch == 0) return {};
  copy.name = "stretch\x1f" + c.file + "\x1f" + std::to_string(copy.first) + "\x1f" + std::to_string(copy.samples) + "\x1f" +
              std::to_string(copy.frames) + "\x1f" + std::to_string(copy.pitch);
  return copy;
}

std::optional<AudioRegion> clipRegion(const Timeline& t, int first, const Clip& c, std::shared_ptr<const Sample> sample,
                                      std::vector<ClockRegion>* clockRegions) {
  if (!sample || sample->frames < 1 || first < -1 || first >= t.count() || !t.count()) return {};
  const int64_t input = std::llround(c.offset * kSampleRate);
  if (input < 0 || input >= sample->frames) return {};
  int64_t span = sample->frames - input;
  if (c.span > 0) span = std::min(span, static_cast<int64_t>(std::llround(c.span * kSampleRate)));
  if (span <= 0) return {};
  const auto start = atRow(t, first, c.row);
  const auto crop = atRow(t, first, c.row + c.length);
  const auto origin = atRow(t, first, c.row - c.trimIn);
  auto limit = atRow(t, first, c.row + c.length + c.trimOut);
  if (crop <= start || limit <= origin) return {};
  // Without its remade copy, a Stretch clip follows the tempo by changing speed.
  const bool stretch = c.mode == ClipMode::Stretch && c.beats > 0;
  const bool loop = c.mode == ClipMode::Loop || stretch;
  const bool fit = c.mode == ClipMode::Fit;
  const double speed = fit ? static_cast<double>(span) / static_cast<double>(limit - origin)
                       : stretch
                           ? static_cast<double>(span) / (c.beats * 60 / bpmAt(t, first, c.row) * kSampleRate)
                           : std::exp2(static_cast<double>(c.pitch) / 12.);
  if (!loop && !fit) {
    const auto available = static_cast<int64_t>(std::ceil(static_cast<double>(span) / speed));
    limit = std::min(limit, origin + available);
  }
  const auto end = std::min(crop, limit);
  const auto fadeStart = atRow(t, first, c.row - c.carryIn);
  const auto fadeEnd = std::min(limit, atRow(t, first, c.row + c.length + c.carryOut));
  AudioRegion source{start,
                     end,
                     c.track,
                     std::move(sample),
                     crop,
                     origin,
                     limit,
                     input,
                     span,
                     fadeStart,
                     fadeEnd,
                     speed,
                     loop,
                     c.reverse,
                     fit,
                     std::pow(10.f, c.gain / 20.f),
                     c.fadeIn * 48,
                     c.fadeOut * 48,
                     ClipKernel::forRate(speed)};
  source.songClip = first < 0;
  source.inCurve = c.inCurve;
  source.outCurve = c.outCurve;
  if (clockRegions) {
    if (fit) ClipKernel::prepareClockRates();
    const auto tick = [&](double row) { return pulseAtRow(t, first, row); };
    clockRegions->push_back({source, tick(c.row), tick(c.row + c.length), tick(c.row - c.trimIn),
                             tick(c.row + c.length + c.trimOut), tick(c.row - c.carryIn),
                             tick(c.row + c.length + c.carryOut)});
  }
  // A trimmed clip may begin beyond the internal source end but become
  // audible at a faster external tempo, so retain it in the pulse map.
  if (end <= start) return {};
  return source;
}

double AudioRegion::position(double frame) const noexcept {
  const auto width = static_cast<double>(samples);
  if (loop) {
    auto phase = std::fmod((frame - static_cast<double>(origin)) * speed, width);
    if (reverse) phase = width - 1 - phase;
    return phase < 0 ? phase + width : phase;
  }
  const double diff = reverse ? static_cast<double>(limit - 1) - frame : frame - static_cast<double>(origin);
  return diff * speed;
}

namespace {
inline float fade(float ratio, FadeCurve curve) noexcept {
  if (ratio <= 0.f) return 0;
  if (ratio >= 1.f) return 1;
  if (curve == FadeCurve::Power) return std::sin(ratio * (std::numbers::pi_v<float> * .5f));
  if (curve == FadeCurve::Smooth) return ratio * ratio * (3.f - 2.f * ratio);
  return ratio;
}
}  // namespace
float AudioRegion::level(double frame) const noexcept {
  float value = gain;
  if (fadeIn > 0) value *= fade(static_cast<float>(frame - static_cast<double>(fadeStart)) / fadeIn, inCurve);
  if (fadeOut > 0) value *= fade(static_cast<float>(static_cast<double>(fadeEnd - 1) - frame) / fadeOut, outCurve);
  return value;
}

void AudioRegion::add(float* left, float* right, int64_t frame, int frames) const noexcept {
  const auto* l = sample->channel(0) + first;
  const auto* r = sample->channel(sample->channels - 1) + first;
  for (int64_t f = std::max(start, frame); f < std::min(end, frame + frames); ++f) {
    const auto pos = position(static_cast<double>(f));
    if (pos < 0 || pos >= static_cast<double>(samples)) continue;
    float a, b;
    interpolate(l, r, *this, kernel, pos, a, b);
    const auto amp = level(static_cast<double>(f));
    left[f - frame] += a * amp;
    right[f - frame] += b * amp;
  }
}

void ClockRegion::add(float* left, float* right, const ClipClock& clock, double pulse, int64_t frame,
                      int frames) const noexcept {
  const auto& c = source;
  const auto& now = clock.current();
  const auto zero = clock.at(origin - pulse, originPin);
  const auto in = clock.at(fadeStart - pulse, fadePin).frame;
  auto out = clock.at(fadeEnd - pulse).frame;
  const auto* l = c.sample->channel(0) + c.first;
  const auto* r = c.sample->channel(c.sample->channels - 1) + c.first;
  const double width = static_cast<double>(c.samples);
  const ClipKernel* kernel = c.kernel;
  int freeze = frames;
  double advancement = c.speed;
  double startPosition = static_cast<double>(frame - zero.frame) * advancement;
  if (c.fit) {
    // Tie the fitted phase to the *hidden* parent. Both sides of every
    // split read the same position, even across plan changes and swing.
    // Beyond two predicted intervals an extreme tempo step would make
    // the next pulse jump back in the source. Hold at that boundary.
    const double untilHold = (2. - now.error) / now.step - static_cast<double>(frame - now.frame);
    freeze = std::clamp(static_cast<int>(std::ceil(untilHold)), 0, frames);
    const double extent = limit - origin;
    const double denominator = std::max(extent * .5, extent - zero.error);
    const double elapsed =
        pulse - origin - zero.error + std::min(2., now.error + static_cast<double>(frame - now.frame) * now.step);
    advancement = width * now.step / denominator;
    startPosition = width * elapsed / denominator;
    kernel = ClipKernel::clockRate(advancement);
    if (c.reverse) {
      startPosition = width - startPosition - advancement;
      advancement = -advancement;
    }
  } else if (c.loop) {
    if (c.reverse) {
      advancement = -advancement;
      startPosition = width - 1. - startPosition;
    }
  } else {
    // Once reads at the chosen pitch. Anchor a reversed source window at
    // its start instead of moving its read head on every tempo update.
    auto available = static_cast<int64_t>(std::ceil(width / c.speed));
    if (c.reverse) {
      available = std::min(available, static_cast<int64_t>(std::llround((limit - origin) * zero.period)));
      startPosition = static_cast<double>(available - 1 - (frame - zero.frame)) * c.speed;
      advancement = -advancement;
    }
    out = std::min(out, zero.frame + available);
  }
  for (int i = 0; i < frames; ++i) {
    double pos = startPosition + std::min(i, freeze) * advancement;
    if (c.loop) {
      pos = std::fmod(pos, width);
      if (pos < 0) pos += width;
    } else if (c.fit) {
      // A late pulse holds at the edge of the source, never outside it.
      pos = std::clamp(pos, 0., std::nextafter(width, 0.));
    }
    if (pos < 0 || pos >= width) continue;
    float a, b;
    interpolate(l, r, c, kernel, pos, a, b);
    float gain = c.gain;
    if (c.fadeIn > 0) gain *= fade(static_cast<float>(frame + i - in) / c.fadeIn, c.inCurve);
    if (c.fadeOut > 0) gain *= fade(static_cast<float>(out - 1 - frame - i) / c.fadeOut, c.outCurve);
    left[i] += a * gain;
    right[i] += b * gain;
  }
}
}  // namespace ion
