#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <vector>

#include "studio/comp.h"

namespace ion {
// Loop recordings are ordinary WAVs with a pass grid in their recording
// sidecar. Their name is relative to the owning project, never the CWD.
nlohmann::json passMetadata(const PassSet& source);
PassSet readPassSet(const std::filesystem::path& recordings, const std::string& relative);
std::vector<PassSet> listPassSets(const std::filesystem::path& recordings, int limit = 100);
}  // namespace ion
