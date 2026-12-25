#include "studio/loudness_range.h"

#include <algorithm>
#include <cmath>

namespace ion {
void LoudnessRange::push(double power) noexcept {
  if (!(power > 0) || !std::isfinite(power)) return;
  const double lu = -.691 + 10. * std::log10(power);
  if (lu < -70.) return;
  const auto index =
      static_cast<size_t>(std::clamp(std::lround((lu + 70.) * resolution), 0L, static_cast<long>(bins_.size() - 1)));
  bins_[index].add(power);
  total_.add(power);
  const auto threshold = .01 * total_.sum / static_cast<double>(total_.count);
  uint64_t below = 0;
  size_t first = 0;
  // A bin spanning the relative gate is classified by its average power.
  for (; first < bins_.size(); ++first) {
    const auto& bin = bins_[first];
    if (bin.count && bin.sum >= threshold * static_cast<double>(bin.count)) break;
    below += bin.count;
  }
  if (below >= total_.count) return;
  const auto last = total_.count - below - 1;
  const uint64_t low = (last * 10 + 50) / 100;
  const uint64_t high = (last * 95 + 50) / 100;
  uint64_t cursor = 0;
  double start = -1;
  for (size_t i = first; i < bins_.size(); ++i) {
    const auto& bin = bins_[i];
    cursor += bin.count;
    if (start < 0 && cursor > low) start = bin.sum / static_cast<double>(bin.count);
    if (cursor > high) {
      range_ = static_cast<float>(10. * std::log10(bin.sum / (static_cast<double>(bin.count) * start)));
      return;
    }
  }
}
}  // namespace ion
