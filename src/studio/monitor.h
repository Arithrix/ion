#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "studio/comparison.h"

namespace ion {
enum class Listen : uint8_t { Stereo, Mono, Side, Left, Right };
// Control-room matrix. Only the final interleaved stream goes through it,
// after the master meters, take recorder, stems and limiter. Both mode and
// attenuation are ephemeral controls, never part of project playback.
class OutputMonitor {
 public:
  void select(Listen listen) noexcept { mode_.store(listen, std::memory_order_relaxed); }
  void dim(bool value) noexcept { dim_.store(value, std::memory_order_relaxed); }
  void reset() noexcept {
    select(Listen::Stereo);
    dim(false);
  }
  Listen mode() const noexcept { return mode_.load(std::memory_order_relaxed); }
  bool dimmed() const noexcept { return dim_.load(std::memory_order_relaxed); }
  ComparisonPlayer& comparison() noexcept { return comparison_; }
  void apply(float* data, std::size_t frames) noexcept;

 private:
  ComparisonPlayer comparison_;
  std::atomic<Listen> mode_{Listen::Stereo};
  std::atomic<bool> dim_{false};
  std::array<float, 4> current_{1, 0, 0, 1}, target_ = current_, step_{};
  int remaining_ = 0;
};
}  // namespace ion
