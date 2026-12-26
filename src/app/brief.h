#pragma once

#include <nlohmann/json_fwd.hpp>

namespace ion {
class Session;

// Read-only context for an agent working on one pass of one pattern. A
// linked pass uses a temporary Song to resolve the prospective destination.
nlohmann::json briefReport(const Session& session, const nlohmann::json& options);
}  // namespace ion
