#include "audio/stream_take.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

#include "audio/wave_writer.h"

namespace ion {
static_assert(std::atomic<int64_t>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
StreamTake::StreamTake(const std::filesystem::path& destination, int64_t frames)
    : file_(std::make_unique<WaveWriter>(destination, 32, frames, WaveWriter::Name::Recording)),
      limit_(frames),
      data_(capacity * 2) {
  if (frames <= 0 || frames > 48000LL * 3600) throw std::invalid_argument("Invalid recording length");
  worker_ = std::thread([this] { run(); });
}

StreamTake::~StreamTake() {
  stop();
}
void StreamTake::stop() noexcept {
  stopping_.store(true, std::memory_order_release);
  if (worker_.joinable()) worker_.join();
}

int64_t StreamTake::pending() const noexcept {
  const auto read = consumed_.load(std::memory_order_acquire);
  return std::max<int64_t>(0, produced_.load(std::memory_order_acquire) - read);
}

bool StreamTake::push(const float* left, const float* right, std::size_t count) noexcept {
  if (failed() || stopping_.load(std::memory_order_relaxed) || count > capacity) return false;
  const auto start = produced_.load(std::memory_order_relaxed);
  const auto last = start + static_cast<int64_t>(count);
  if (last > limit_ || last - consumed_.load(std::memory_order_acquire) > static_cast<int64_t>(capacity)) return false;
  int column = -1;
  float top = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const auto frame = start + static_cast<int64_t>(i);
    const auto at = (static_cast<std::size_t>(frame) & (capacity - 1)) * 2;
    const auto l = std::isfinite(left[i]) ? left[i] : 0.f;
    const auto r = std::isfinite(right[i]) ? right[i] : 0.f;
    data_[at] = l;
    data_[at + 1] = r;
    const int next = static_cast<int>(frame * columns / limit_);
    if (next != column) {
      if (column >= 0) peaks_[column].store(top, std::memory_order_relaxed);
      column = next;
      top = peak(column);
    }
    top = std::max({top, std::abs(l), std::abs(r)});
  }
  if (column >= 0) peaks_[column].store(top, std::memory_order_relaxed);
  produced_.store(last, std::memory_order_release);
  return true;
}

void StreamTake::run() noexcept {
  try {
    int64_t from = 0;
    for (;;) {
      const bool closing = stopping_.load(std::memory_order_acquire);
      const auto ready = produced_.load(std::memory_order_acquire) - from;
      if (ready <= 0 && closing) break;
      if (ready < 2048 && !closing) {
        // The callback never waits, locks a mutex or notifies the OS.
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        continue;
      }
      const auto offset = static_cast<std::size_t>(from) & (capacity - 1);
      const auto count = std::min<std::size_t>({static_cast<std::size_t>(ready), capacity - offset, 16384});
      file_->append(data_.data() + offset * 2, count);
      from += static_cast<int64_t>(count);
      consumed_.store(from, std::memory_order_release);
    }
    file_->finish();
  } catch (...) {
    failure_ = std::current_exception();
    failed_.store(true, std::memory_order_release);
  }
}

WaveWriter& StreamTake::finish(int64_t frames) {
  stop();
  if (failure_) std::rethrow_exception(failure_);
  if (frames <= 0 || frames != consumed_.load(std::memory_order_acquire))
    throw std::runtime_error("Recording frame count did not match the captured audio");
  return *file_;
}
}  // namespace ion
