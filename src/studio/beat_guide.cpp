#include "studio/beat_guide.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

#include "engine/fx/effects.h"
#include "library/audio_excerpt.h"

namespace ion {
namespace {
constexpr uint8_t pcm[] = {
#include "click_pcm.inc"
};
constexpr int ready = 4;
constexpr int slot = 3;
}  // namespace
ClickSample loadClick(const std::filesystem::path& file) {
  ClickSample result;
  if (file.empty()) {
    static_assert(sizeof(pcm) == 4096 * 2);
    result.length = static_cast<int>(sizeof(pcm) / 2);
    for (int i = 0; i < result.length; ++i) {
      auto word = static_cast<int16_t>(pcm[2 * i] + 256 * pcm[2 * i + 1]);
      result.samples[i] = static_cast<float>(word) / 30000.f;
    }
    return result;
  }
  const auto data = readExcerpt(file, 0, 48000);
  const auto& s = data.stereo;
  // Choose the stronger channel so a polarity-reversed stereo sample will
  // not vanish when reduced to a centered mono timing cue.
  float peak = 0;
  int ch = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (std::abs(s[i]) <= peak) continue;
    peak = std::abs(s[i]);
    ch = static_cast<int>(i % 2);
  }
  if (!(peak > 1e-6f && peak <= 16.f))
    throw std::invalid_argument("Choose a file with a clear hit in its first second");
  std::size_t start = static_cast<std::size_t>(ch);
  while (start < s.size() && std::abs(s[start]) < peak * .05f) start += 2;
  const auto count = std::min((s.size() - start + 1) / 2, result.samples.size());
  if (count < 8) throw std::invalid_argument("This click is too short");
  auto& out = result.samples;
  for (std::size_t i = 0; i < count; ++i) {
    const auto fade =
        std::min(1.f, static_cast<float>(count - 1 - i) / static_cast<float>(std::min<std::size_t>(480, count / 4)));
    out[i] = s[start + 2 * i] * fade;
  }
  peak = 0;
  for (float v : out) peak = std::max(peak, std::abs(v));
  if (peak < 1e-6f) throw std::invalid_argument("Choose a file with a stronger attack");
  for (auto& v : out) v /= peak;
  result.length = static_cast<int>(count);
  return result;
}
BeatGuide::BeatGuide() {
  bank_[0] = loadClick();
  configure({});
}
void BeatGuide::configure(BeatOptions settings) noexcept {
  auto pack = [](int value, int low, int high, int shift) {
    return static_cast<uint32_t>(std::clamp(value, low, high)) << shift;
  };
  const auto data = pack(settings.mode, 0, 3, 0) | pack(-std::clamp(settings.level, -60, -6), 6, 60, 2) |
                    pack(settings.accent, 0, 12, 8) | pack(settings.division, 1, 4, 12) |
                    pack(settings.countBars, 0, 4, 15) | (settings.countAll ? 1u << 18 : 0);
  options_.store(data, std::memory_order_release);
}
void BeatGuide::sound(const ClickSample& click) noexcept {
  bank_[writer_] = click;
  bank_[writer_].length = std::clamp(click.length, 0, static_cast<int>(click.samples.size()));
  writer_ = spare_.exchange(writer_ | ready, std::memory_order_acq_rel) & slot;
}
void BeatGuide::clear() noexcept {
  for (auto& v : playing_) v.gain = 0;
  beat_.store(0, std::memory_order_relaxed);
  last_.store(-1, std::memory_order_relaxed);
}
void BeatGuide::begin(int64_t frame) noexcept {
  if (spare_.load(std::memory_order_acquire) & ready) {
    reader_ = spare_.exchange(reader_, std::memory_order_acq_rel) & slot;
    clear();
  }
  const auto incoming = options_.load(std::memory_order_acquire);
  if (incoming != packed_) {
    packed_ = incoming;
    current_.mode = packed_ & 3;
    current_.level = -static_cast<int>((packed_ >> 2) & 63);
    current_.accent = (packed_ >> 8) & 15;
    current_.division = (packed_ >> 12) & 7;
    current_.countBars = (packed_ >> 15) & 7;
    current_.countAll = packed_ & (1u << 18);
    normal_ = std::pow(10.f, static_cast<float>(current_.level) / 20.f);
    accent_ = std::pow(10.f, static_cast<float>(std::min(-3, current_.level + current_.accent)) / 20.f);
    if (current_.mode == 0) clear();
  }
  if (const auto t = test_.exchange(0)) hit(frame, t == 2 ? accent_ : normal_);
}
int BeatGuide::count(int request, bool armed) const noexcept {
  if (request >= 0) return std::min(4, request);
  return armed || current_.countAll ? current_.countBars : 0;
}
void BeatGuide::hit(int64_t frame, float gain) noexcept {
  playing_[next_] = {frame, gain};
  if (++next_ >= playing_.size()) next_ = 0;
}
void BeatGuide::pulse(int64_t frame, int64_t tick, int beatsPerBar, bool count, bool armed) noexcept {
  const bool main = tick % 24 == 0;
  const auto at = frame + Limiter::kLookahead;
  if (main) {
    const auto n = std::max(1, beatsPerBar);
    beat_.store(static_cast<int>((tick / 24 % n + n) % n) + 1, std::memory_order_relaxed);
    last_.store(at, std::memory_order_relaxed);
    pulses_.fetch_add(1, std::memory_order_relaxed);
  }
  if (current_.mode < (count ? 1 : armed ? 2 : 3) || tick % (24 / current_.division) != 0) return;
  hit(at, main ? (beat_.load(std::memory_order_relaxed) == 1 ? accent_ : normal_) : normal_ * .5f);
}
void BeatGuide::render(float* left, float* right, std::size_t n, int64_t frame) noexcept {
  const auto& sample = bank_[reader_];
  for (auto& v : playing_) {
    if (v.gain == 0) continue;
    auto begin = std::max(frame, v.start);
    auto end = std::min(frame + static_cast<int64_t>(n), v.start + sample.length);
    for (auto at = begin; at < end; ++at) {
      const auto value = sample.samples[static_cast<std::size_t>(at - v.start)] * v.gain;
      const auto i = static_cast<std::size_t>(at - frame);
      left[i] = std::clamp(left[i] + value, -1.f, 1.f);
      right[i] = std::clamp(right[i] + value, -1.f, 1.f);
    }
    if (frame + static_cast<int64_t>(n) >= v.start + sample.length) v.gain = 0;
  }
}
}  // namespace ion
