#include "library/sample_phrases.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>

#include "dsp/fft.h"

namespace ion {
namespace {
constexpr double kRate = 48000;
constexpr int kCell = 480;  // 10 ms
constexpr double kCells = kRate / kCell;

float decibels(double power) {
  return power > 1e-12 ? static_cast<float>(10 * std::log10(power)) : -120.f;
}

struct Span {
  int from, to;  // cells
};

// Splits at the deepest dip that stands clear of what's on both sides.
void split(const std::vector<float>& level, Span span, int longest, std::vector<Span>& out) {
  constexpr int kEdge = 30;  // no phrase under 0.3 s comes of it
  if (span.to - span.from > longest) {
    int dip = -1;
    for (int i = span.from + kEdge; i < span.to - kEdge; ++i)
      if (dip < 0 || level[static_cast<std::size_t>(i)] < level[static_cast<std::size_t>(dip)]) dip = i;
    if (dip >= 0) {
      const auto begin = level.begin();
      const float left = *std::max_element(begin + span.from, begin + dip), right = *std::max_element(begin + dip, begin + span.to);
      if (std::min(left, right) - level[static_cast<std::size_t>(dip)] > 12) {
        split(level, {span.from, dip}, longest, out);
        split(level, {dip, span.to}, longest, out);
        return;
      }
    }
  }
  out.push_back(span);
}

std::vector<int> tonesIn(const std::vector<float>& mono, std::size_t from, std::size_t to) {
  constexpr int kSize = 16384;  // 2.9 Hz a bin: semitones apart from 100 Hz up
  std::array<double, 12> chroma{};
  std::vector<std::complex<float>> x(kSize);
  for (std::size_t at = from; at < to; at += kSize / 2) {
    const std::size_t have = std::min<std::size_t>(kSize, to - at);
    if (at > from && have < kSize / 2) break;
    for (std::size_t i = 0; i < kSize; ++i) {
      const float window = i < have ? static_cast<float>(0.5 - 0.5 * std::cos(2 * std::numbers::pi * (static_cast<double>(i) + 0.5) / static_cast<double>(have))) : 0.f;
      x[i] = {i < have ? mono[at + i] * window : 0.f, 0.f};
    }
    dsp::fft(x);
    const auto size = [&](int k) { return std::abs(x[static_cast<std::size_t>(k)]); };
    float top = 0;
    const int low = static_cast<int>(80 * kSize / kRate), high = static_cast<int>(1600 * kSize / kRate);
    for (int k = low; k <= high; ++k) top = std::max(top, size(k));
    for (int k = low; k <= high; ++k) {
      const float a = size(k - 1), b = size(k), c = size(k + 1);
      if (b < a || b < c || b < 0.05f * top || b <= 0) continue;
      const double bend = a - 2 * b + c, shift = bend < 0 ? std::clamp(0.5 * (a - c) / bend, -0.5, 0.5) : 0;
      const double note = 69 + 12 * std::log2((k + shift) * kRate / kSize / 440);
      const double off = note - std::round(note);
      // Higher peaks are more often overtones of a note that's been counted.
      chroma[static_cast<std::size_t>((std::lround(note) % 12 + 12) % 12)] += b * (1 - std::abs(off)) * std::min(1.0, 400 / (k * kRate / kSize));
    }
  }
  std::array<int, 12> order;
  for (int i = 0; i < 12; ++i) order[static_cast<std::size_t>(i)] = i;
  std::sort(order.begin(), order.end(), [&](int a, int b) { return chroma[static_cast<std::size_t>(a)] > chroma[static_cast<std::size_t>(b)]; });
  std::vector<int> tones;
  const double top = chroma[static_cast<std::size_t>(order[0])];
  for (int tone : order)
    if (top > 0 && tones.size() < 5 && chroma[static_cast<std::size_t>(tone)] > 0.3 * top) tones.push_back(tone);
  return tones;
}
}  // namespace

std::vector<SamplePhrase> samplePhrases(const Sample& sample, double longest, int most) {
  const auto total = static_cast<std::size_t>(sample.frames);
  std::vector<float> mono(total);
  for (int c = 0; c < sample.channels; ++c)
    for (std::size_t i = 0; i < total; ++i) mono[i] += sample.channel(c)[i] / static_cast<float>(sample.channels);
  const int cells = static_cast<int>((total + kCell - 1) / kCell);
  std::vector<float> level(static_cast<std::size_t>(cells));
  for (int i = 0; i < cells; ++i) {
    // 30 ms around the cell, so a low note's own swing isn't a gap.
    const auto from = static_cast<std::size_t>(std::max(0, i - 1)) * kCell, to = std::min(total, static_cast<std::size_t>(i + 2) * kCell);
    double sum = 0;
    for (std::size_t k = from; k < to; ++k) sum += static_cast<double>(mono[k]) * mono[k];
    level[static_cast<std::size_t>(i)] = to > from ? decibels(sum / static_cast<double>(to - from)) : -120.f;
  }
  const float top = cells ? *std::max_element(level.begin(), level.end()) : -120.f;
  std::vector<SamplePhrase> out;
  if (top < -70) return out;

  // On above −30 dB of the loudest, off once it's been under −36 for 0.12 s.
  std::vector<Span> spans;
  int from = -1, quiet = 0;
  for (int i = 0; i < cells; ++i) {
    const float v = level[static_cast<std::size_t>(i)] - top;
    if (from < 0) {
      if (v > -30) from = i, quiet = 0;
      continue;
    }
    quiet = v < -36 ? quiet + 1 : 0;
    if (quiet >= 12 || i + 1 == cells) {
      const Span span{from, i + 1 - quiet};
      if (span.to - span.from >= 5) split(level, span, static_cast<int>(longest * kCells), spans);
      from = -1;
    }
  }
  for (const auto& span : spans) {
    if (static_cast<int>(out.size()) >= most) break;
    SamplePhrase p;
    p.from = span.from / kCells;
    p.to = std::min(span.to / kCells, static_cast<double>(total) / kRate);
    const auto a = static_cast<std::size_t>(span.from) * kCell, b = std::min(total, static_cast<std::size_t>(span.to) * kCell);
    double sum = 0;
    for (std::size_t k = a; k < b; ++k) sum += static_cast<double>(mono[k]) * mono[k];
    p.loudDb = decibels(sum / static_cast<double>(b - a));
    p.tones = tonesIn(mono, a, b);
    out.push_back(std::move(p));
  }
  return out;
}
}  // namespace ion
