#pragma once

#include <vector>

#include "studio/song.h"

namespace ion {

// Each step is relative to a straight grid division, before song swing.
// Missing source beats keep the player's timing, velocity and gate.
struct GrooveStep {
  double shift = 0;               // percent of a grid division
  double velocity = 0, gate = 0;  // zero leaves this property alone
  bool present = true;
  int observations = 0;
  bool operator==(const GrooveStep&) const = default;
};

struct GrooveRange {
  int track = 0, lastTrack = 0;  // inclusive
  int from = 0, end = 0;         // [from,end), local rows
  std::vector<int> pitches;
  bool operator==(const GrooveRange&) const = default;
};

struct Groove {
  int divisions = 4;              // steps per beat, including triplets
  double strength = 100;          // pull toward destination time, percent
  double accent = 0, length = 0;  // borrow velocity and gate, percent
  double swing = 0;               // extra displacement of odd divisions, percent
  double offset = 0;              // move every attack, percent of division
  double jitter = 0;              // maximum humanization, percent of division
  int dynamics = 0;               // maximum velocity deviation
  int seed = 1;
  double group = 15;              // chord grouping window, percent of division
  std::vector<GrooveStep> steps;  // empty means straight grid
  bool operator==(const Groove&) const = default;
};

inline constexpr int kGrooveSteps = 384;
struct GrooveChange {
  Note before, after;
};
struct GrooveResult {
  std::vector<Note> notes;
  std::vector<GrooveChange> preview;
  int attacks = 0, changed = 0, limited = 0;
};

std::vector<GrooveStep> learnGroove(const Pattern& pattern, const GrooveRange& range, int rowsPerBeat, int divisions,
                                    int cycle, double group);
GrooveResult applyGroove(const Pattern& pattern, const GrooveRange& range, int rowsPerBeat, const Groove& spec);
}  // namespace ion
