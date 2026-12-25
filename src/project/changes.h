#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace ion {
struct Recall;

// Serialized project equality, allowing only the canonical timestamp to change.
bool sameProjectContent(std::string_view stored, std::string_view next);

// A partial restore keeps today's instruments and disables any copied
// automation that would control a different device on the current rack.
nlohmann::json recallProject(const nlohmann::json& local, const nlohmann::json& version, const Recall& selection,
                             std::vector<std::string>& notices);

// Compare two saved projects without treating timestamps as creative changes.
std::vector<std::string> summarizeProject(const nlohmann::json& base, const nlohmann::json& incoming);

// A bounded, human-readable field and tracker-cell drilldown for reviewing an
// edit. Both documents should have normalized, sorted song events.
std::vector<std::string> detailProject(const nlohmann::json& base, const nlohmann::json& incoming);

// Inputs are current-format projects with normalized songs. Callers must discard
// the result if conflicts is nonempty, then validate as a complete project
// before accepting the result (e.g. a row may no longer fit a resized pattern).
nlohmann::json mergeProjects(const nlohmann::json& base, const nlohmann::json& local, const nlohmann::json& incoming,
                             std::vector<std::string>& conflicts);

}  // namespace ion
