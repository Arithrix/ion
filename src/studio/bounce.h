#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "studio/spectrum.h"

namespace ion {
inline constexpr int kMaxProfileColumns = 256;
class Session;
class Module;
struct BounceOptions {
  std::filesystem::path output, stems, sources;
  double tail = 2;
  int bits = 24;
  std::optional<double> target;  // integrated LUFS
  double peak = -1;              // approximate dBTP cap for normalization
  int from = 0, end = 0;         // absolute row range. 0 end = whole song
  bool analyze = false;
  bool capOnly = false;  // apply peak protection even without a loudness target
  int profile = 0;       // optional equal-time master history, including tails
  // Every track, return and group as it leaves its fader, and the master, in stereo pieces.
  std::function<void(int scope, const float* stereo, std::size_t frames)> tap;
  int spectrum = -1;     // optional post-fader scope, master includes the limiter and gain
};
struct BounceLocation {
  double frame = 0;  // relative to rendered file, fractional for estimated true peak
  double row = 0;    // absolute tracker row, clamped at the end during effect tails
  bool tail = false;
};
struct BounceLevel {
  int scope = 0;
  float peak = 0, rms = 0, correlation = 0;
  BounceLocation where;
};
struct BounceDynamics {
  int scope = 0, slot = -1, band = 0;  // slot -1 is strip ducking
  std::string type;
  float keyPeak = -120, cut = 0, lift = 0;
  double mean = 0, active = 0;
  BounceLocation where;
};
struct ProfileColumn {
  int64_t first = 0, end = 0;
  double firstRow = 0., endRow = 0.;
  float peak = 0, rms = 0, left = 0, right = 0;
  float momentary = -120, shortTerm = -120, reduction = 0;
  std::optional<float> correlation;
  BounceLocation peakAt, limiterAt;
};
struct BounceResult {
  int64_t frames = 0;
  double gain = 0;
  float integrated = -120, samplePeak = 0, truePeak = 0, reduction = 0;
  float range = -1, maxMomentary = -120, maxShort = -120;
  float inputIntegrated = -120, inputPeak = 0;
  int from = 0, end = 0;
  BounceLocation sampleAt, trueAt, limiterAt;
  std::vector<BounceLevel> levels;
  std::vector<ProfileColumn> profile;
  std::vector<BounceDynamics> dynamics;
  std::optional<SpectrumReport> spectrum;
  std::vector<std::string> paths, warnings;
};
// A freshly loaded session without a live audio thread. Streams to disk in
// blocks. Temporary files are published only after all streams have finished.
BounceResult bounce(Module& module, Session& session, const BounceOptions& options,
                    std::vector<float>* reference = nullptr);
}  // namespace ion
