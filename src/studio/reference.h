#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "studio/comparison.h"

namespace ion {
class Session;
class Module;
struct ListenRange {
  int from = 0;  // absolute song row
  int bars = 4;
  int draftTrack = -1;  // 0..7 for the working chord draft
  int order = 0;        // determines the draft tempo
};

// A fresh, isolated session only. The reference goes through the same synth,
// sends, master and lookahead compensation as a 32-bit mixdown.
ReferenceAudio makeReference(Module& module, Session& session, ListenRange range);
int listenWorker(const std::string& project, const std::string& options);

// One separate renderer process per version. Temporary buffers use anonymous
// descriptors, never a project save, recovery file, recording or export path.
ReferenceAudio renderReference(const std::filesystem::path& renderer, const std::string& project,
                               const std::string& document, ListenRange range, const std::atomic<bool>& cancel);
std::shared_ptr<const Comparison> renderComparison(const std::filesystem::path& renderer, const std::string& project,
                                                   const std::string& before, const std::string& after,
                                                   ListenRange range, const std::atomic<bool>& cancel);
}  // namespace ion
