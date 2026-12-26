#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/params.h"

namespace ion {
class Session;

// Every engine has space in the fixed parameter store. Expose only controls
// used by the current project and its audio routing to users and agents.
bool routedControl(ParamRef ref);
std::vector<ParamRef> controlCatalog(const Session& session);
std::optional<ParamRef> findControl(const Session& session, const std::string& key);
}  // namespace ion
