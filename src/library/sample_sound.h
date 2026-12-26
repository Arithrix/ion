#pragma once

// What a sample sounds like, measured from its audio: enough to look for "a
// dark kick" or "something like this one" without playing every file.

#include <optional>
#include <string>

#include "engine/sample.h"

namespace ion {

struct SampleSound {
  float peakDb = -120;
  float loudDb = -120;    // RMS of the loudest 400 ms (or of the whole file, when shorter)
  float punchDb = 0;      // how far the first 60 ms after the attack stand above the rest
  float brightHz = 0;     // spectral centroid
  // Shares of the energy: below 120 Hz, to 500 Hz, to 4 kHz, above.
  float sub = 0, low = 0, mid = 0, high = 0;
  float attackMs = 0;     // from 10% to 90% of the first peak
  float decayMs = 0;      // from the peak down to −30 dB, or to the end
  float noise = 0;        // 0 a tone, 1 noise
  float note = -1;        // MIDI note with its fraction (C3 = 60); below 0 there's none
  float clarity = 0;      // how sure the note is, 0–1
  float hits = 0;         // attacks a second
  float gapMs = 0;        // silence before the sound starts

  std::string text() const;  // for the index
  static std::optional<SampleSound> parse(const std::string& text);
};

// Looks at up to 20 seconds.
SampleSound listenTo(const Sample& sample);

}  // namespace ion
