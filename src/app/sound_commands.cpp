#include "app/sound_commands.h"

#include <sstream>
#include <iterator>
#include <algorithm>
#include <charconv>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "library/fm_library.h"
#include "project/session.h"
#include "studio/sounds.h"

namespace ion {
namespace {
using json = nlohmann::json;
void require(bool good, const std::string& reason) {
  if (!good) throw std::invalid_argument(reason);
}
int number(const std::string& s, int low, int high) {
  int value = 0;
  auto [last, err] = std::from_chars(s.data(), s.data() + s.size(), value);
  require(err == std::errc{} && last == s.data() + s.size() && value >= low && value <= high,
          "Expected an integer in " + std::to_string(low) + ".." + std::to_string(high));
  return value;
}
}  // namespace
json soundCatalog(const Paths& paths, const std::vector<std::string>& args) {
  std::set<std::string> seen;
  std::string id, query, engine, family;
  int offset = 0, limit = 50, voices = 1;
  bool factory = false, brief = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const auto& flag = args[i];
    require(seen.emplace(flag).second, "Repeated " + flag);
    if (flag == "--factory") {
      factory = true;
      continue;
    }
    if (flag == "--short") {
      brief = true;
      continue;
    }
    require(i + 1 < args.size() && !args[i + 1].empty(), "Missing value for " + flag);
    const auto& value = args[++i];
    if (flag == "--id")
      id = value;
    else if (flag == "--query")
      query = value;
    else if (flag == "--engine")
      engine = value;
    else if (flag == "--family")
      family = value;
    else if (flag == "--min-voices")
      voices = number(value, 1, 16);
    else if (flag == "--offset")
      offset = number(value, 0, 10000000);
    else if (flag == "--limit")
      limit = number(value, 1, 100);
    else
      throw std::invalid_argument("Unknown sound option " + flag);
  }
  if (!id.empty()) {
    require(seen.size() == (factory ? 2u : 1u), "Use --id without list filters");
    require(!factory || !id.starts_with("user:"), "Only factory sounds are available");
    return describeSound(resolveSound(paths, id), true);
  }
  require(engine.empty() || engine == "fm" || engine == "plaits" || engine == "acid" || engine == "chip",
          "Choose a synth engine");
  require(query.size() <= 256 && family.size() <= 64, "Sound query too long");
  int bad = 0, count = 0;
  std::vector<SynthSound> all;
  if (!factory) all = soundLibrary(paths, &bad);
  auto rows = factory ? factorySounds() : std::span<const SynthSound>(all);
  if (brief && !seen.contains("--limit")) limit = 1000;
  auto items = json::array();
  json lines = json::object();
  std::set<std::string> families;
  for (auto& row : rows) {
    families.insert(row.family);
    if ((!engine.empty() && engine != engineKey(row.engine)) || (!family.empty() && row.family != family) ||
        row.voices() < voices || !matchesSound(row, query))
      continue;
    if (brief) {
      if (count >= offset && count < offset + limit)
        lines[row.family].push_back(row.id + " | " + engineKey(row.engine) + ", " +
                                    (row.voices() == 1 ? "mono" : std::to_string(row.voices()) + " voices") + " | " + row.description);
      ++count;
      continue;
    }
    if (count++ >= offset && static_cast<int>(items.size()) < limit) items.push_back(describeSound(row));
  }
  require(family.empty() || families.contains(family), "Unknown family · see sounds for names");
  json next = offset + limit < count ? json(offset + limit) : json(nullptr);
  if (brief) return {{"sounds", lines}, {"total", count}, {"next", next}, {"field", "tracks[].sound"}};
  return {{"items", items},       {"total", count},       {"offset", offset},         {"next", next},
          {"families", families}, {"invalid_files", bad}, {"field", "tracks[].sound"}};
}

json patchCatalog(const Paths& paths, const std::vector<std::string>& args) {
  std::string query, category, like;
  int offset = 0, limit = 40;
  bool starred = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const auto& flag = args[i];
    if (flag == "--starred") {
      starred = true;
      continue;
    }
    require(i + 1 < args.size(), "Missing value for " + flag);
    const auto& value = args[++i];
    if (flag == "--query")
      query = value;
    else if (flag == "--category")
      category = value;
    else if (flag == "--like")
      like = value.starts_with("dx7:") ? value.substr(4) : value;
    else if (flag == "--offset")
      offset = number(value, 0, 10000000);
    else if (flag == "--limit")
      limit = number(value, 1, 200);
    else
      throw std::invalid_argument("Unknown patches option " + flag);
  }
  const auto known = fmCategories();
  std::string names;
  for (const char* c : known) names += (names.empty() ? "" : ", ") + std::string(c);
  require(category.empty() || std::find(known.begin(), known.end(), category) != known.end(), "Choose a category: " + names);
  std::string words;
  for (const char* w : fmSoundWords()) words += (words.empty() ? "" : ", ") + std::string(w);
  for (std::size_t at = 0; (at = query.find("is:", at)) != std::string::npos; at += 3) {
    const auto word = query.substr(at + 3, query.find_first_of(" ,", at) - at - 3);
    const auto all = fmSoundWords();
    require(std::find(all.begin(), all.end(), word) != all.end(), "is: takes one of " + words);
  }
  std::string error;
  auto library = FmLibrary::open(paths.libraryFile(), error);
  require(library != nullptr, error);
  if (library->unheard()) {  // the first time after an import
    FmLibrary::listen(paths.libraryFile());
    require(library->reload(error), error);
  }
  auto hits = library->filter(query, category, starred);
  if (!like.empty()) {
    const int id = number(like, 1, 2147483647);
    require(library->find(id), "There is no DX7 voice " + like);
    hits = library->alike(id, std::move(hits));
  }
  auto items = json::array();
  const auto total = static_cast<int>(hits.size()), end = std::min(total, offset + limit);
  for (int i = offset; i < end; ++i) {
    const auto& p = library->patches()[static_cast<std::size_t>(hits[static_cast<std::size_t>(i)])];
    items.push_back("dx7:" + std::to_string(p.id) + " | " + p.name + " | " + p.category + " | " + fmSoundText(p) + " | " + p.source +
                    (p.favourite ? " | starred" : ""));
  }
  if (!total && !query.empty()) {
    // Voice names are ten letters, so most descriptions match nothing: say what would.
    json without = json::object();
    std::istringstream in(query);
    const std::vector<std::string> terms{std::istream_iterator<std::string>(in), {}};
    for (std::size_t skip = 0; terms.size() > 1 && terms.size() <= 12 && skip < terms.size(); ++skip) {
      std::string fewer;
      for (std::size_t i = 0; i < terms.size(); ++i)
        if (i != skip) fewer += terms[i] + " ";
      if (const auto n = library->filter(fewer, category, starred).size()) without[terms[skip]] = n;
    }
    json nothing = {{"total", 0}, {"hint", "Voices have short names such as E.PIANO 1. Use a --category (" + names + ") with is: " + words}};
    if (!without.empty()) nothing["matches_without"] = std::move(without);
    return nothing;
  }
  return {{"total", total},
          {"next", end < total ? json(end) : json(nullptr)},
          {"columns", "sound | name | category | how C3 sounds | bank"},
          {"items", std::move(items)},
          {"field", "tracks[].sound"}};
}

json storeSound(const Session& session, const std::vector<std::string>& args) {
  require(args.size() == 5 || args.size() == 7, "Expected save-sound NAME LABEL --track N [--revision TOKEN]");
  std::string rev;
  int target = 0;
  for (std::size_t i = 3; i < args.size(); i += 2) {
    if (args[i] == "--track" && target == 0)
      target = number(args[i + 1], 1, kMaxTracks);
    else if (args[i] == "--revision" && rev.empty() && !args[i + 1].empty())
      rev = args[i + 1];
    else
      throw std::invalid_argument("Unknown or repeated sound option " + args[i]);
  }
  require(target > 0, "Choose a track with --track N");
  require(rev.empty() || rev == session.revision(), "Revision conflict");
  requireTrack(target - 1, session.trackCount());
  const auto sound = captureSound(session, target - 1, args[2]);
  saveSound(session.paths(), sound);
  return {{"project", session.name()},
          {"revision", session.revision()},
          {"track", target},
          {"sound", describeSound(sound)}};
}
}  // namespace ion
