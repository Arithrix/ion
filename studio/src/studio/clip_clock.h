#pragma once

#include <array>
#include <cstdint>

#include "studio/song.h"

namespace ion {
// On the render thread only. Keep enough anchors to reach behind a trimmed
// clip and back to the beginning of its pattern, even at one row per beat.
// Allocated with the sequencer, never when clocking starts or a plan changes.
class ClipClock {
 public:
  struct Anchor {
    int64_t frame;
    double period;  // position of subdivisions within this pulse
    double error;   // fitted phase minus exact phase in MIDI ticks
    double step;    // fitted ticks per frame
  };
  void tick(int64_t frame, double period, bool reset) noexcept;
  // Position relative to the latest pulse. Past positions use the actual
  // tick history. Future dates are projections for fades and reverse starts.
  Anchor at(double relative, int pin = -1) const noexcept;
  // Save the original clock alignment of absolute takes longer than the
  // pulse ring. Only their origin and fade start need to be retained.
  void capture(const std::vector<double>& positions, double pulse, bool remap = false) noexcept;
  void clearPins() noexcept { saved_ = 0; }
  const Anchor& current() const noexcept { return anchors_[head_]; }

 private:
  static constexpr unsigned capacity = 2 * kMaxRows * 24 + 2;
  const Anchor& past(unsigned age) const noexcept { return anchors_[(head_ + capacity - age) % capacity]; }
  std::array<Anchor, capacity> anchors_;
  unsigned head_ = 0, count_ = 0;
  struct Pin {
    double position;
    Anchor anchor;
  };
  std::array<Pin, 2 * kMaxSongClips> pins_, scratch_;
  std::size_t saved_ = 0;
};
}  // namespace ion
