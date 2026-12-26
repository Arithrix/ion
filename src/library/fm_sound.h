#pragma once

// What a DX7 voice sounds like: names say little, and thousands of voices are
// called things like "VOICE 12".

#include <memory>

#include "library/sample_sound.h"
#include "library/syx.h"

namespace ion {
class FmEngine;

struct VoiceSound {
  SampleSound sound;
  float holdDb = 0;  // the level after a second of holding, beside its loudest
};

// Plays C3 at velocity 100 for 1.2 seconds. One of these per thread.
class VoiceListener {
 public:
  VoiceListener();
  ~VoiceListener();
  VoiceSound hear(const syx::Voice& voice);

 private:
  std::unique_ptr<FmEngine> engine_;
};
}  // namespace ion
