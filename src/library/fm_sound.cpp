#include "library/fm_sound.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "engine/engine.h"
#include "engine/fm/fm_engine.h"

namespace ion {
VoiceListener::VoiceListener() = default;
VoiceListener::~VoiceListener() = default;

VoiceSound VoiceListener::hear(const syx::Voice& voice) {
  constexpr int kHeld = 57600, kLength = 76800;
  static constexpr auto kBlock = static_cast<int>(kBlockSize);
  engine_ = std::make_unique<FmEngine>();  // no tails from the voice before
  engine_->loadVoice(voice);
  Sample sample;
  sample.frames = kLength / kBlock * kBlock;
  sample.data.assign(static_cast<std::size_t>(sample.frames + 2 * Sample::kGuard), 0);
  std::array<float, kBlockSize> left, right;
  bool held = false;
  for (int at = 0; at < sample.frames; at += kBlock) {
    if (at == 0) engine_->noteOn(60, 100), held = true;
    if (held && at >= kHeld) engine_->noteOff(60), held = false;
    left.fill(0);
    right.fill(0);
    engine_->render(left.data(), right.data(), kBlockSize);
    for (int i = 0; i < kBlock; ++i) {
      const float x = left[static_cast<std::size_t>(i)];
      sample.data[static_cast<std::size_t>(Sample::kGuard + at + i)] = x;
      sample.peak = std::max(sample.peak, std::abs(x));
    }
  }
  VoiceSound out{listenTo(sample), 0};
  constexpr int kSpan = 4800;
  double loudest = 1e-12, late = 0;
  for (int at = 0; at + kSpan <= kHeld; at += kSpan) {
    double sum = 0;
    for (int i = 0; i < kSpan; ++i) {
      const double x = sample.data[static_cast<std::size_t>(Sample::kGuard + at + i)];
      sum += x * x;
    }
    loudest = std::max(loudest, sum);
    if (at >= 48000 - kSpan) late = std::max(late, sum);
  }
  out.holdDb = static_cast<float>(10 * std::log10(std::max(late, 1e-12) / loudest));
  return out;
}
}  // namespace ion
