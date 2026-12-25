#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace ion {
class Session;
nlohmann::json readProject(const Session& session, const std::vector<std::string>& args);
}  // namespace ion
