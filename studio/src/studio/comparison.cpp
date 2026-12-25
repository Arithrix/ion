#include "studio/comparison.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ion {
std::size_t Comparison::frames() const {
  return std::max(side[0].frames(), side[1].frames());
}
bool Comparison::measurable() const {
  for (const auto& a : side)
    if (!std::isfinite(a.loudness) || a.loudness < -70 || a.loudness > 12) return false;
  return true;
}
float Comparison::matchGain(int which) const {
  if (!measurable()) return 1;
  return std::pow(10.f, std::min(0.f, side[1 - which].loudness - side[which].loudness) * .05f);
}

ComparisonPlayer::~ComparisonPlayer() {
  delete pending_.exchange(nullptr);
  delete active_;
  reclaim();
}
void ComparisonPlayer::play(std::shared_ptr<const Comparison> pair, bool alternative, bool matchOn) {
  if (!pair || !pair->frames() || pair->side[0].stereo.size() % 2 || pair->side[1].stereo.size() % 2)
    throw std::invalid_argument("An A/B comparison needs stereo samples");
  auto holder = new Holder{pair, {pair->matchGain(0), pair->matchGain(1)}};
  select(alternative);
  match(matchOn);
  rewind_.store(false);
  enabled_.store(true);
  delete pending_.exchange(holder);
  reclaim();
}
void ComparisonPlayer::stop() noexcept {
  enabled_.store(false);
  delete pending_.exchange(nullptr);
  reclaim();
}
void ComparisonPlayer::retire() noexcept {
  auto* old = retired_.load();
  do {
    active_->next = old;
  } while (!retired_.compare_exchange_weak(old, active_));
  active_ = nullptr;
}
void ComparisonPlayer::reclaim() noexcept {
  for (auto* p = retired_.exchange(nullptr); p;) {
    auto* next = p->next;
    delete p;
    p = next;
  }
}
namespace {
float approach(float value, float target) noexcept {
  constexpr float step = 1.f / 240;  // 5 ms at the engine rate.
  return value + std::clamp(target - value, -step, step);
}
float edge(std::size_t position, std::size_t length) noexcept {
  // Short fades at loop edges keep cut-off tails and nonzero starts quiet.
  if (position >= length) return 0.f;
  return std::min(1.f, static_cast<float>(std::min(position, length - 1 - position)) / 96.f);
}
float read(const ReferenceAudio& ref, std::size_t pos, int channel) noexcept {
  if (pos >= ref.frames()) return 0.f;
  const float value = ref.stereo[2 * pos + channel];
  return std::isfinite(value) ? std::clamp(value, -1.f, 1.f) : 0.f;
}
}  // namespace

void ComparisonPlayer::apply(float* output, std::size_t frames) noexcept {
  if (!active_ && !pending_.load(std::memory_order_acquire)) return;
  const auto side = alternative_.load() ? 1.f : 0.f;
  const auto level = match_.load() ? 1.f : 0.f;
  if (auto* next = pending_.exchange(nullptr)) {
    if (active_) retire();
    active_ = next;
    pos_ = 0;
    blend_ = side;
    level_ = level;
    wet_ = 0;
  }
  if (!active_) return;
  const auto goal = enabled_.load() ? 1.f : 0.f;
  if (rewind_.exchange(false)) pos_ = 0;
  const auto& pair = *active_->pair;
  const auto& a = pair.side[0];
  const auto& b = pair.side[1];
  const auto period = pair.frames();
  for (std::size_t i = 0; i < frames; ++i) {
    wet_ = approach(wet_, goal);
    if (wet_ <= 0.f) {
      retire();
      pos_ = 0;
      break;
    }
    blend_ = approach(blend_, side);
    level_ = approach(level_, level);
    const float ga = (1.f - blend_) * edge(pos_, a.frames()) * (1.f + level_ * (active_->gain[0] - 1.f));
    const float gb = blend_ * edge(pos_, b.frames()) * (1.f + level_ * (active_->gain[1] - 1.f));
    for (int ch = 0; ch < 2; ++ch) {
      float& out = output[2 * i + ch];
      out = (1.f - wet_) * out + wet_ * (ga * read(a, pos_, ch) + gb * read(b, pos_, ch));
    }
    if (++pos_ == period) pos_ = 0;
  }
  position_.store(pos_, std::memory_order_relaxed);
}
}  // namespace ion
