#pragma once

#include <array>

#include "core/params.h"

namespace ion::ui {
struct Band {
  const char* name;
  int on, freq, gain, q;  // MixerParam indices, -1 = none
};
inline constexpr std::array<Band, 6> kBands = {{
    {"high-pass", kHpOn, kHpFreq, kHpSlope, -1},
    {"low shelf", kLsOn, kLsFreq, kLsGain, kLsQ},
    {"bell 1", kB1On, kB1Freq, kB1Gain, kB1Q},
    {"bell 2", kB2On, kB2Freq, kB2Gain, kB2Q},
    {"high shelf", kHsOn, kHsFreq, kHsGain, kHsQ},
    {"low-pass", kLpOn, kLpFreq, -1, -1},
}};

inline int fieldParam(const Band& b, int field) {
  switch (field) {
    case 0:
      return b.on;
    case 1:
      return b.freq;
    case 2:
      return b.gain;
    default:
      return b.q;
  }
}

}  // namespace ion::ui
