#pragma once

#include <dr_wav.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/staged_file.h"

namespace ion {

// Sequential, 48 kHz stereo WAV/RF64. Supply the exact length so we can
// validate the data before publication, including on a short/full device.
class WaveWriter {
 public:
  enum class Name { Exact, SelectAfterWrite, Recording };  // Recording permits a shorter final length
  WaveWriter(const std::filesystem::path& destination, int bits, int64_t frames, Name name = Name::Exact);
  ~WaveWriter();
  WaveWriter(const WaveWriter&) = delete;
  WaveWriter& operator=(const WaveWriter&) = delete;
  void append(const float* interleaved, std::size_t frames);
  void finish();
  void publish(std::vector<std::string>& written);
  bool publishAs(const std::filesystem::path& target) { return output_.publish(target); }
  void commit() noexcept { output_.commit(); }

 private:
  double uniform();
  std::filesystem::path final_;
  StagedFile output_;
  int bits_;
  int64_t remaining_;
  uint32_t state_ = 19790512;
  bool opened_ = false, variable_ = false;
  bool floatRiff_ = false;
  uint32_t floatFrames_ = 0;
  drwav file_{};
};
}  // namespace ion
