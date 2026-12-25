#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "studio/reference.h"
#include "studio/spectrum.h"

namespace ion {
struct ReferenceStats {
  float integrated = -120, truePeak = 0, samplePeak = 0, maxMomentary = -120, maxShort = -120, range = -1;
  double peakFrame = 0, correlation = 0;
  bool stereoEnergy = false;
  SpectrumReport spectrum;
  struct Block {
    float momentary, shortTerm, peak;
  };
  std::vector<Block> history;  // 100 ms resolution, peak in linear units
};

struct MixReference {
  std::shared_ptr<const Comparison> audio;
  std::array<ReferenceStats, 2> stats;
  double offset = 0, fileDuration = 0;
  float headroom = 0;  // common attenuation in dB on the monitor only
  unsigned fileRate = 0;
  int fileChannels = 0;
  std::size_t mixFrames = 0;
  double matchDb(int side) const;
  double bandDb(int side, std::size_t band, SpectrumChannel channel, bool match) const;
  std::vector<std::string> warnings;
};
MixReference compareReference(ReferenceAudio mix, const std::filesystem::path& path, double offset,
                              const std::atomic<bool>* cancel = nullptr);
nlohmann::json referenceReport(const MixReference& reference);
}  // namespace ion
