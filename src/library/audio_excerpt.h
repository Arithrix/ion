#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <vector>

namespace ion {
struct AudioExcerpt {
  std::vector<float> stereo;
  double offset = 0, duration = 0;
  int channels = 0;
  unsigned rate = 0;
};
// Read at most 30 seconds from a regular local sound file. Offsets refer
// to the converted 48 kHz signal. Mono becomes dual mono.
AudioExcerpt readExcerpt(const std::filesystem::path& file, double seconds, std::size_t frames,
                         const std::atomic<bool>* cancel = nullptr);
}  // namespace ion
