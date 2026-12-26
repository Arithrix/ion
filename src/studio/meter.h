#pragma once
#include <array>
#include <atomic>
#include <cstdint>

#include "studio/loudness_range.h"

namespace ion {
struct MasterReadings {
  struct Sample {
    std::atomic<float> momentary{-120}, shortTerm{-120};
  };
  static constexpr std::size_t size = 1200;
  std::array<Sample, size> history{};
  std::atomic<uint64_t> windows{0};
  std::atomic<float> momentary{-120}, shortTerm{-120}, integrated{-120};
  std::atomic<float> range{-1}, maxMomentary{-120}, maxShortTerm{-120};
  std::atomic<float> correlation{0}, truePeak{0}, samplePeak{0};
};

// Stereo 48 kHz loudness estimator. Gating uses 0.1 LU bins to bound memory
// and callback cost for indefinitely long sessions.
class ProgrammeMeter {
 public:
  ProgrammeMeter();
  void reset();
  void push(float l, float r) noexcept;
  void publish(MasterReadings& out) const noexcept;
  float truePeak() const { return truePeak_; }
  float samplePeak() const { return samplePeak_; }
  float integrated() const { return integrated_; }
  float shortTerm() const { return short_; }
  float momentary() const { return momentary_; }
  float correlation() const { return correlation_; }
  float range() const { return range_.value(); }
  float maxMomentary() const { return maxMomentary_; }
  float maxShortTerm() const { return maxShort_; }
  int64_t samplePeakFrame() const { return samplePeakFrame_; }
  double truePeakFrame() const { return truePeakFrame_; }
  // File-boundary operations. Flush the lookahead without adding bogus
  // loudness observations. Only the range calculation uses 1.5s of padding.
  void flushPeaks() noexcept;
  float finalRange() const noexcept;

 private:
  struct Filter {
    double z1 = 0, z2 = 0;
    double process(double x, double b0, double b1, double b2, double a1, double a2) {
      double out = x * b0 + z1;
      z1 = x * b1 - out * a1 + z2;
      z2 = x * b2 - out * a2;
      return out;
    }
  };
  struct Channel {
    Filter pre, rlb;
    std::array<float, 32> history{};
    double weighted(double x);
  };
  struct Bin {
    double sum = 0;
    uint64_t count = 0;
  };
  struct Window {
    double energy = 0, ll = 0, rr = 0, lr = 0;
  };
  void finishWindow() noexcept;
  void peak(Channel& ch, float x) noexcept;
  Channel l_, r_;
  std::array<std::array<float, 16>, 3> taps_{};
  int pos_ = 0, frames_ = 0;
  uint64_t windows_ = 0;
  std::array<Window, 30> history_{};
  std::array<Bin, 901> bins_{};
  Window current_;
  Bin absolute_;
  LoudnessRange range_;
  int64_t frame_ = 0, samplePeakFrame_ = 0;
  double truePeakFrame_ = 0.;
  float maxMomentary_ = -120, maxShort_ = -120;
  float momentary_ = -120, short_ = -120, integrated_ = -120, correlation_ = 0, truePeak_ = 0, samplePeak_ = 0;
};
}  // namespace ion
