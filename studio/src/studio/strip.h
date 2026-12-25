#pragma once
#include "engine/engine.h"

namespace ion {
// Stereo stage shared by the eight tracks, returns and master. Duck detectors
// read the same pre-mixer block regardless of strip order or mute/solo state.
class StudioStrip {
 public:
  void process(const float* params, float* l, float* r, const float peaks[kTrackCount][kBlockSize]) noexcept;
  float reduction() const;
 private:
  float trim_=1, width_=1, mono_=0, low_=0, duck_=1;
};
}  // namespace ion
