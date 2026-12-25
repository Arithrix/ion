#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace ion {
class Session;
struct Paths;
nlohmann::json soundCatalog(const Paths& paths, const std::vector<std::string>& args);
// The DX7 library: search by name, bank, category and how a voice sounds.
nlohmann::json patchCatalog(const Paths& paths, const std::vector<std::string>& args);
nlohmann::json storeSound(const Session& session, const std::vector<std::string>& args);
}  // namespace ion
