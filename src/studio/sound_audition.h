#pragma once

#include <array>
#include <atomic>
#include <memory>

#include "engine/engine.h"

namespace ion {

// A second instrument for one strip. It is prepared on the control thread.
// Hold any audition samples until the entire instrument retires on the
// control thread. The callback never manages reference counts.
struct SoundPreview {
  int track = 0;
  std::array<std::shared_ptr<const Sample>, 16> samples{};
  std::unique_ptr<Engine> synth;
  std::array<uint8_t, 128> strike{};  // local-only audition keys, zero for live input only
  SoundPreview* retired = nullptr;
};

class SoundAudition {
 public:
  ~SoundAudition();
  void select(SoundPreview* next) noexcept;
  void start(const std::array<uint8_t, 128>& held, const std::array<uint8_t, 128>& velocities, bool pedal, int bend,
             int wheel) noexcept;
  void render(int track, float* left, float* right, std::size_t count) noexcept;
  void cancelStrike(uint8_t note) noexcept;
  void tempo(double bpm) noexcept;
  void panic() noexcept;
  Engine* engine(int track) const noexcept {
    return active_ && track == active_->track ? active_->synth.get() : nullptr;
  }
  int track() const noexcept { return active_ ? active_->track : -1; }
  bool blending(int t) const noexcept { return t == track() || (previous_ && t == previous_->track); }
  void reclaim() noexcept;

 private:
  void retire(SoundPreview* old) noexcept;
  SoundPreview *active_ = nullptr, *previous_ = nullptr;
  std::atomic<SoundPreview*> retired_{};
  static constexpr int fade = kSampleRate / 125;  // 8 ms
  int elapsed_ = 0, strikeLeft_ = 0;
};
}  // namespace ion
