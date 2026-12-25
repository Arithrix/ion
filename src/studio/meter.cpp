#include "studio/meter.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ion {
namespace {
float loudness(double energy) {
  return energy > 1e-12 ? static_cast<float>(-0.691 + 10 * std::log10(energy)) : -120.f;
}
}  // namespace
double ProgrammeMeter::Channel::weighted(double x) {
  // ITU-R BS.1770-5 Annex 1, tables 1 and 2 (48 kHz).
  const double y =
      pre.process(x, 1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585);
  return rlb.process(y, 1, -2, 1, -1.99004745483398, 0.99007225036621);
}

ProgrammeMeter::ProgrammeMeter() {
  // Original samples and three intervening phases of a windowed sinc.
  constexpr double pi = std::numbers::pi;
  for (int p = 0; p < 3; ++p) {
    double sum = 0;
    for (int i = 0; i < 16; ++i) {
      const double x = i - 7. - (p + 1) * .25;
      const double win = .42 + .5 * std::cos(pi * x / 8.) + .08 * std::cos(2 * pi * x / 8.);
      const double tap = win * std::sin(pi * x) / (pi * x);
      taps_[p][i] = static_cast<float>(tap);
      sum += tap;
    }
    for (auto& tap : taps_[p]) tap /= static_cast<float>(sum);
  }
}
void ProgrammeMeter::reset() {
  l_ = {};
  r_ = {};
  current_ = {};
  absolute_ = {};
  pos_ = frames_ = 0;
  windows_ = 0;
  range_.reset();
  frame_ = samplePeakFrame_ = 0;
  truePeakFrame_ = 0.;
  maxMomentary_ = maxShort_ = -120;
  history_.fill({});
  bins_.fill({});
  momentary_ = short_ = integrated_ = -120;
  correlation_ = samplePeak_ = truePeak_ = 0;
}
void ProgrammeMeter::peak(Channel& ch, float x) noexcept {
  ch.history[pos_] = ch.history[pos_ + 16] = x;
  const auto* history = ch.history.data() + pos_ + 1;
  int phase = 0;
  for (const auto& taps : taps_) {
    float estimate = 0;
    for (int i = 0; i < 16; ++i) estimate += history[i] * taps[i];
    ++phase;
    if (std::abs(estimate) > truePeak_) {
      truePeak_ = std::abs(estimate);
      truePeakFrame_ = std::max(0., static_cast<double>(frame_) - 8. + .25 * phase);
    }
  }
}
void ProgrammeMeter::push(float l, float r) noexcept {
  const double left = l_.weighted(l), right = r_.weighted(r);
  current_.energy += left * left + right * right;
  current_.ll += l * l;
  current_.rr += r * r;
  current_.lr += l * r;
  const float peakSample = std::max(std::abs(l), std::abs(r));
  if (peakSample > samplePeak_) {
    samplePeak_ = peakSample;
    samplePeakFrame_ = frame_;
    if (peakSample > truePeak_) {
      truePeak_ = peakSample;
      truePeakFrame_ = static_cast<double>(frame_);
    }
  }
  peak(l_, l);
  peak(r_, r);
  ++frame_;
  pos_ = (pos_ + 1) % 16;
  if (++frames_ == 4800) finishWindow();
}
void ProgrammeMeter::finishWindow() noexcept {
  frames_ = 0;
  history_[windows_ % 30] = current_;
  ++windows_;
  current_ = {};
  Window block;
  for (int i = 0; i < 4; ++i) {
    const auto& w = history_[(windows_ + 29 - static_cast<unsigned>(i)) % 30];
    block.energy += w.energy;
    block.ll += w.ll;
    block.rr += w.rr;
    block.lr += w.lr;
  }
  correlation_ = block.ll * block.rr > 1.e-20
                     ? static_cast<float>(std::clamp(block.lr / std::sqrt(block.ll * block.rr), -1., 1.))
                     : 0;
  if (windows_ < 4) return;
  const double energy = block.energy / 19200;
  momentary_ = loudness(energy);
  maxMomentary_ = std::max(maxMomentary_, momentary_);
  if (windows_ >= 30) {
    double total = 0;
    for (auto& w : history_) total += w.energy;
    short_ = loudness(total / 144000);
    maxShort_ = std::max(maxShort_, short_);
    range_.push(total / 144000);
  }
  if (momentary_ <= -70) return;
  auto& bin = bins_[std::clamp(static_cast<int>(std::lround((momentary_ + 70) * 10)), 0, 900)];
  bin.sum += energy;
  ++bin.count;
  absolute_.sum += energy;
  ++absolute_.count;
  const double threshold = .1 * absolute_.sum / static_cast<double>(absolute_.count);
  Bin gated;
  for (const auto& b : bins_)
    if (b.count && b.sum > threshold * static_cast<double>(b.count)) {
      gated.sum += b.sum;
      gated.count += b.count;
    }
  if (gated.count) integrated_ = loudness(gated.sum / static_cast<double>(gated.count));
}
void ProgrammeMeter::flushPeaks() noexcept {
  if (!frame_) return;
  const auto length = frame_;
  for (int i = 0; i < 16; ++i) {
    peak(l_, 0);
    peak(r_, 0);
    pos_ = (pos_ + 1) % 16;
    ++frame_;
  }
  truePeakFrame_ = std::min(truePeakFrame_, static_cast<double>(length - 1));
}

float ProgrammeMeter::finalRange() const noexcept {
  auto tail = *this;
  // Extend only this copy with the half-window specified for file LRA.
  // The peak history has no influence on short-term K-weighted energy.
  for (int i = 0; i < 72000; ++i) {
    const double l = tail.l_.weighted(0), r = tail.r_.weighted(0);
    tail.current_.energy += l * l + r * r;
    if (++tail.frames_ == 4800) tail.finishWindow();
  }
  return tail.range();
}

void ProgrammeMeter::publish(MasterReadings& out) const noexcept {
  if (out.windows.load(std::memory_order_relaxed) != windows_) {
    if (windows_) {
      auto& sample = out.history[(windows_ - 1) % MasterReadings::size];
      sample.momentary.store(momentary_, std::memory_order_relaxed);
      sample.shortTerm.store(short_, std::memory_order_relaxed);
    }
    out.windows.store(windows_, std::memory_order_release);
  }
  out.maxMomentary.store(maxMomentary_, std::memory_order_relaxed);
  out.maxShortTerm.store(maxShort_, std::memory_order_relaxed);
  out.range.store(range_.value(), std::memory_order_relaxed);
  out.momentary.store(momentary_, std::memory_order_relaxed);
  out.shortTerm.store(short_, std::memory_order_relaxed);
  out.integrated.store(integrated_, std::memory_order_relaxed);
  out.truePeak.store(truePeak_, std::memory_order_relaxed);
  out.samplePeak.store(samplePeak_, std::memory_order_relaxed);
  out.correlation.store(correlation_, std::memory_order_relaxed);
}
}  // namespace ion
