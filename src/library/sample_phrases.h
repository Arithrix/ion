#pragma once

// Where the phrases of a recording are, and the notes in them: what's needed
// to use a line of a vocal without having heard it.

#include <vector>

#include "engine/sample.h"

namespace ion {

struct SamplePhrase {
  double from = 0, to = 0;  // seconds
  float loudDb = -120;      // RMS
  std::vector<int> tones;   // 0–11 from C, the strongest first, at most 5
};

// Silence splits it. A phrase longer than `longest` seconds is split again at
// its quietest moment, when there's a clear one. In order; at most `most`.
std::vector<SamplePhrase> samplePhrases(const Sample& sample, double longest = 4, int most = 64);

}  // namespace ion
