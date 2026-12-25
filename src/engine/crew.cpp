#include "engine/crew.h"

#include <sched.h>
#include <unistd.h>

#include <algorithm>
#include <thread>

#include "core/denormals.h"

namespace ion {
namespace {
void breathe() noexcept {
#if defined(__x86_64__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __asm__ volatile("yield");
#endif
}
// Waits on its toes at first. If that takes far longer than a track does, the
// thread it waits for has lost its processor to another program, and may need this one.
class Patience {
 public:
  void wait() noexcept {
    if (++turns_ < 4000)
      breathe();
    else
      sched_yield();
  }
  void renew() noexcept { turns_ = 0; }

 private:
  int turns_ = 0;
};
}  // namespace

int Crew::suggested(int most) {
  const int cores = static_cast<int>(std::thread::hardware_concurrency());
  return std::clamp(cores / 2 - 1, 0, most);
}

void Crew::start(int helpers, const Spawn& spawn) {
  stop();
  quit_ = false;
  arrived_ = place_ = 0;
  ids_.assign(static_cast<std::size_t>(helpers), 0);
  for (int i = 0; i < helpers; ++i) {
    pthread_t thread;
    if (spawn ? !spawn(thread, main, this) : pthread_create(&thread, nullptr, main, this) != 0) break;
    threads_.push_back(thread);
  }
}

bool Crew::realtime() const {
  while (arrived_.load(std::memory_order_acquire) < helpers()) usleep(100);
  return std::all_of(ids_.begin(), ids_.begin() + helpers(), [](int id) {
    const int policy = sched_getscheduler(id) & ~SCHED_RESET_ON_FORK;
    return policy == SCHED_FIFO || policy == SCHED_RR;
  });
}

void Crew::stop() {
  quit_.store(true);
  awake_.store(false);
  shift_.fetch_add(1);
  shift_.notify_all();
  for (auto thread : threads_) pthread_join(thread, nullptr);
  threads_.clear();
}

void Crew::wake() noexcept {
  if (threads_.empty() || awake()) return;
  awake_.store(true, std::memory_order_release);
  shift_.fetch_add(1, std::memory_order_release);
  shift_.notify_all();
}

// Takes one piece of `job` and does it. False when there are none left.
bool Crew::take(uint32_t job) noexcept {
  auto ticket = ticket_.load(std::memory_order_acquire);
  for (;;) {
    if (static_cast<uint32_t>(ticket >> 32) != job) return false;
    const int piece = static_cast<int>(ticket & 0xffffffffu);
    const auto call = call_.load(std::memory_order_acquire);
    auto* self = self_.load(std::memory_order_acquire);
    if (piece >= count_.load(std::memory_order_acquire)) return false;
    // Succeeds only if the job is still the one that was read above.
    if (!ticket_.compare_exchange_weak(ticket, ticket + 1, std::memory_order_acq_rel, std::memory_order_acquire)) continue;
    call(self, piece);
    done_.fetch_add(1, std::memory_order_release);
    return true;
  }
}

void Crew::run(int count, Call call, void* self) noexcept {
  const auto job = static_cast<uint32_t>(ticket_.load(std::memory_order_relaxed) >> 32) + 1;
  // Close the last job first: a helper mid-look must not pair the old ticket with the new work.
  ticket_.store(static_cast<uint64_t>(job) << 32 | 0x7fffffffu, std::memory_order_release);
  call_.store(call, std::memory_order_release);
  self_.store(self, std::memory_order_release);
  count_.store(count, std::memory_order_release);
  done_.store(0, std::memory_order_release);
  ticket_.store(static_cast<uint64_t>(job + 1) << 32, std::memory_order_release);
  while (take(job + 1)) {
  }
  Patience patience;
  while (done_.load(std::memory_order_acquire) != count) patience.wait();
}

void* Crew::main(void* self) {
  static_cast<Crew*>(self)->help();
  return nullptr;
}

void Crew::help() noexcept {
  disableDenormals();
  pthread_setname_np(pthread_self(), "ion-tracks");
  ids_[static_cast<std::size_t>(place_.fetch_add(1))] = gettid();
  arrived_.fetch_add(1, std::memory_order_release);
  auto shift = shift_.load(std::memory_order_acquire);
  Patience patience;
  while (!quit_.load(std::memory_order_acquire)) {
    if (!awake_.load(std::memory_order_acquire)) {
      shift_.wait(shift, std::memory_order_acquire);
      shift = shift_.load(std::memory_order_acquire);
      continue;
    }
    const auto job = static_cast<uint32_t>(ticket_.load(std::memory_order_acquire) >> 32);
    if (take(job))
      patience.renew();
    else
      patience.wait();
  }
}

}  // namespace ion
