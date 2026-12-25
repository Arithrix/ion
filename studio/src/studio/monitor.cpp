#include "studio/monitor.h"

namespace ion {
void OutputMonitor::apply(float* data, std::size_t frames) noexcept {
  comparison_.apply(data, frames);
  const auto selected = mode();
  const bool attenuate = dimmed();
  auto next = std::array<float, 4>{1, 0, 0, 1};
  switch (selected) {
    case Listen::Stereo:
      break;
    case Listen::Mono:
      next = {.5f, .5f, .5f, .5f};
      break;
    case Listen::Side:
      next = {.5f, -.5f, .5f, -.5f};
      break;
    case Listen::Left:
      next = {1, 0, 1, 0};
      break;
    case Listen::Right:
      next = {0, 1, 0, 1};
      break;
  }
  if (attenuate)
    for (auto& x : next) x *= .12589254f;  // -18 dB
  if (next != target_) {
    target_ = next;
    remaining_ = 240;  // five milliseconds irrespective of the callback quantum
    for (std::size_t i = 0; i < 4; ++i) step_[i] = (target_[i] - current_[i]) / 240.f;
  }
  if (!remaining_ && selected == Listen::Stereo && !attenuate) return;
  for (std::size_t i = 0; i < frames; ++i) {
    if (remaining_) {
      for (std::size_t k = 0; k < 4; ++k) current_[k] += step_[k];
      if (!--remaining_) current_ = target_;
    }
    const auto l = data[2 * i], r = data[2 * i + 1];
    data[2 * i] = current_[0] * l + current_[1] * r;
    data[2 * i + 1] = current_[2] * l + current_[3] * r;
  }
}
}  // namespace ion
