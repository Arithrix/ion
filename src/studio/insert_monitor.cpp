#include "studio/insert_monitor.h"

#include <algorithm>
#include <cmath>

namespace ion {
void DynamicsMeter::publish(const EffectActivity& reading) noexcept {
  for (std::size_t i = 0; i < 3; ++i) {
    levels_[i].store(reading.levels[i], std::memory_order_relaxed);
    changes_[i].store(reading.changes[i], std::memory_order_relaxed);
  }
}
EffectActivity DynamicsMeter::read() const noexcept {
  EffectActivity reading;
  for (std::size_t i = 0; i < 3; ++i) {
    reading.levels[i] = levels_[i].load(std::memory_order_relaxed);
    reading.changes[i] = changes_[i].load(std::memory_order_relaxed);
  }
  return reading;
}
unsigned InsertMonitor::address(int scope, int slot, EffectType type) noexcept {
  return static_cast<unsigned>(scope) << 24 | static_cast<unsigned>(slot) << 16 | static_cast<unsigned>(type) << 8;
}
void InsertMonitor::select(int scope, int slot, EffectType type, InsertFeed feed) noexcept {
  const int bands = type == EffectType::Multiband                                      ? 3
                    : (type == EffectType::DynamicEq || type == EffectType::Transient) ? 1
                                                                                       : 0;
  if (scope < 0 || scope >= kScopeCount || slot < 0 || slot >= kInsertSlots || !bands || feed == InsertFeed::Mix ||
      (static_cast<int>(feed) > bands && feed != InsertFeed::Delta)) {
    clear();
    return;
  }
  request_.store(address(scope, slot, type) | static_cast<unsigned>(feed), std::memory_order_relaxed);
}
InsertFeed InsertMonitor::selected(int scope, int slot, EffectType type) const noexcept {
  const unsigned req = request_.load(std::memory_order_relaxed);
  return (req & ~255u) == address(scope, slot, type) ? static_cast<InsertFeed>(req & 255u) : InsertFeed::Mix;
}
void InsertMonitor::begin() noexcept {
  const auto req = request_.load(std::memory_order_relaxed);
  // Fade the old feed out before listening to another, or to none.
  leaving_ = active_ != req && blend_ > 0;
  if (!leaving_) active_ = req;
  if (!active_) return;
  l_.fill(0);
  r_.fill(0);
}
bool InsertMonitor::matches(int scope, int slot, EffectType type) const noexcept {
  return active_ && (active_ & ~255u) == address(scope, slot, type);
}
EffectTap* InsertMonitor::before(const float* l, const float* r) noexcept {
  if ((active_ & 255u) == static_cast<unsigned>(InsertFeed::Delta)) {
    if (((active_ >> 8u) & 255u) == static_cast<unsigned>(EffectType::Multiband)) {
      // Compare to the dry sum after phase matching both crossovers.
      tap_.band = 3;
      return &tap_;
    }
    std::copy_n(l, kBlockSize, l_.begin());
    std::copy_n(r, kBlockSize, r_.begin());
    return nullptr;
  }
  tap_.band = static_cast<int>((active_ & 255u) - 1);
  return &tap_;
}
void InsertMonitor::after(const float* l, const float* r) noexcept {
  if ((active_ & 255u) == static_cast<unsigned>(InsertFeed::Delta) &&
      ((active_ >> 8u) & 255u) != static_cast<unsigned>(EffectType::Multiband))
    for (std::size_t i = 0; i < kBlockSize; ++i) {
      l_[i] = l[i] - l_[i];
      r_[i] = r[i] - r_[i];
    }
}
void InsertMonitor::listen(float* l, float* r) noexcept {
  if (!active_ && blend_ == 0) return;
  constexpr float step = 1.f / static_cast<float>(kBlockSize);
  auto limit = [](float v) { return std::isfinite(v) ? std::clamp(v * .5f, -.95f, .95f) : 0.f; };
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    blend_ = leaving_ ? std::max(0.f, blend_ - step) : std::min(1.f, blend_ + step);
    l[i] = std::lerp(l[i], limit(l_[i]), blend_);
    r[i] = std::lerp(r[i], limit(r_[i]), blend_);
  }
}
}  // namespace ion
