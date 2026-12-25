#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace ion {
class Module;
class Session;
// `listen` reports how the open project sounds; `balance` also sets its faders.
// The arguments are what follows the project's name.
nlohmann::json listenCommand(Module& module, Session& session, const std::vector<std::string>& args, bool balance, bool dry);
}  // namespace ion
