#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace ion {
// Local control-room preferences. The default makes a count audible only
// when specifically requested, and leaves ordinary transport unchanged.
struct BeatOptions {
  int mode = 1;     // 0 visual only, 1 count only, 2 recording, 3 all playback
  int level = -18;  // peak of a regular beat, dBFS
  int accent = 6;   // bar accent above the regular beat
  int division = 1;
  int countBars = 0;
  bool countAll = false;
};

struct ClickSample {
  std::array<float, 5760> samples{};
  int length = 0;
};
ClickSample loadClick(const std::filesystem::path& path = {});

// After the last recorder and master tap, before monitor dim / mono. A tiny
// sample bank has one control writer, one audio reader and one spare slot.
// UI file reads, conversion and sample copies never run on the audio thread.
class BeatGuide {
 public:
  BeatGuide();
  void configure(BeatOptions options) noexcept;
  void sound(const ClickSample& click) noexcept;
  void test(bool accent = false) noexcept { test_.store(accent ? 2 : 1); }
  int beat() const noexcept { return beat_.load(std::memory_order_relaxed); }
  int64_t lastFrame() const noexcept { return last_.load(std::memory_order_relaxed); }
  uint64_t pulses() const noexcept { return pulses_.load(std::memory_order_relaxed); }
  // Audio thread only.
  void begin(int64_t frame) noexcept;
  int count(int request, bool armed) const noexcept;
  void pulse(int64_t frame, int64_t tick, int beatsPerBar, bool count, bool armed) noexcept;
  void render(float* left, float* right, std::size_t n, int64_t frame) noexcept;
  void clear() noexcept;

 private:
  std::array<ClickSample, 3> bank_{};
  int writer_ = 1, reader_ = 0;
  std::atomic<int> spare_{2};
  std::atomic<uint32_t> options_{0};
  std::atomic<int> test_{0};
  std::atomic<int> beat_{0};
  std::atomic<int64_t> last_{-1};
  std::atomic<uint64_t> pulses_{0};
  uint32_t packed_ = 0;
  BeatOptions current_{};
  float normal_ = 0, accent_ = 0;
  struct Voice {
    int64_t start = 0;
    float gain = 0;
  };
  std::array<Voice, 6> playing_{};
  unsigned next_ = 0;
  void hit(int64_t frame, float gain) noexcept;
};
}  // namespace ion
