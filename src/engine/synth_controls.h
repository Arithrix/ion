#pragma once

#include <array>
#include <cmath>
#include <cstdint>

#include "core/params.h"

namespace ion {
// Defer only key releases. The number of held keys stays bounded even
// under repeated notes, voice stealing and a long pedal-down gesture.
class DamperPedal {
 public:
  void strike(uint8_t key) noexcept { delayed_[key & 127] = false; }
  bool defer(uint8_t key) noexcept {
    if (down_) delayed_[key & 127] = true;
    return down_;
  }
  void control(uint8_t cc, uint8_t value, auto& engine) noexcept {
    if (cc == 120) {
      engine.allNotesOff();
      return;
    }
    if (cc != 64 && cc != 121 && cc != 123) return;
    const bool old = down_;
    down_ = cc == 64 && value >= 64;
    if (old && !down_) {
      for (uint8_t key = 0; key < 128; ++key)
        if (delayed_[key]) engine.noteOff(key);
      delayed_.fill(false);
    }
  }
  void clear() noexcept {
    delayed_.fill(false);
    down_ = false;
  }

 private:
  bool down_ = false;
  std::array<bool, 128> delayed_{};
};

inline constexpr ParamInfo kSynthLevel{"level", "Level", -24, 18, 0, Curve::Linear, Unit::Db, .25f, 2};
// Keep the unity default exact for existing projects, set initial values
// before the first render, and dezipper edits over the next 2 ms.
class SynthGain {
 public:
  void set(float db) noexcept {
    float next = std::pow(10.f, db * .05f);
    if (next == target_) return;
    target_ = next;
    if (!rendered_) current_ = next;
    remaining_ = rendered_ ? 96 : 0;
    step_ = (target_ - current_) / 96;
  }
  float tick() noexcept {
    rendered_ = true;
    if (remaining_) {
      current_ += step_;
      if (!--remaining_) current_ = target_;
    }
    return current_;
  }

 private:
  float current_ = 1, target_ = 1, step_ = 0;
  int remaining_ = 0;
  bool rendered_ = false;
};
}  // namespace ion
