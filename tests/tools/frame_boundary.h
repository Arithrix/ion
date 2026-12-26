#pragma once

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string_view>

#include "engine/module.h"

namespace ion {
// Both device and DSP clocks are 64-bit. Test a realistic callback stream
// starting shortly before either 32-bit wrap point, without modifying the
// playback code or allocating hours of sample data. Only before first use.
struct FrameBoundaryFixture {
  static int64_t origin(std::string_view which, int seconds) {
    if (which == "start") return 0;
    if (which != "signed" && which != "unsigned") throw std::invalid_argument("Choose start, signed or unsigned");
    const int64_t end = int64_t{1} << (which == "signed" ? 31 : 32);
    return std::max<int64_t>(0, end - static_cast<int64_t>(seconds) * kSampleRate / 2);
  }
  static void set(Module& module, int64_t frame) {
    if (module.outFrame_ || module.frames_ || frame < 0) throw std::logic_error("Use a fresh module");
    module.frames_ = module.outFrame_ = frame;
    module.status_.framesRendered.store(static_cast<uint64_t>(frame));
  }
};
}  // namespace ion
