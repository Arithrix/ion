#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace ion {
struct Paths;
nlohmann::json sampleCommand(const Paths& paths, const std::vector<std::string>& args);
}  // namespace ion
