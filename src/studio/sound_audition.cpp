#include "studio/sound_audition.h"

#include <algorithm>
#include <cmath>

namespace ion {
SoundAudition::~SoundAudition() {
  reclaim();
  delete active_;
  delete previous_;
}
void SoundAudition::retire(SoundPreview* old) noexcept {
  if (!old) return;
  old->retired = retired_.load();
  while (!retired_.compare_exchange_weak(old->retired, old)) {
  }
}
void SoundAudition::reclaim() noexcept {
  auto* p = retired_.exchange(nullptr);
  while (p) {
    auto* next = p->retired;
    delete p;
    p = next;
  }
}
void SoundAudition::select(SoundPreview* next) noexcept {
  if (!active_ && !next) return;
  // A local pad hit targets the current preview only. Keep its other
  // voices alive so simultaneous pads, tails and choke groups work.
  if (next && !next->synth) {
    if (active_ && next->track == active_->track && active_->synth->type() == EngineType::Drum) {
      for (uint8_t note = 0; note < 128; ++note) {
        if (!next->strike[note]) continue;
        active_->synth->noteOn(note, next->strike[note]);
        active_->strike[note] = next->strike[note];
        strikeLeft_ = kSampleRate * 4 / 5;
      }
    }
    retire(next);
    return;
  }
  if (next && (next->track < 0 || next->track >= kTrackCount)) {
    retire(next);
    return;
  }
  // Fast key repeats can enqueue several choices for one callback. Only
  // the last needs to fade up from what the listener actually heard.
  if (!elapsed_ && active_) {
    retire(active_);
  } else {
    retire(previous_);
    previous_ = active_;
  }
  if (previous_ && next && previous_->track != next->track) {
    retire(previous_);
    previous_ = nullptr;
  }
  active_ = next;
  elapsed_ = 0;
  strikeLeft_ = 0;
}
void SoundAudition::start(const std::array<uint8_t, 128>& held, const std::array<uint8_t, 128>& velocities, bool pedal,
                          int bend, int wheel) noexcept {
  if (!active_) return;
  auto& synth = *active_->synth;
  synth.pitchBend(bend);
  synth.controlChange(1, static_cast<uint8_t>(std::clamp(wheel, 0, 127)));
  if (pedal) synth.controlChange(64, 127);
  for (uint8_t i = 0; i < 128; ++i) {
    if (synth.type() != EngineType::Drum && (held[i] || (pedal && velocities[i]))) {
      synth.noteOn(i, std::max<uint8_t>(1, velocities[i]));
      if (!held[i]) synth.noteOff(i);
      active_->strike[i] = 0;
    } else if (active_->strike[i]) {
      synth.noteOn(i, active_->strike[i]);
      strikeLeft_ = kSampleRate * 4 / 5;
    }
  }
}
void SoundAudition::cancelStrike(uint8_t note) noexcept {
  if (!active_ || note >= 128 || !active_->strike[note]) return;
  active_->synth->noteOff(note);
  active_->strike[note] = 0;
}
void SoundAudition::panic() noexcept {
  if (active_) {
    active_->synth->allNotesOff();
    active_->strike.fill(0);
  }
  if (previous_) previous_->synth->allNotesOff();
  strikeLeft_ = 0;
}
void SoundAudition::tempo(double bpm) noexcept {
  if (active_) active_->synth->setTempo(bpm);
}
void SoundAudition::render(int t, float* l, float* r, std::size_t n) noexcept {
  if (!blending(t)) return;
  // The saved synth continues running into l/r. Keep its envelopes, pedal
  // and sample use correct even while it is completely inaudible.
  std::array<float, kBlockSize> al{}, ar{}, bl{}, br{};
  if (previous_) previous_->synth->render(al.data(), ar.data(), n);
  if (active_) {
    auto first = strikeLeft_ > 0 ? std::min(static_cast<std::size_t>(strikeLeft_), n) : n;
    active_->synth->render(bl.data(), br.data(), first);
    if (strikeLeft_ && (strikeLeft_ -= static_cast<int>(first)) == 0)
      for (uint8_t key = 0; key < 128; ++key) cancelStrike(key);
    if (first < n) active_->synth->render(bl.data() + first, br.data() + first, n - first);
  }
  // A new drum starts at zero. Fade the old program out, preserving
  // the new hit's full attack even during the first eight milliseconds.
  const bool drums = active_ && active_->synth->type() == EngineType::Drum;
  for (std::size_t i = 0; i < n; ++i) {
    const float x = std::min(1.f, static_cast<float>(elapsed_ + static_cast<int>(i) + 1) / fade);
    if (drums) {
      l[i] = (1 - x) * (previous_ ? al[i] : l[i]) + bl[i];
      r[i] = (1 - x) * (previous_ ? ar[i] : r[i]) + br[i];
    } else {
      l[i] = std::lerp(previous_ ? al[i] : l[i], active_ ? bl[i] : l[i], x);
      r[i] = std::lerp(previous_ ? ar[i] : r[i], active_ ? br[i] : r[i], x);
    }
  }
  elapsed_ = std::min(fade, elapsed_ + static_cast<int>(n));
  if (elapsed_ == fade && previous_) {
    retire(previous_);
    previous_ = nullptr;
  }
}
}  // namespace ion
