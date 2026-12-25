#include "app/version_commands.h"

#include <algorithm>
#include <charconv>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "project/changes.h"
#include "project/document.h"
#include "project/history.h"
#include "project/session.h"
#include "studio/agent.h"

namespace ion {
namespace {
using nlohmann::json;
void require(bool ok, const std::string& why) {
  if (!ok) throw std::invalid_argument(why);
}

std::size_t number(const std::string& text, std::size_t min, std::size_t max) {
  std::size_t n{};
  const auto end = text.data() + text.size();
  auto result = std::from_chars(text.data(), end, n);
  require(result.ec == std::errc{} && result.ptr == end && n >= min && n <= max,
          "Expected a number in " + std::to_string(min) + ".." + std::to_string(max));
  return n;
}
}  // namespace

json versionCommand(Session& s, const std::vector<std::string>& args, bool dry) {
  const auto& command = args.at(0);
  const auto& name = args.at(1);
  const bool history = command == "history";
  const bool naming = command == "checkpoint";
  const bool restore = command == "restore";
  require(!dry || restore, "--dry-run is available for restore");
  std::string error;

  // A damaged or missing project.json mustn't hide an intact older save.
  // A recovery copy uses a new name, preserving the original folder.
  if (command == "fork-version") {
    require(args.size() == 4 && validProjectName(args[3]) && args[3] != name, "Use fork-version NAME ID NEW_NAME");
    s.newProject(name);
    auto source = readVersion(s, args[2]);
    if (!s.fromJson(source.document, error)) throw std::runtime_error(error);
    require(s.waitForSamples(60000), "Timed out loading media");
    if (!s.saveAs(args[3], error)) throw std::runtime_error(error);
    auto out = describeSession(s);
    out["version"] = versionSummary(source.info);
    out["source_project"] = name;
    out["written"] = true;
    return out;
  }

  const bool loaded = s.load(name, error);
  if (!loaded) {
    if (!history) throw std::runtime_error(error);
    s.newProject(name);
  }
  require(history || args.size() >= 3, naming ? "Supply a checkpoint name" : "Supply a version ID from history");
  std::size_t offset = 0, limit = 64;
  std::set<std::string> seen;
  std::string part = "project", pattern, sourceId, kind = "all";
  for (std::size_t i = history ? 2 : 3; i < args.size(); ++i) {
    const auto& flag = args[i];
    require(seen.insert(flag).second, "Duplicate option " + flag);
    if (!naming && !history && flag == "--details") continue;
    require(++i < args.size(), "Expected a value for " + flag);
    const auto& value = args[i];
    if (flag == "--revision") {
      require(loaded && value == s.revision(), "Revision conflict · read the project again");
    } else if (history && flag == "--offset")
      offset = number(value, 0, 2147483647);
    else if (history && flag == "--limit")
      limit = number(value, 1, 1024);
    else if (history && flag == "--kind") {
      require(value == "all" || value == "named" || value == "automatic", "Choose all, named or automatic");
      kind = value;
    } else if (naming && flag == "--version") {
      require(!value.empty(), "Supply a version ID from history");
      sourceId = value;
    } else if (!naming && !history && flag == "--part") {
      require(value == "project" || value == "harmony" || value == "song" || value == "pattern",
              "Choose project, harmony, song or pattern");
      part = value;
    } else if (!naming && !history && flag == "--pattern") {
      require(!value.empty(), "Supply a pattern ID");
      pattern = value;
    } else
      throw std::invalid_argument("Unknown " + command + " option " + flag);
  }
  json out{{"project", name},
           {"revision", loaded ? json(s.revision()) : json(nullptr)},
           {"written", false},
           {"recovery", s.hasRecovery(name)}};
  if (history) {
    auto versions = listVersions(s);
    if (!loaded) {
      if (versions.empty()) throw std::runtime_error(error);
      out["project_error"] = error;
    }
    if (kind != "all")
      std::erase_if(versions, [&](const auto& info) { return (info.kind == VersionKind::Named) != (kind == "named"); });
    auto& page = out["versions"] = json::array();
    const auto end = std::min(offset + limit, versions.size());
    for (auto i = offset; i < end; ++i) page.push_back(versionSummary(versions[i]));
    out["offset"] = offset;
    out["total"] = versions.size();
    out["next"] = end < versions.size() ? json(end) : json(nullptr);
    out["previous_saves"] = s.config().previousSaves;
    return out;
  }
  require(!(restore || naming) || seen.contains("--revision"), "Use --revision with the current saved revision");
  if (naming) {
    if (sourceId.empty())
      out["version"] = versionSummary(checkpoint(s, args[2]));
    else {
      auto prior = readVersion(s, sourceId);
      out["version"] = versionSummary(checkpoint(s, args[2], false, &prior));
    }
    out["created"] = true;
    return out;
  }
  require(pattern.empty() == (part != "pattern"), "Use --part pattern and --pattern ID together");
  Recall selection{part == "harmony"   ? Recall::Harmony
                   : part == "song"    ? Recall::Song
                   : part == "pattern" ? Recall::Pattern
                                       : Recall::Project,
                   pattern};
  const auto review = s.reviewVersion(args[2], selection);
  require(review.ready(), review.error);
  out["version"] = versionSummary(review.version()->info);
  out["part"] = part;
  if (!pattern.empty()) out["pattern"] = pattern;
  out["changes"] = review.changes;
  const auto& before = review.previewDocument(false);
  const auto& after = review.previewDocument(true);
  if (seen.contains("--details")) out["details"] = detailProject(parseDocument(before), parseDocument(after));
  out["changed"] = before != after;
  if (restore) {
    require(!s.hasRecovery(name), "Resolve the newer autosave in Studio before restoring");
    out["dry_run"] = dry;
    if (before != after) {
      if (!s.acceptExternal(review, error)) throw std::runtime_error(error);
      require(s.waitForSamples(60000), "Timed out loading media");
      if (!dry && !s.save(error)) throw std::runtime_error(error);
      out["written"] = !dry;
    }
    out["revision"] = s.revision();
    out["warnings"] = describeSession(s).at("warnings");
  }
  return out;
}
}  // namespace ion
