#include <algorithm>
#include <cmath>
#include <limits>

#include "engine/module.h"
#include "studio/clip_clock.h"
#include "studio/sequencer.h"

namespace ion {
namespace {
constexpr double kEpsilon = 1e-8;
constexpr double kFramesPerMinute = 60.0 * kSampleRate;
}  // namespace

// MIDI Start / Continue arm the transport. The first actual clock pulse starts
// playback. Pulse-aligned events always wait for their pulse. For subdivisions
// we interpolate within that interval using the measured tempo. A late pulse
// can never accumulate phase error over the following bars.
void Sequencer::followClock(bool enabled) noexcept {
  stop();
  follow_ = enabled;
  status_.external.store(enabled);
  status_.clockLost.store(false);
  if (enabled && m_.clock_.running() && m_.clock_.present()) waiting_ = true;
}

void Sequencer::clockRun() noexcept {
  if (!follow_) return;
  stop();
  waiting_ = true;
  status_.clockLost.store(false);
}

void Sequencer::clockStop() noexcept {
  if (clocked_ || waiting_) stop();
}

void Sequencer::clockTick(int64_t frame, int64_t tick) noexcept {
  if (!follow_ || (!waiting_ && !clocked_) || !timeline_) return;
  const auto& t = *timeline_;
  const bool locate = waiting_ || tick != lastTick_ + 1;
  if (locate) {
    // Song Position Pointer is in sixteenths. ClockFollower already converted
    // it into 24-PPQN ticks before the following Continue.
    PlayRequest sync{0, LoopMode::Song};
    sync.countBars = 0;
    start(sync);
    pulse_ = std::fmod(static_cast<double>(tick), t.ticks());
    if (pulse_ + kEpsilon >= t.ticks()) pulse_ = 0;
    seek(t.frameAtTick(pulse_));
    clocked_ = true;
    waiting_ = false;
    automate();
    prepareOutput();
  } else {
    pulse_ += 1;
  }
  const auto bpm = m_.clock_.bpm();
  const double fallback = t.rows[t.rowIndex(position_)].bpm;
  period_ = kFramesPerMinute / (24 * std::clamp(bpm > 0 ? bpm : fallback, 20., 400.));
  clipClock_->tick(frame, period_, locate);
  clipClock_->capture(t.clockPins, pulse_);
  m_.beatGuide_.pulse(frame, tick, t.beatsPerBar, false, token_ || m_.take_);
  lastTick_ = tick;
  pulseFrame_ = frame;
  status_.clockLost.store(false);
}

// The last fraction of a pulse holds if the controller runs late. The current
// pulse may be negative just after a loop whose length isn't an integral tick.
double Sequencer::localTick(int64_t frame) const noexcept {
  return std::max(0., pulse_ + std::clamp(static_cast<double>(frame - pulseFrame_) / period_, 0., 1. - kEpsilon));
}

int64_t Sequencer::dueFrame(double tick) const noexcept {
  if (tick + kEpsilon >= pulse_ + 1.) return std::numeric_limits<int64_t>::max();
  return pulseFrame_ + std::llround((tick - pulse_) * period_);
}

void Sequencer::clockedClips(std::size_t from, std::size_t to) noexcept {
  const auto& t = *timeline_;
  const int64_t first = m_.frames_ + static_cast<int64_t>(from);
  const int64_t end = m_.frames_ + static_cast<int64_t>(to);
  clockRegions_.render(
      t.clockRegions, [&](const ClockRegion& c) { return dueFrame(c.start) < end; },
      [&](const ClockRegion& c) {
        const auto begin = std::max(dueFrame(c.start), first);
        const auto stop = dueFrame(c.crop);
        const auto until = std::min(stop, end);
        if (until > begin) {
          const auto offset = from + static_cast<std::size_t>(begin - first);
          const int count = static_cast<int>(until - begin);
          const bool midway = c.start < enteredTick_;
          const auto out = beginClip(c.source.track, offset, midway);
          c.add(out.left, out.right, *clipClock_, pulse_, begin, count);
          endClip(c.source.track, offset, count, midway);
        }
        return stop > end;
      });
  entering_ = std::min(kDeclick, entering_ + static_cast<int>(to - from));
}

void Sequencer::renderClocked(std::size_t from, std::size_t to) noexcept {
  const auto& t = *timeline_;
  while (from < to) {
    const auto frame = m_.frames_ + static_cast<int64_t>(from);
    m_.midiOut_.at(frame);
    const auto boundary = dueFrame(t.ticks());
    if (boundary <= frame) {
      for (int track = 0; track < kTrackCount; ++track) release(track);
      cutClips(frame);
      pulse_ -= t.ticks();
      seek(0);
      clipClock_->clearPins();
      clipClock_->capture(t.clockPins, pulse_);
      status_.loops.fetch_add(1);
      automate();
      prepareOutput();
      continue;
    }
    int64_t next = std::min(boundary, m_.frames_ + static_cast<int64_t>(to));
    while (event_ < t.events.size()) {
      const Trigger& e = t.events[event_];
      const auto due = dueFrame(t.tickAt(e.frame));
      if (due > frame) {
        next = std::min(next, due);
        break;
      }
      reachRow();
      trigger(e);
      ++event_;
    }
    const auto end = static_cast<std::size_t>(next - m_.frames_);
    engines(from, end);
    clockedClips(from, end);
    from = end;
    position_ = std::min(t.duration() - 1, t.frameAtTick(localTick(next)));
  }
}

}  // namespace ion
