#pragma once

#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <vector>

namespace ion {

// Helper threads for the audio thread: each() spreads the tracks of a block
// over them and returns when all are done.
//
// The audio thread works too and takes the next track whenever it's free, so a
// helper that wakes late only costs its share. Between callbacks the helpers
// sleep; during one they wait on their toes, as it's over in a few hundred
// microseconds. What each() computes never depends on who computed it.
class Crew {
 public:
  // Starts a thread. The audio backend gives them the audio thread's priority.
  using Spawn = std::function<bool(pthread_t&, void* (*)(void*), void*)>;

  Crew() = default;
  ~Crew() { stop(); }
  Crew(const Crew&) = delete;
  Crew& operator=(const Crew&) = delete;

  // Control thread, while no audio is running.
  void start(int helpers, const Spawn& spawn = {});
  void stop();
  int helpers() const noexcept { return static_cast<int>(threads_.size()); }
  // Half this computer's threads less one, at most 5. Measured on 4 fast and 8
  // slow cores: 5 carry 96 heavy tracks where 3 carry 70, and 7 add little.
  static int suggested(int most = 5);
  // Whether every helper runs with real-time priority (Linux). One that doesn't
  // could be kept from its share by any other program, and the sound with it.
  bool realtime() const;

  // ---- audio thread ----
  void wake() noexcept;
  void rest() noexcept { awake_.store(false, std::memory_order_release); }
  bool awake() const noexcept { return awake_.load(std::memory_order_relaxed); }
  // Calls work(i) for every i below count, in any order, each exactly once.
  template <class Work>
  void each(int count, Work&& work) noexcept {
    if (!awake() || count < 2) {
      for (int i = 0; i < count; ++i) work(i);
      return;
    }
    run(count, [](void* self, int i) { (*static_cast<std::remove_reference_t<Work>*>(self))(i); }, &work);
  }

 private:
  using Call = void (*)(void*, int);
  void run(int count, Call call, void* self) noexcept;
  bool take(uint32_t job) noexcept;
  static void* main(void* self);
  void help() noexcept;

  std::vector<pthread_t> threads_;
  std::vector<int> ids_;  // their kernel numbers
  std::atomic<int> place_{0}, arrived_{0};
  std::atomic<bool> awake_{false}, quit_{false};
  std::atomic<uint32_t> shift_{0};  // bumped to wake the helpers
  // The job under way: its number and the next piece to take.
  alignas(64) std::atomic<uint64_t> ticket_{0};
  std::atomic<Call> call_{nullptr};
  std::atomic<void*> self_{nullptr};
  std::atomic<int> count_{0};
  alignas(64) std::atomic<int> done_{0};
};

}  // namespace ion
