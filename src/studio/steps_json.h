#pragma once
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace ion {
struct Song;

void editSteps(const nlohmann::json& song, nlohmann::json& pattern, const nlohmann::json& op);
// The name of a key on a track of pads, or "" on any other track. With names,
// a drum track reads as one line for each pad instead of stacks of pitches.
using PadNamer = std::function<std::string(int track, int key)>;
nlohmann::json stepReport(const Song& song, const nlohmann::json& options, const PadNamer& pads = {});
}  // namespace ion
