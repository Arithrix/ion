#include "engine/midi_output.h"

#include <algorithm>
#include <cmath>

#include "engine/module.h"
#include "studio/expression.h"

namespace ion {
namespace {
constexpr auto bit(GateSource source) {
  return static_cast<uint8_t>(source);
}
constexpr int controlInterval = kSampleRate / 120;
}  // namespace

void MidiOutput::arm() noexcept {
  generation_.fetch_or(1, std::memory_order_release);
}
void MidiOutput::disarm() noexcept {
  generation_.fetch_and(~1u, std::memory_order_acq_rel);
  generation_.fetch_add(2, std::memory_order_release);
}
void MidiOutput::invalidate() noexcept {
  generation_.fetch_add(2, std::memory_order_acq_rel);
}
void MidiOutput::cycle(int64_t frame, int64_t timeNs) noexcept {
  frame_ = frame;
  time_ = timeNs;
}
void MidiOutput::reset() noexcept {
  states_.fill({});
  clock_ = ClockSend::Off;
  playing_ = preview_ = false;
  run_ = 0;
  lastPosition_ = -1;
  lastDue_ = 0;
}
void MidiOutput::begin(int64_t frame) noexcept {
  at(frame);
  const auto now = generation();
  if (local_ != now) {
    reset();
    local_ = now;
  }
}
void MidiOutput::panic() noexcept {
  if (!active()) return;
  invalidate();
  begin(at_);
}

void MidiOutput::send(MidiMessage msg, int64_t frame) noexcept {
  if (!active()) return;
  // Convert only the short within-cycle delta. Multiplying absolute frame
  // numbers by nanoseconds overflows on a long running interface.
  const auto due = time_ + (frame - frame_) * 1'000'000'000LL / kSampleRate + config_.delayMs * 1'000'000LL;
  lastDue_ = std::max<int64_t>(lastDue_, due);
  if (!queue_.push({frame, lastDue_, local_, msg})) {
    ++overflows_;
    invalidate();
    local_ = 0;
  }
}
void MidiOutput::voice(int t, uint8_t type, int a, int b) noexcept {
  if (!route(t)) return;
  auto channel = config_.tracks[t].channel - 1;
  send({static_cast<uint8_t>(type | channel), static_cast<uint8_t>(a), static_cast<uint8_t>(b)}, at_);
}

void MidiOutput::release(int t, uint8_t mask) noexcept {
  auto& state = states_[t];
  if (state.pedal && (mask & bit(GateSource::Controller))) {
    voice(t, 0xb0, 64, 0);
    state.pedal = false;
  }
  for (int key = 0; key < 128; key++) {
    auto& held = state.owners[key];
    if (!(held & mask)) continue;
    held &= static_cast<uint8_t>(~mask);
    if (!held) voice(t, 0x80, key);
  }
}
void MidiOutput::clearRoute(int t) noexcept {
  auto& state = states_[t];
  release(t);
  for (int p = 0; p < kExpressionCount; p++)
    if (state.expression[p]) expression(t, p, 0);
  state = {};
}

void MidiOutput::configure(const MidiRouting& next) noexcept {
  if (config_ == next || midiRoutingError(next)) return;
  if (active()) {
    for (int t = 0; t < kMaxTracks; t++) {
      const auto& old = config_.tracks[t];
      const auto& route = next.tracks[t];
      if (old.channel != route.channel || old.transpose != route.transpose)
        clearRoute(t);
      else {
        if (!route.thru && old.thru) release(t, bit(GateSource::Controller));
        if (!old.notesOnly && route.notesOnly)
          for (int p = 0; p < kExpressionCount; p++)
            if (states_[t].expression[p]) expression(t, p, 0);
        if (old.cc != route.cc) states_[t].initialized = false;
      }
      if (config_.audition && !next.audition) {
        uint8_t mask = bit(GateSource::Audition) | bit(GateSource::Pad);
        if (preview_) mask |= bit(GateSource::Tracker);
        release(t, mask);
      }
    }
    if (clock_ != ClockSend::Off && config_.clock != next.clock) {
      if (clock_ == ClockSend::Transport) send({0xfc}, at_);
      clock_ = ClockSend::Off;
    }
  }
  config_ = next;
}
void MidiOutput::expression(int t, int p, int value) noexcept {
  auto& old = states_[t].expression[p];
  if (old == value || !route(t)) return;
  old = value;
  send(expressionMessage(p, config_.tracks[t].channel - 1, static_cast<float>(value)), at_);
}
void MidiOutput::controller(int t, MidiMessage msg) noexcept {
  const auto& r = config_.tracks[t];
  if (!enabled(t) || !r.thru || r.notesOnly) return;
  if (auto change = expressionEvent(msg)) expression(t, change->param, change->value);
}

void MidiOutput::dispatch(int t, MidiMessage msg, GateSource source) noexcept {
  if (!enabled(t) || msg.data1 > 127 || msg.data2 > 127) return;
  const auto& route = config_.tracks[t];
  if (source == GateSource::Controller && !route.thru) return;
  if (source != GateSource::Controller && (source != GateSource::Tracker || preview_) && !config_.audition) return;
  auto& state = states_[t];
  if (source == GateSource::Controller && msg.type() == 0xb0) {
    if (msg.data1 == 64) {
      bool down = msg.data2 >= 64;
      if (state.pedal != down) voice(t, 0xb0, 64, msg.data2);
      state.pedal = down;
    } else if (msg.data1 == 120 || msg.data1 == 123)
      release(t, bit(source));
    return;
  }
  if (msg.type() != 0x80 && msg.type() != 0x90) return;
  bool down = msg.type() == 0x90 && msg.data2;
  int key = msg.data1 + route.transpose;
  if (key < 0 || key > 127) {
    if (down) ++clipped_;
    return;
  }
  auto& owners = state.owners[key];
  if (down) {
    if (owners) voice(t, 0x80, key);
    owners |= bit(source);
    voice(t, 0x90, key, msg.data2);
    notes_[t].fetch_add(1, std::memory_order_relaxed);
  } else if (owners & bit(source)) {
    owners &= static_cast<uint8_t>(~bit(source));
    if (!owners) voice(t, 0x80, key, msg.data2);
  }
}

void MidiOutput::prepare(const Module& m, bool playing, bool preview, bool external, uint32_t run,
                         double tick) noexcept {
  if (!active()) return;
  preview_ = playing && preview;
  playing &= (!preview_ || config_.audition);
  const bool starting = playing && (!playing_ || run_ != run);
  run_ = run;
  playing_ = playing;
  // F10 may follow a master. Never retransmit its clock or create a loop.
  const auto requested = playing && !preview && !external ? config_.clock : ClockSend::Off;
  if (requested != clock_) {
    if (clock_ == ClockSend::Transport) send({0xfc}, at_);
    clock_ = requested;
    if (clock_ == ClockSend::Transport) {
      auto spp = static_cast<int64_t>(std::floor(tick / 6.0 + 1e-8));
      if (spp > 0 && spp < 16384) {
        send({0xf2, static_cast<uint8_t>(spp & 127), static_cast<uint8_t>(spp >> 7)}, at_);
        send({0xfb}, at_);
      } else
        send({0xfa}, at_);
    }
    lastPosition_ = -1;
    nextPulse_ = tick;
    lastTick_ = tick;
  }
  routing_.prepare(m.values_, m.tracks_);
  for (int t = 0; t < kMaxTracks; t++) {
    if (!route(t)) continue;
    const auto& r = config_.tracks[t];
    auto& state = states_[t];
    // GroupRouting::sends includes the track, solo selection and parent mute.
    const bool audible = routing_.track(t).sends;
    if (!audible) {
      if (state.audible) clearRoute(t);
      state.audible = false;
      continue;
    }
    const bool wasMuted = !state.audible;
    state.audible = true;
    if (preview_ && !config_.audition) continue;
    if ((starting || wasMuted) && playing_ && !preview_ && r.program) voice(t, 0xc0, r.program - 1);
    // When thru is off only the project's automation and base values
    // are eligible. A live controller touch can still affect Ion itself.
    if (!r.notesOnly) {
      for (int p = 0; p < kExpressionCount; p++) {
        auto ref = expressionRef(t, p);
        float lane = m.seq_.automated_[ParamStore::index(ref)];
        float value = r.thru ? m.values_[t][ref.index] : (playing_ && std::isfinite(lane)) ? lane : m.store_.get(ref);
        expression(t, p, static_cast<int>(std::lround(value)));
      }
    }
    if (at_ < state.sampleAt && !starting && state.initialized) continue;
    state.sampleAt = at_ + controlInterval;
    for (int i = 0; i < kMidiOutSlots; i++) {
      int cc = r.cc[i];
      if (!cc) continue;
      const auto ref = midiOutputRef(t, i);
      int current = std::clamp(static_cast<int>(std::lround(m.values_[t][ref.index])), 0, 127);
      // No burst of default values just from opening an idle port.
      if ((starting || (!state.initialized && playing_)) || (state.initialized && state.values[i] != current))
        voice(t, 0xb0, cc, current);
      state.values[i] = current;
    }
    state.initialized = true;
  }
}

void MidiOutput::pulse(const Timeline& time, int64_t position, int64_t count) noexcept {
  if (!active() || clock_ == ClockSend::Off || !count) return;
  // Preserve fractional distance across a range loop, including a one-row
  // loop whose length is not an integral multiple of a MIDI clock tick.
  const double tick = time.tickAt(position);
  if (position != lastPosition_ || std::abs(tick - lastTick_) > 1.e-7)
    nextPulse_ = tick + std::clamp(nextPulse_ - lastTick_, 0., 1.);
  auto end = position + count;
  while (nextPulse_ < time.ticks()) {
    auto frame = time.frameAtTick(nextPulse_);
    if (frame >= end) break;
    send({0xf8}, at_ + std::max<int64_t>(0, frame - position));
    nextPulse_ += 1.;
  }
  lastPosition_ = end;
  lastTick_ = time.tickAt(end);
}
void MidiOutput::finish() noexcept {
  if (!active()) return;
  if (clock_ == ClockSend::Transport) send({0xfc}, at_);
  clock_ = ClockSend::Off;
  preview_ = playing_ = false;
  for (int t = 0; t < kMaxTracks; t++)
    if (route(t)) {
      release(t, bit(GateSource::Tracker));
      states_[t].sampleAt = 0;
    }
}
}  // namespace ion
