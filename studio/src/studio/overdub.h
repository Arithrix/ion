#pragma once

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "studio/song.h"

namespace ion {
class Session;
class Module;

bool pedalIsMapped(const Session& s, int channel);
enum class ExpressionCapture { Off, Pattern, Song };

struct CaptureTarget {
  int track = 0, order = 0, row = 0, step = 1;
  double gate = .9;
  bool quantize = true, allChannels = false;
  ExpressionCapture expression = ExpressionCapture::Off;
};

// Control-thread MIDI recorder. Note-on positions belong to the audio clock.
// Each continuous run or stopped key group is one possible undo step.
class Overdub {
 public:
  void arm(Session& s, Module& m);
  std::string drain(Session& s, Module& m, CaptureTarget& target, bool finish = false);

 private:
  struct Held {
    int key;
    int channel() const { return key / 128; }
    std::string pattern;
    Note note;
    double start;
    bool pedal = false;
  };
  std::vector<Held> held_;
  struct LastGesture {
    std::string pattern;
    double at = -1;
    float value = 0;
  };
  std::array<std::array<LastGesture, kExpressionCount>, kTrackCount> gestures_{};
  std::set<int> stepHeld_;
  std::array<bool, 16> pedals_{};
  uint32_t token_ = 0, run_ = 0, dropped_ = 0;
  uint64_t group_ = 0;
};
}  // namespace ion
