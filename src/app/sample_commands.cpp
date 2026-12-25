#include "app/sample_commands.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

#include "library/sample_index.h"
#include "project/paths.h"

namespace ion {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;
using Args = std::vector<std::string>;
std::size_t natural(const std::string& value, std::size_t min, std::size_t max) {
  std::size_t n = 0;
  const auto* end = value.data() + value.size();
  auto [p, ec] = std::from_chars(value.data(), end, n);
  if (ec != std::errc{} || p != end || n < min || n > max)
    throw std::invalid_argument("expected an integer from " + std::to_string(min) + " to " + std::to_string(max));
  return n;
}
const std::string& next(const Args& args, std::size_t& i) {
  if (i + 1 >= args.size()) throw std::invalid_argument("missing value after " + args[i]);
  return args[++i];
}
SampleOrder sortBy(const std::string& word) {
  for (int i = 0; i <= static_cast<int>(SampleOrder::Folder); ++i)
    if (sampleSortName(static_cast<SampleOrder>(i)) == word) return static_cast<SampleOrder>(i);
  throw std::invalid_argument("sort by name, shortest, longest, recent, tempo or folder");
}

json scan(const Paths& paths, const Args& args) {
  std::vector<fs::path> roots;
  bool refresh = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "--refresh")
      refresh = true;
    else if (args[i].starts_with("--"))
      throw std::invalid_argument("unknown scan option: " + args[i]);
    else
      roots.push_back(expandHome(args[i]));
  }
  ScanProgress progress;
  auto r = scanSamples(paths, roots, progress, refresh);
  return {{"visited", progress.visited.load()},
          {"examined", progress.examined.load()},
          {"added", r.added},
          {"updated", r.updated},
          {"unchanged", r.kept},
          {"missing", r.missing},
          {"invalid", r.invalid},
          {"skipped", r.skipped},
          {"problems", r.problems}};
}

json tag(const Paths& paths, const Args& args) {
  if (args.size() < 4) throw std::invalid_argument("tag-sample FILE [--tags WORDS] [--star yes|no]");
  const auto file = expandHome(args[1]);
  std::optional<std::string> tags;
  std::optional<bool> star;
  for (std::size_t i = 2; i < args.size(); ++i) {
    if (args[i] == "--tags" && !tags)
      tags = normalizeSampleTags(next(args, i));
    else if (args[i] == "--star" && !star) {
      const auto& mark = next(args, i);
      if (mark != "yes" && mark != "no") throw std::invalid_argument("--star expects yes or no");
      star = mark == "yes";
    } else
      throw std::invalid_argument("unexpected sample label option: " + args[i]);
  }
  labelSample(paths, file, star, tags);
  json result = {{"file", file.string()}};
  if (tags) result["tags"] = *tags;
  if (star) result["starred"] = *star;
  return result;
}

json entry(const SampleEntry& e, const fs::path& project) {
  auto file = e.path;
  if (!project.empty()) {
    const auto relative = e.path.lexically_relative(project);
    if (!relative.empty() && *relative.begin() != "..") file = relative;
  }
  auto tags = json::array();
  std::istringstream words(e.tags);
  for (std::string t; words >> t;) tags.push_back(t);
  return {{"file", file.string()},
          {"name", e.name},
          {"kind", "audio"},
          {"category", e.category},
          {"bytes", e.bytes},
          {"seconds", e.info.ok ? json(e.info.seconds) : json(nullptr)},
          {"channels", e.info.channels},
          {"rate", e.info.rate},
          {"starred", e.starred},
          {"tags", tags},
          {"status", e.status()},
          {"bpm_hint", e.bpm ? json(e.bpm) : json(nullptr)},
          {"key_hint", e.key.empty() ? json(nullptr) : json(e.key)}};
}
}  // namespace

json sampleCommand(const Paths& paths, const std::vector<std::string>& args) {
  if (args.at(0) == "scan-samples") return scan(paths, args);
  if (args[0] == "tag-sample") return tag(paths, args);
  SampleFilter filter;
  std::size_t offset = 0, limit = 64;
  fs::path project;
  bool current = false;
  std::vector<fs::path> roots;
  for (std::size_t i = 1; i < args.size(); ++i) {
    auto option = args[i];
    if (option == "--root") {
      auto file = expandHome(next(args, i));
      if (file.empty()) throw std::invalid_argument("empty sample root");
      roots.push_back(fs::absolute(file).lexically_normal());
    } else if (option == "--project" && project.empty()) {
      const auto& name = next(args, i);
      if (!validProjectName(name)) throw std::invalid_argument("invalid project");
      project = fs::absolute(paths.projectDir(name)).lexically_normal();
      roots.push_back(project);
    } else if (option == "--query")
      filter.query = next(args, i);
    else if (option == "--category")
      filter.category = next(args, i);
    else if (option == "--sort")
      filter.order = sortBy(next(args, i));
    else if (option == "--status")
      filter.status = next(args, i);
    else if (option == "--current")
      current = true;
    else if (option == "--starred")
      filter.starred = true;
    else if (option == "--offset")
      offset = natural(next(args, i), 0, 1000000000);
    else if (option == "--limit")
      limit = natural(next(args, i), 1, 1024);
    else
      throw std::invalid_argument("unknown sample search option: " + option);
  }
  auto entries = indexedSamples(paths, roots);
  auto matches = findSamples(entries, filter);
  if (current) std::erase_if(matches, [&](int index) { return !currentSample(entries[index], roots); });
  const auto last = std::min(matches.size(), offset + limit);
  json items = json::array();
  for (std::size_t i = offset; i < last; ++i) items.push_back(entry(entries[matches[i]], project));
  return {{"total", matches.size()},
          {"offset", offset},
          {"next", last < matches.size() ? json(last) : json(nullptr)},
          {"items", std::move(items)}};
}
}  // namespace ion
