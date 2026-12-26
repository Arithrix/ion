#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace ion {
struct ReferenceAudio {
  std::vector<float> stereo;
  float loudness = -120, peak = 0;
  int from = 0, end = 0;
  std::string warning;
  std::size_t frames() const { return stereo.size() / 2; }
};
struct Comparison {
  std::array<ReferenceAudio, 2> side;
  std::size_t frames() const;
  bool measurable() const;
  float matchGain(int which) const;
};

// Immutable in-memory references reach the output after recording, stem taps,
// loudness measurement and limiting. Only the control thread owns references,
// including the last reference on retirement. The callback uses raw pointers.
class ComparisonPlayer {
 public:
  ~ComparisonPlayer();
  void play(std::shared_ptr<const Comparison> pair, bool alternative, bool match);
  void stop() noexcept;
  void select(bool alternative) noexcept { alternative_.store(alternative); }
  void match(bool on) noexcept { match_.store(on); }
  void rewind() noexcept { rewind_.store(true); }
  bool playing() const noexcept { return enabled_.load(); }
  std::size_t position() const noexcept { return position_.load(std::memory_order_relaxed); }
  void reclaim() noexcept;
  void apply(float* output, std::size_t frames) noexcept;

 private:
  struct Holder {
    std::shared_ptr<const Comparison> pair;
    std::array<float, 2> gain;
    Holder* next = nullptr;
  };
  std::atomic<Holder*> pending_{nullptr}, retired_{nullptr};
  std::atomic<bool> enabled_{false}, alternative_{false}, match_{false}, rewind_{false};
  std::atomic<std::size_t> position_{0};
  Holder* active_ = nullptr;
  std::size_t pos_ = 0;
  float blend_ = 0, wet_ = 0, level_ = 0;
  void retire() noexcept;
};
}  // namespace ion
