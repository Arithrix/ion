#pragma once

#include <string>
#include <vector>

#include "studio/song.h"

namespace ion {
// Addresses raw pattern cells. Transpose is the sounding offset of an
// occurrence, so writing the result back there applies its inverse.
struct ChordSource {
  std::string pattern;
  int track = 0;
  int from = 0, end = 0;  // local rows, exclusive end. Zero end means pattern end.
  int transpose = 0;
  int window = 1;     // group nearby attacks, anchored at the first nonempty row
  int minimum = 2;    // ignore sparse clusters with fewer distinct pitches
  bool fold = false;  // allow wide stacks to be reduced to distinct pitch classes
  bool trim = true;   // drop unused trailing rows after the final release
};

struct ReadStack {
  int row = 0;
  std::vector<int> pitches;
  std::string name;
  Chord slot;
  Voiced voice;
  std::vector<std::string> differences;
};

struct ChordReading {
  std::vector<ReadStack> stacks;
  int ignored = 0;  // attacks outside accepted clusters
  int cuts = 0;
  int sustained = 0;       // earlier gates reaching into this range
  int first = 0, end = 0;  // actual region covered by slots
  bool exact(int from = 0, int count = -1) const;
  std::vector<Chord> slots(int from = 0, int count = -1) const;
};

enum class ChordDestination { Append, Replace, Idea };

// Read and audition without changing the source. Only the explicit acceptance
// helper changes harmony. The tracker remains independent even after acceptance.
ChordReading readChords(const Song& song, const ChordSource& source);
void keepReading(Harmony& h, const ChordReading& reading, ChordDestination dest, int from = 0, int count = -1,
                 const std::string& name = {});
}  // namespace ion
