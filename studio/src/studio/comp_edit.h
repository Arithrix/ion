#pragma once

#include <nlohmann/json_fwd.hpp>

namespace ion {
class Session;
void compEdit(const Session& session, nlohmann::json& song, const nlohmann::json& op);
nlohmann::json takeReport(const Session& session, const nlohmann::json& options);
}  // namespace ion
