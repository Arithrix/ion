#pragma once
#include <nlohmann/json_fwd.hpp>

namespace ion {
struct Song;

void editSteps(const nlohmann::json& song, nlohmann::json& pattern, const nlohmann::json& op);
nlohmann::json stepReport(const Song& song, const nlohmann::json& options);
}  // namespace ion
