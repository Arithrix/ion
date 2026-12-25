#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

#include "engine/engine.h"

namespace ion {

// The input and output callbacks can run on different threads, in either order
// and with different buffer sizes. Only the producer writes head_ and only the
// consumer writes tail_. Unsigned differences stay valid across counter wrap.
class InputQueue {
 public:
  // Control thread. Request a fresh buffer before connecting the input stream.
  // Returning the generation avoids a late "ready" from a previous stream.
  uint32_t prime(uint32_t quantum) noexcept {
    const auto delay = std::clamp(quantum, static_cast<uint32_t>(kBlockSize), kCapacity / 4) * 2;
    requestedDelay_.store(delay, std::memory_order_relaxed);
    return requested_.fetch_add(1, std::memory_order_release) + 1;
  }

  bool ready(uint32_t generation) const noexcept {
    return ready_.load(std::memory_order_acquire) == generation;
  }

  // Input callback. Publish a packet as a single unit.
  void push(const float* source, std::size_t frames) noexcept {
    const auto head = head_.load(std::memory_order_relaxed);
    const auto space = kCapacity - (head - tail_.load(std::memory_order_acquire));
    const auto count = static_cast<uint32_t>(std::min<std::size_t>(space, frames));
    const auto offset = head & kMask;
    const auto first = std::min(count, kCapacity - offset);
    if (first) std::copy_n(source, 2 * first, samples_.data() + 2 * offset);
    if (count > first) std::copy_n(source + 2 * first, 2 * (count - first), samples_.data());
    if (frames > count) dropped_.fetch_add(static_cast<uint32_t>(frames - count), std::memory_order_relaxed);
    head_.store(head + count, std::memory_order_release);
  }

  // Playback callback. Reserve two quanta at start to absorb graph jitter.
  // The recorder offsets both endpoints by delay() to remove that latency.
  std::size_t read(float* left, float* right) noexcept {
    const auto generation = requested_.load(std::memory_order_acquire);
    const auto head = head_.load(std::memory_order_acquire);
    auto tail = tail_.load(std::memory_order_relaxed);
    if (generation != current_) {
      current_ = generation;
      delay_ = requestedDelay_.load(std::memory_order_relaxed);
      priming_ = true;
      tail = head;
      tail_.store(tail, std::memory_order_release);
    }
    if (priming_ && head - tail >= delay_ + kBlockSize) {
      priming_ = false;
      ready_.store(current_, std::memory_order_release);
    }
    const auto count = priming_ ? 0U : std::min<uint32_t>(kBlockSize, head - tail);
    for (uint32_t i = 0; i < count; ++i) {
      const auto* src = samples_.data() + 2 * ((tail + i) & kMask);
      left[i] = std::isfinite(src[0]) ? src[0] : 0;
      right[i] = std::isfinite(src[1]) ? src[1] : 0;
    }
    if (count) tail_.store(tail + count, std::memory_order_release);
    std::fill(left + count, left + kBlockSize, 0.f);
    std::fill(right + count, right + kBlockSize, 0.f);
    return count;
  }

  uint32_t dropped() const noexcept { return dropped_.load(std::memory_order_relaxed); }
  uint32_t delay() const noexcept { return delay_; }  // playback callback only

 private:
  static constexpr uint32_t kCapacity = 16384, kMask = kCapacity - 1;
  alignas(64) std::atomic<uint32_t> head_{0};
  std::atomic<uint32_t> dropped_{0};
  alignas(64) std::atomic<uint32_t> tail_{0};
  uint32_t delay_ = 0, current_ = 0;
  bool priming_ = false;
  std::atomic<uint32_t> requested_{0}, requestedDelay_{0}, ready_{0};
  std::array<float, 2 * kCapacity> samples_{};
};
}  // namespace ion
