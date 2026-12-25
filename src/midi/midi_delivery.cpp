#include "midi/midi_delivery.h"

#include <algorithm>

namespace ion {
bool MidiDelivery::deliver(MidiMessage m) noexcept {
  if (!send_(context_, m)) return false;
  if (m.status >= 0xf0) {
    if (m.status == 0xfa || m.status == 0xfb) transport_ = true;
    if (m.status == 0xfc) transport_ = false;
    return true;
  }
  auto& c = channels_[m.channel()];
  c.used = true;
  switch (m.type()) {
    case 0x80:
      c.held[m.data1] = false;
      break;
    case 0x90:
      c.held[m.data1] = m.data2 != 0;
      break;
    case 0xb0:
      if (m.data1 == 64) c.pedal = m.data2 >= 64;
      if (m.data1 == 1) c.wheel = m.data2 != 0;
      break;
    case 0xd0:
      c.pressure = m.data1 != 0;
      break;
    case 0xe0:
      c.bend = m.data1 != 0 || m.data2 != 64;
      break;
    default:
      break;
  }
  return true;
}

bool MidiDelivery::silence() noexcept {
  // Retain unsent releases so a temporarily full device buffer can recover.
  if (transport_ && !deliver({0xfc})) return false;
  for (uint8_t i = 0; i < 16; ++i) {
    auto& c = channels_[i];
    if (!c.used) continue;
    auto send = [&](int type, int a = 0, int b = 0) {
      return deliver({static_cast<uint8_t>(type | i), static_cast<uint8_t>(a), static_cast<uint8_t>(b)});
    };
    if (c.pedal && !send(0xb0, 64, 0)) return false;
    for (int n = 0; n < 128; ++n)
      if (c.held[n] && !send(0x80, n)) return false;
    if (c.bend && !send(0xe0, 0, 64)) return false;
    if (c.pressure && !send(0xd0)) return false;
    if (c.wheel && !send(0xb0, 1)) return false;
    if (!send(0xb0, 123)) return false;
    c = {};
  }
  return true;
}

int64_t MidiDelivery::pump(int64_t nowNs) noexcept {
  constexpr int64_t poll = 400'000;
  for (int limit = 0; limit < 256; ++limit) {
    auto ticket = input_.generation();
    if (generation_ != ticket) {
      if (!silence()) return 2'000'000;
      generation_ = ticket;
    }
    if (!pending_) pending_ = input_.pop();
    if (!pending_) return poll;
    if (pending_->generation != generation_) {
      // A packet produced between the generation read and pop may
      // already belong to the next generation. Keep it across recovery.
      if (pending_->generation != input_.generation()) pending_.reset();
      continue;
    }
    if (pending_->dueNs > nowNs) return std::min(poll, pending_->dueNs - nowNs);
    if (input_.generation() != generation_) continue;
    if (!deliver(pending_->message)) {
      input_.invalidate();
      return 2'000'000;
    }
    pending_.reset();
  }
  return 0;
}
}  // namespace ion
