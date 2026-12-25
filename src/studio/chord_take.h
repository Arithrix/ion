#pragma once

#include <bitset>
#include <cstdint>
#include <string>
#include <vector>

#include "studio/pads.h"

namespace ion {
class Session;
class Module;
struct InputEcho;

// A controller take lives on the control thread until reviewed. Keep the raw
// timing so users can compare their performance with fixed steps after playing.
class ChordTake {
 public:
  void arm(Session& session, Module& module, int track, Chord shape, bool pads, const PadLayout* page = nullptr);
  void drain(Session& session, Module& module, bool finish = false);
  void cancel(Session& session);
  void remove(int index);
  std::vector<Chord> slots(bool timed) const;
  bool armed() const { return token_ != 0; }
  bool pads() const { return pads_; }
  bool mapped() const { return pads_ && bank_.mapped; }
  bool pedal() const { return pedal_; }
  int channel() const { return channel_; }
  int count() const { return static_cast<int>(strikes_.size()); }
  int capacity() const { return capacity_; }
  const std::vector<int>& pitches() const { return pitches_; }
  std::vector<int> monitored() const;
  const std::string& warning() const { return warning_; }

 private:
  struct Strike {
    Chord chord;
    bool playing;
    double start, release, next;
  };
  std::vector<Strike> strikes_;
  std::vector<int> pitches_;
  std::bitset<128> held_;
  Chord shape_;
  ChordPads bank_{};
  PadLayout layout_{};
  std::string warning_;
  uint32_t token_ = 0, run_ = 0, dropped_ = 0;
  int channel_ = 0, pad_ = -1, velocity_ = 0, capacity_ = 0;
  double start_ = 0;
  bool pads_ = false, pedal_ = false, connected_ = false;

  void receive(Session& session, const InputEcho& event);
  void close(const Harmony& h, double at);
  void release();
};
}  // namespace ion
