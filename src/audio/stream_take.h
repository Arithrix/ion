#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <thread>
#include <vector>

namespace ion {
class WaveWriter;

// Single producer on the audio thread, single consumer on a dedicated disk
// thread. A stalled disk can stop a recording but cannot stall playback.
class StreamTake {
 public:
  static constexpr std::size_t capacity = 1u << 18;  // 5.46 s at 48 kHz
  static constexpr int columns = 1024;
  StreamTake(const std::filesystem::path& destination, int64_t frames);
  ~StreamTake();
  StreamTake(const StreamTake&) = delete;
  StreamTake& operator=(const StreamTake&) = delete;

  // Realtime. Accept a complete stereo block or stop before the block.
  bool push(const float* left, const float* right, std::size_t count) noexcept;
  // Control thread only. Call after the audio thread has returned the take.
  WaveWriter& finish(int64_t frames);
  float peak(int index) const noexcept { return peaks_[index].load(std::memory_order_relaxed); }
  int64_t pending() const noexcept;
  bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }

 private:
  void run() noexcept;
  void stop() noexcept;

  std::unique_ptr<WaveWriter> file_;
  const int64_t limit_;
  std::vector<float> data_;
  std::array<std::atomic<float>, columns> peaks_{};
  alignas(64) std::atomic<int64_t> produced_{0};
  alignas(64) std::atomic<int64_t> consumed_{0};
  std::atomic<bool> failed_{false}, stopping_{false};
  std::exception_ptr failure_;
  std::thread worker_;
};

}  // namespace ion
