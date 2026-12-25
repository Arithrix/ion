#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace ion {
class Session;
struct Song;
nlohmann::json nextChordReport(const Song& song, const nlohmann::json& fields);
nlohmann::json chordSearchCommand(Session& s, const std::vector<std::string>& args);
}  // namespace ion
