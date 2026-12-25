#pragma once

#include <array>
#include <span>

#include "engine/fx/effect.h"

namespace ion {
namespace dynamics {
struct Filter {
  struct Outputs {
    float low, band, high;
  };
  double z1 = 0, z2 = 0;
  Outputs run(float x, double g, double k);
};

struct Split {
  Filter first, low, high;
  std::array<float, 2> run(float x, double g);
};
struct Bands {
  Split bottom, top;
  Filter match;
  std::array<float, 3> run(float x, double g1, double g2);
};

struct Detector {
  float peak = 0, power = 0, action = 0, meter = 0;
  float read(float l, float r, bool rms);
  float smooth(float desired, float attack, float release);
};

// Store targets separately from the smoothed audio-rate controls.
// Detector and coefficient state is local to each insert.
class Processor : public Effect {
 public:
  explicit Processor(std::span<const ParamInfo> params);
  void setParam(int index, float value) override;
  void processKeyed(float*, float*, std::size_t, const float*, const float*, EffectTap*) override = 0;
  void process(float* l, float* r, std::size_t frames) final { processKeyed(l, r, frames, nullptr, nullptr, nullptr); }
  EffectActivity activity() const final { return meter_; }
  float reduction() const final;
  int memoryBlocks() const final;

 protected:
  void resetValues();
  float smooth(int i);
  int choice(int i) const { return static_cast<int>(p_[i] + .5f); }
  std::span<const ParamInfo> params_;
  std::array<float, kInsertStride - 1> p_{}, v_{};
  EffectActivity meter_;
};
}  // namespace dynamics

class DynamicEq final : public dynamics::Processor {
 public:
  enum Param : int {
    kShape,
    kFrequency,
    kQ,
    kGain,
    kRange,
    kThreshold,
    kRatio,
    kAttack,
    kRelease,
    kKnee,
    kTarget,
    kDetector,
    kKey,
    kMix,
    kParamCount
  };
  enum Shape : int { Bell, LowShelf, HighShelf, Wide };
  enum Target : int { Stereo, Mid, Side, Left, Right };
  static std::span<const ParamInfo> paramTable();
  DynamicEq();
  EffectType type() const override { return EffectType::DynamicEq; }
  int keyTrack() const override { return choice(kKey) - 1; }
  void processKeyed(float*, float*, std::size_t, const float*, const float*, EffectTap*) override;
  void reset() override;

 private:
  std::array<dynamics::Filter, 2> analysis_{}, eq_{};
  dynamics::Detector detector_;
  double g_ = 0;
  int lastKey_ = -1;
};

class Multiband final : public dynamics::Processor {
 public:
  enum Param : int {
    kLowCut,
    kHighCut,
    kLowThreshold,
    kLowRatio,
    kLowGain,
    kMidThreshold,
    kMidRatio,
    kMidGain,
    kHighThreshold,
    kHighRatio,
    kHighGain,
    kRange,
    kAttack,
    kRelease,
    kKnee,
    kDetector,
    kKey,
    kMix,
    kOutput,
    kParamCount
  };
  static std::span<const ParamInfo> paramTable();
  Multiband();
  EffectType type() const override { return EffectType::Multiband; }
  int keyTrack() const override { return choice(kKey) - 1; }
  void processKeyed(float*, float*, std::size_t, const float*, const float*, EffectTap*) override;
  void reset() override;

 private:
  std::array<dynamics::Bands, 2> bands_{}, keyed_{};
  std::array<dynamics::Detector, 3> detector_{};
  double g1_ = 0, g2_ = 0;
  int lastKey_ = -1;
};

class Transient final : public dynamics::Processor {
 public:
  enum Param : int {
    kAttack,
    kSustain,
    kTime,
    kRecovery,
    kFloor,
    kLowCut,
    kHighCut,
    kTarget,
    kKey,
    kMix,
    kOutput,
    kParamCount
  };
  static std::span<const ParamInfo> paramTable();
  Transient();
  EffectType type() const override { return EffectType::Transient; }
  int keyTrack() const override { return choice(kKey) - 1; }
  void processKeyed(float*, float*, std::size_t, const float*, const float*, EffectTap*) override;
  void reset() override;

 private:
  std::array<dynamics::Filter, 2> hp_{}, lp_{};
  float fast_ = 0, slow_ = 0, activity_ = 0, meterLevel_ = 0;
  double g1_ = 0, g2_ = 0;
  int lastKey_ = -1;
};

}  // namespace ion
