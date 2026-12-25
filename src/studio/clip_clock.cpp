#include "studio/clip_clock.h"

#include <algorithm>
#include <cmath>

#include "engine/engine.h"

namespace ion {
namespace {
constexpr double fastest = 60. * kSampleRate / (24. * 400.);
constexpr double slowest = 60. * kSampleRate / (24. * 20.);
}  // namespace

void ClipClock::tick(int64_t frame, double period, bool reset) noexcept {
  if (reset || count_ == 0) {
    clearPins();
    head_ = 0;
    count_ = 1;
    anchors_[head_] = {frame, period, 0., 1. / period};
    return;
  }
  // Keep the fitted playhead continuous across pulses. Correct drift by
  // changing the read rate over subsequent intervals instead of jumping the
  // read head on every packet. Use a shorter estimate than the FX tempo.
  const auto& last = current();
  const auto elapsed = static_cast<double>(frame - last.frame);
  const double phase = std::clamp(last.error + elapsed * last.step - 1., -1., 1.);
  auto estimate = [&](unsigned width) {
    const auto n = std::min(count_, width);
    return static_cast<double>(frame - past(n - 1).frame) / n;
  };
  // Suppress ordinary packet jitter. Follow a real tempo ramp within four
  // pulses, and react to very large jumps on the next pulse. Reserve a
  // little range outside 20–400 BPM so the phase actually converges there.
  const double recent = estimate(4);
  double interval = estimate(32);
  if (std::abs(recent - interval) > .035 * interval) interval = recent;
  if (std::abs(elapsed - recent) > .35 * recent) interval = elapsed;
  const double drift = std::copysign(std::max(0., std::abs(phase) - .06), phase);
  const double correction = 1. - phase * .03 - drift * .30;
  const double rate = std::clamp(correction / std::max(1., interval), .5 / slowest, 1.5 / fastest);
  head_ = (head_ + 1) % capacity;
  count_ = std::min(count_ + 1, capacity);
  anchors_[head_] = {frame, period, phase, rate};
}

void ClipClock::capture(const std::vector<double>& positions, double pulse, bool remap) noexcept {
  if (!count_) return;
  if (remap) {
    // A new immutable plan may insert or delete earlier clips. Match saved
    // anchors by tick instead of index, in one bounded pass on publication.
    std::size_t read = 0, n = 0;
    while (n < positions.size() && n < scratch_.size() && positions[n] <= pulse) {
      const auto pos = positions[n];
      while (read < saved_ && pins_[read].position < pos) ++read;
      scratch_[n] = {pos, read < saved_ && pins_[read].position == pos ? pins_[read].anchor : at(pos - pulse)};
      ++n;
    }
    std::copy_n(scratch_.begin(), n, pins_.begin());
    saved_ = n;
    return;
  }
  while (saved_ < positions.size() && saved_ < pins_.size() && positions[saved_] <= pulse) {
    const auto pos = positions[saved_];
    pins_[saved_++] = {pos, at(pos - pulse)};
  }
}

ClipClock::Anchor ClipClock::at(double relative, int pin) const noexcept {
  if (pin >= 0 && static_cast<std::size_t>(pin) < saved_) return pins_[pin].anchor;
  const auto age = static_cast<unsigned>(std::clamp(std::ceil(-relative - 1e-8), 0., static_cast<double>(count_ - 1)));
  auto anchor = past(age);
  const double distance = relative + age;
  auto offset = static_cast<int64_t>(std::llround(distance * anchor.period));
  // A subdivision that had not fired by the following clock is due then.
  if (age) offset = std::min(offset, past(age - 1).frame - anchor.frame);
  anchor.frame += offset;
  anchor.error += static_cast<double>(offset) * anchor.step - distance;
  return anchor;
}
}  // namespace ion
