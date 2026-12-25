#pragma once

#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace ion {
// A project document with its tracks arranged anew: from[i] is the track that
// becomes track i, or −1 for an empty one. Notes, clips, curves, cues, sounds,
// sidechains, controllers and saved mixes follow their track; those of a track
// that isn't kept go. A track named twice is copied, and everything that
// pointed at it (a sidechain, a controller) stays with the first.
nlohmann::json trackLayout(nlohmann::json document, const std::vector<int>& from);
}  // namespace ion
