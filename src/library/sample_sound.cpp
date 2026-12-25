#include "library/sample_sound.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <vector>

#include "dsp/fft.h"
#include "library/slicer.h"

namespace ion {
namespace {
constexpr double kRate = 48000;

float decibels(double x) {
  return x > 1e-6 ? static_cast<float>(20 * std::log10(x)) : -120.f;
}

// The normalized square difference (McLeod): 1 at a lag where the signal repeats.
// Gives the lag in samples and how well it repeats there. The window is a multiple of 16.
std::pair<double, double> period(const float* x, int window, int shortest, int longest) {
  std::vector<double> nsdf(static_cast<std::size_t>(longest) + 2);
  double here = 0, there = 0;  // the energy of the window, and of the one a lag later
  for (int i = 0; i < window; ++i) here += static_cast<double>(x[i]) * x[i];
  there = here;
  for (int lag = 1; lag <= longest + 1; ++lag) {
    there += static_cast<double>(x[window + lag - 1]) * x[window + lag - 1] - static_cast<double>(x[lag - 1]) * x[lag - 1];
    float lanes[16] = {};  // sums the compiler can do side by side
    for (int i = 0; i + 16 <= window; i += 16)
      for (int k = 0; k < 16; ++k) lanes[k] += x[i + k] * x[i + k + lag];
    double product = 0;
    for (float v : lanes) product += v;
    const double energy = here + std::max(0.0, there);
    nsdf[lag] = energy > 1e-12 ? 2 * product / energy : 0;
  }
  int from = 1;
  while (from < longest && nsdf[from] > 0) ++from;  // past the peak at lag 0
  // The peaks between the lags: a bright sound's are narrower than a step.
  std::vector<std::pair<double, double>> peaks;
  double best = 0;
  for (int lag = std::max(from, shortest); lag <= longest; ++lag) {
    const double a = nsdf[lag - 1], b = nsdf[lag], c = nsdf[lag + 1], bend = a - 2 * b + c;
    if (b < a || b < c) continue;
    const double at = bend < 0 ? std::clamp(0.5 * (a - c) / bend, -0.5, 0.5) : 0;
    peaks.emplace_back(lag + at, std::min(1.0, b - 0.25 * (a - c) * at));
    best = std::max(best, peaks.back().second);
  }
  if (best <= 0.3) return {0, 0};
  for (const auto& p : peaks)
    if (p.second >= 0.9 * best) return p;
  return {0, 0};
}

void findNote(const std::vector<float>& mono, std::size_t start, SampleSound& s) {
  // An eighth of the rate is plenty for notes and makes long periods cheap.
  constexpr int kStep = 6, kWindow = 1024, kLongest = 320;  // 25 Hz
  std::vector<float> x;
  for (std::size_t i = start; i + kStep <= mono.size() && x.size() < 8000 * 3; i += kStep) {
    float sum = 0;
    for (int k = 0; k < kStep; ++k) sum += mono[i + k];
    x.push_back(sum / kStep);
  }
  struct Heard {
    double note, clarity, energy;
  };
  std::vector<Heard> heard;
  for (std::size_t at = 160; at + kWindow + kLongest + 2 < x.size(); at += 512) {
    double energy = 0;
    for (int i = 0; i < kWindow; ++i) energy += x[at + i] * x[at + i];
    if (energy < 1e-5) continue;
    const auto [lag, clarity] = period(x.data() + at, kWindow, 5, kLongest);
    if (lag > 0) heard.push_back({69 + 12 * std::log2(kRate / kStep / lag / 440), clarity, energy});
  }
  if (heard.empty()) return;
  // The note most of the energy agrees on, within half a semitone.
  double most = 0, note = 0, sure = 0, all = 0;
  for (const auto& h : heard) {
    all += h.energy;
    double weight = 0, sum = 0, clear = 0;
    for (const auto& o : heard) {
      if (std::abs(o.note - h.note) > 0.5) continue;
      const double w = o.energy * o.clarity;
      weight += w;
      sum += w * o.note;
      clear += w * o.clarity;
    }
    if (weight > most) most = weight, note = sum / weight, sure = clear / weight;
  }
  s.clarity = static_cast<float>(std::clamp(sure * std::sqrt(std::min(1.0, most / all)), 0.0, 1.0));
  // The C3 = 60 convention only names it; the number is the MIDI note.
  if (s.clarity >= 0.6f) s.note = static_cast<float>(note);
}
}  // namespace

SampleSound listenTo(const Sample& sample) {
  SampleSound s;
  const auto total = static_cast<std::size_t>(std::min<int64_t>(sample.frames, static_cast<int64_t>(20 * kRate)));
  std::vector<float> mono(total);
  for (int c = 0; c < sample.channels; ++c)
    for (std::size_t i = 0; i < total; ++i) mono[i] += sample.channel(c)[i] / static_cast<float>(sample.channels);
  s.peakDb = decibels(sample.peak);
  float top = 0;
  for (float v : mono) top = std::max(top, std::abs(v));
  if (top < 1e-4f) return s;

  // Peaks of 2 ms, and the first time it's loud.
  constexpr std::size_t kCell = 96;
  std::vector<float> shape((total + kCell - 1) / kCell);
  for (std::size_t i = 0; i < total; ++i) shape[i / kCell] = std::max(shape[i / kCell], std::abs(mono[i]));
  std::size_t begin = 0;
  while (begin < shape.size() && shape[begin] < 0.03f * top) ++begin;
  s.gapMs = static_cast<float>(begin * 2);
  std::size_t peak = begin;
  // The first cell close to the top counts as the peak, so a loop's is its first strong hit.
  while (peak < shape.size() && shape[peak] < 0.7f * top) ++peak;
  while (peak + 1 < shape.size() && shape[peak + 1] > shape[peak]) ++peak;
  std::size_t tenth = peak, most = peak;
  while (tenth > begin && shape[tenth - 1] > 0.1f * shape[peak]) --tenth;
  while (most > begin && shape[most - 1] > 0.9f * shape[peak]) --most;
  s.attackMs = static_cast<float>(std::max<std::size_t>(1, (most - tenth) * 2));
  std::size_t end = shape.size();
  while (end > peak + 1 && shape[end - 1] < 0.0316f * top) --end;
  s.decayMs = static_cast<float>((end - peak) * 2);

  std::vector<double> sum(total + 1);
  for (std::size_t i = 0; i < total; ++i) sum[i + 1] = sum[i] + mono[i] * mono[i];
  const auto rms = [&](std::size_t from, std::size_t to) {
    to = std::min(to, total);
    return from < to ? std::sqrt((sum[to] - sum[from]) / static_cast<double>(to - from)) : 0.0;
  };
  const std::size_t first = begin * kCell, window = std::min<std::size_t>(total - first, 19200);
  double loud = 0;
  for (std::size_t at = first; at + window <= total; at += 2400) loud = std::max(loud, rms(at, at + window));
  s.loudDb = decibels(loud);
  const std::size_t hit = tenth * kCell;
  s.punchDb = decibels(rms(hit, hit + 2880)) - decibels(std::max(1e-5, rms(hit + 2880, std::min(end * kCell, hit + 24000))));
  if (end * kCell <= hit + 2880) s.punchDb = 24;
  s.punchDb = std::clamp(s.punchDb, -24.f, 24.f);

  // The spectrum's average over the part that sounds.
  constexpr std::size_t kSize = 4096;
  static const auto hann = [] {
    std::array<float, kSize> w;
    for (std::size_t i = 0; i < kSize; ++i)
      w[i] = 0.5f - 0.5f * static_cast<float>(std::cos(2 * std::numbers::pi * (static_cast<double>(i) + 0.5) / kSize));
    return w;
  }();
  std::vector<std::complex<float>> frame(kSize);
  std::vector<double> power(kSize / 2 + 1);
  const std::size_t hop = std::max<std::size_t>(kSize / 2, (total - first) / 160);
  for (std::size_t at = first; at < total; at += hop) {
    for (std::size_t i = 0; i < kSize; ++i) {
      frame[i] = at + i < total ? mono[at + i] * hann[i] : 0.f;
    }
    dsp::fft(frame);
    for (std::size_t k = 1; k < power.size(); ++k) power[k] += std::norm(frame[k]);
  }
  double all = 0, centre = 0, bands[4] = {}, logs = 0;
  int used = 0;
  // Geometric over arithmetic mean in third-octave steps would hide partials: use bins to 12 kHz.
  double flat = 0;
  for (std::size_t k = 1; k < power.size(); ++k) {
    const double hz = static_cast<double>(k) * kRate / kSize, amplitude = std::sqrt(power[k]);
    all += amplitude;
    centre += amplitude * hz;
    bands[hz < 120 ? 0 : hz < 500 ? 1 : hz < 4000 ? 2 : 3] += power[k];
    if (hz > 60 && hz < 12000) logs += std::log(power[k] + 1e-12), flat += power[k] + 1e-12, ++used;
  }
  if (all > 0) {
    s.brightHz = static_cast<float>(centre / all);
    const double energy = bands[0] + bands[1] + bands[2] + bands[3];
    s.sub = static_cast<float>(bands[0] / energy);
    s.low = static_cast<float>(bands[1] / energy);
    s.mid = static_cast<float>(bands[2] / energy);
    s.high = static_cast<float>(bands[3] / energy);
    // −60 dB and below counts as a tone, −0 dB as white noise.
    const double db = 10 * std::log10(std::exp(logs / used) / (flat / used));
    s.noise = static_cast<float>(std::clamp(1 + db / 50, 0.0, 1.0));
  }

  s.hits = total > 14400 ? static_cast<float>(static_cast<double>(transientSlices(mono, 512).size()) / (static_cast<double>(total) / kRate)) : 0;
  findNote(mono, peak * kCell, s);
  return s;
}

std::string SampleSound::text() const {
  char line[256];
  std::snprintf(line, sizeof line, "%.2f %.2f %.2f %.1f %.4f %.4f %.4f %.4f %.1f %.1f %.3f %.2f %.3f %.2f %.1f", peakDb, loudDb,
                punchDb, brightHz, sub, low, mid, high, attackMs, decayMs, noise, note, clarity, hits, gapMs);
  return line;
}

std::optional<SampleSound> SampleSound::parse(const std::string& text) {
  SampleSound s;
  std::istringstream in(text);
  in.imbue(std::locale::classic());
  for (float* v : {&s.peakDb, &s.loudDb, &s.punchDb, &s.brightHz, &s.sub, &s.low, &s.mid, &s.high, &s.attackMs, &s.decayMs,
                   &s.noise, &s.note, &s.clarity, &s.hits, &s.gapMs})
    if (!(in >> *v) || !std::isfinite(*v)) return std::nullopt;
  return s;
}

}  // namespace ion
