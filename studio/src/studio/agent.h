#pragma once
#include <string>
#include <nlohmann/json_fwd.hpp>

namespace ion {
class Session;
struct ParamInfo;
nlohmann::json parameterSpec(const ParamInfo& pi);
nlohmann::json schema(const std::string& kind);
nlohmann::json descriptor(const std::string& name);
nlohmann::json capabilities();
// Used on an isolated background session. Write only after the entire edit
// succeeds, so a rejected transaction never changes the stored project.
void applyEdit(Session& session, const nlohmann::json& edit);
nlohmann::json describeSession(const Session& session);
nlohmann::json describeMixes(const Session& session, const std::string& name = {});
nlohmann::json catalog(const Session& session, const std::string& prefix);
nlohmann::json harmonyCatalog();
}  // namespace ion
