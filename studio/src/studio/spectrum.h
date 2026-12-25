#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "core/spsc_queue.h"
#include "engine/engine.h"

namespace ion {
// Only the selected non-destructive tap crosses from the callback to the UI.
// New requests have unique tags even when toggling back to the same strip.
enum class SpectrumPoint : uint8_t { BeforeEq, AfterEq, Output };
class SpectrumTap {
 public:
  struct Request {
    uint64_t id = 0;
    int scope = -1;
    SpectrumPoint point = SpectrumPoint::Output;
    bool matches(int s, SpectrumPoint p) const noexcept { return s == scope && p == point; }
  };
  struct Block {
    uint64_t id, sequence;
    std::array<float, kBlockSize> left, right;
    std::array<float, kMixerParamCount> params;
  };
  SpectrumTap();
  // Control thread only. A late block from a previous selection is discarded.
  uint64_t listen(int scope, SpectrumPoint point);
  void stop() noexcept;
  std::optional<Block> pop() noexcept;
  // Audio thread only. Read once at the start of a block. No analysis here.
  Request request() const noexcept;
  void capture(Request request, const float* left, const float* right, const float* params = nullptr) noexcept;

 private:
  using Queue = SpscQueue<Block, 256>;
  std::unique_ptr<Queue> queue_;
  std::atomic<uint64_t> request_{0};
  uint64_t generation_ = 0;
  uint64_t sequence_ = 0;
};

enum class SpectrumChannel : uint8_t { Stereo, Mid, Side, Left, Right };
struct SpectrumBin {
  double left = 0, right = 0, mid = 0, side = 0;
  double power(SpectrumChannel mode) const noexcept;
  SpectrumBin& operator+=(const SpectrumBin& other) noexcept;
  SpectrumBin scaled(double gain) const noexcept;
};
struct SpectrumPeak {
  double hz = 0;
  double db = -144;
};
inline constexpr std::size_t kSpectrumSize = 8192;
inline constexpr std::size_t kSpectrumHop = kSpectrumSize / 4;
inline constexpr double kBinHz = double(kSampleRate) / kSpectrumSize;
using SpectrumBins = std::array<SpectrumBin, kSpectrumSize / 2 + 1>;

double powerDb(double power) noexcept;
SpectrumPeak spectrumPeak(const SpectrumBins& data, SpectrumChannel mode, double lowHz = 20, double highHz = 20000);
double spectrumDb(const SpectrumBins& data, SpectrumChannel mode, double lowHz, double highHz);

// A circular stereo window and a packed real FFT. Transform on the UI or
// offline thread only. A coherent sinusoid reads its peak level in dBFS.
class SpectrumWindow {
 public:
  SpectrumWindow();
  ~SpectrumWindow();
  void clear() noexcept;
  void feed(float left, float right) noexcept;
  void transform();
  const SpectrumBins& bins() const;
  const std::array<float, kMixerParamCount>& params() const;
  // Drain the selected tap once per screen update. Skipped blocks cannot
  // splice two pieces of audio into a single frame.
  bool update(SpectrumTap& tap);
  std::size_t buffered() const noexcept;
  uint64_t gaps() const noexcept;
  double elapsed() const noexcept;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

struct SpectrumBand {
  double lowHz, highHz;
  SpectrumBin energy;  // time-averaged mean squares in this band
};
struct SpectrumReport {
  int64_t frames = 0;
  SpectrumBin total;
  std::vector<SpectrumBand> bands;
};

// Full-file power integration with zero padding at both ends. The squared
// Hann windows sum to a constant at 75% overlap, including short files.
class SpectrumAnalysis {
 public:
  void append(const float* interleaved, std::size_t frames);
  SpectrumReport finish(double gainDb = 0);

 private:
  void push(float left, float right);
  SpectrumWindow window_;
  std::unique_ptr<SpectrumBins> sum_ = std::make_unique<SpectrumBins>();
  std::size_t pending_ = 0;
  int64_t frames_ = 0;
  bool finished_ = false;
};
}  // namespace ion
