#pragma once

#include <atomic>
#include <deque>
#include <future>

#include "studio/freeze.h"
#include "ui/screens.h"

namespace ion::ui {
// Freezes tracks while you carry on: one recording at a time, in a process of its own.
class Freezer {
 public:
  ~Freezer();
  // Freezes the track, or thaws one that's playing its recording.
  void toggle(Context& c, int track);
  void tick(Context& c);
  bool busy() const { return work_.valid(); }

 private:
  struct Result {
    int track = 0;
    FrozenAudio audio;
    std::string error;
  };
  void next(Context& c);
  std::deque<int> waiting_;
  std::future<Result> work_;
  std::atomic<bool> cancel_ = false;
  uint64_t generation_ = 0;
};
}  // namespace ion::ui
