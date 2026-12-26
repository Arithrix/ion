#pragma once

#include <array>
#include <atomic>

#include "engine/engine.h"
#include "engine/fx/effect.h"

namespace ion {

struct DynamicsMeter {
  void publish(const EffectActivity& reading) noexcept;
  EffectActivity read() const noexcept;

 private:
  std::array<std::atomic<float>, 3> levels_{{-120, -120, -120}}, changes_{};
};

// Separate from mix state. A selected band or difference signal substitutes
// only the control-room output after metering and master recording.
enum class InsertFeed : uint8_t { Mix, Band1, Band2, Band3, Delta };
class InsertMonitor {
 public:
  void select(int scope, int slot, EffectType type, InsertFeed feed) noexcept;
  InsertFeed selected(int scope, int slot, EffectType type) const noexcept;
  void clear() noexcept { request_.store(0, std::memory_order_relaxed); }

  void begin() noexcept;
  bool matches(int scope, int slot, EffectType type) const noexcept;
  EffectTap* before(const float* l, const float* r) noexcept;
  void after(const float* l, const float* r) noexcept;
  void listen(float* l, float* r) noexcept;

 private:
  static unsigned address(int scope, int slot, EffectType type) noexcept;
  std::atomic<unsigned> request_{0};
  unsigned active_ = 0;
  std::array<float, kBlockSize> l_{}, r_{};
  EffectTap tap_{0, l_.data(), r_.data()};
  float blend_ = 0;
  bool leaving_ = false;
};

}  // namespace ion
