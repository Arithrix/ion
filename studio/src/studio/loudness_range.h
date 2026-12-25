#pragma once

#include <array>
#include <cstdint>

namespace ion {

// EBU Tech 3342 (2023). The caller supplies the mean K-weighted power of
// the last three seconds at 100 ms intervals. Store a bounded distribution
// instead of growing a sorted list for the lifetime of the live session.
class LoudnessRange {
 public:
  void push(double power) noexcept;
  void reset() noexcept {
    bins_.fill({});
    total_ = {};
    range_ = -1;
  }
  float value() const noexcept { return range_; }  // -1 means no eligible window
 private:
  struct Bin {
    uint64_t count = 0;
    double sum = 0.;
    void add(double power) noexcept {
      ++count;
      sum += power;
    }
  };
  static constexpr int resolution = 20;  // 0.05 LU
  std::array<Bin, 90 * resolution + 1> bins_{};
  Bin total_;
  float range_ = -1;
};
}  // namespace ion
