#pragma once

#include <cstdint>
#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace ion {
class Session;

enum class VersionKind { Automatic, Named, Conflict };
struct VersionInfo {
  std::string id, title, createdAt, revision;
  VersionKind kind = VersionKind::Automatic;
  std::filesystem::path path;
  std::uintmax_t bytes = 0;
};
struct ProjectVersion {
  VersionInfo info;
  std::string document;
};
struct Recall {
  enum Part { Project, Song, Harmony, Pattern };
  Part part = Project;
  std::string pattern;
};

// All files contain ordinary project JSON. Automatic versions are bounded
// per project. Checkpoints are explicit and excluded from that rotation.
// Unsaved conflict files are visible only to the local recovery browser.
std::string revisionOf(std::string_view bytes);
std::vector<VersionInfo> listVersions(const Session& s, bool includeConflicts = false);
ProjectVersion readVersion(const Session& s, const std::string& id, bool includeConflicts = false);
nlohmann::json versionSummary(const VersionInfo& info);
VersionInfo checkpoint(const Session& s, const std::string& title, bool workingCopy = false,
                       const ProjectVersion* keep = nullptr);
namespace detail {
// Caller holds the project lock. A history failure is reported separately
// from the save so a damaged or unavailable archive cannot block editing.
void savePriorVersion(const Session& s);
void trimVersions(const Session& s);
}  // namespace detail
}  // namespace ion
