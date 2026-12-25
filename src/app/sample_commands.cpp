#include "app/sample_commands.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <stdexcept>

#include "core/params.h"
#include "library/multisample.h"
#include "library/sample_index.h"
#include "library/sample_phrases.h"
#include "project/config.h"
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
  if (roots.empty()) {
    std::vector<std::string> warnings;
    for (const auto& root : Config::load(paths.configFile, warnings).sampleRoots)
      if (std::error_code ec; fs::is_directory(expandHome(root), ec)) roots.push_back(expandHome(root));
    if (roots.empty()) throw std::invalid_argument("no sample folder is set. Name one, or set roots under [samples] in config.toml");
  }
  ScanProgress progress;
  auto r = scanSamples(paths, roots, progress, refresh);
  const int heard = listenSamples(paths, roots, progress);
  return {{"visited", progress.visited.load()},
          {"heard", heard},
          {"copies", r.copies},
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

std::string noteText(float note) {
  const int n = static_cast<int>(std::lround(note)), cents = static_cast<int>(std::lround((note - static_cast<float>(n)) * 100));
  auto name = noteName(n);
  if (std::abs(cents) >= 10) name += (cents > 0 ? "+" : "") + std::to_string(cents) + "c";
  return name;
}
json wordList(uint16_t bits) {
  auto list = json::array();
  const auto names = sampleSoundWords();
  for (std::size_t i = 0; i < names.size(); ++i)
    if (bits >> i & 1) list.push_back(names[i]);
  return list;
}
// The beats a loop lasts at its tempo, when that's a whole number.
json beatsOf(const SampleEntry& e) {
  const double beats = e.bpm ? e.info.seconds * e.bpm / 60 : 0;
  return beats > 0.9 && std::abs(beats - std::round(beats)) < 0.08 ? json(static_cast<int>(std::lround(beats))) : json(nullptr);
}
json soundOf(const SampleEntry& e) {
  if (!e.sound) return nullptr;
  const auto& s = *e.sound;
  const auto rounded = [](double v, double unit) { return std::round(v / unit) * unit; };
  const auto percent = [](float v) { return static_cast<int>(std::lround(v * 100)); };
  json out = {{"peak_db", rounded(s.peakDb, 0.1)},
              {"loud_db", rounded(s.loudDb, 0.1)},
              {"punch_db", rounded(s.punchDb, 0.1)},
              {"bright_hz", std::lround(s.brightHz)},
              {"energy", {{"below_120", percent(s.sub)}, {"to_500", percent(s.low)}, {"to_4000", percent(s.mid)}, {"above", percent(s.high)}}},
              {"attack_ms", std::lround(s.attackMs)},
              {"decay_ms", std::lround(s.decayMs)},
              {"noise", rounded(s.noise, 0.01)},
              {"hits_per_second", rounded(s.hits, 0.1)},
              {"silence_before_ms", std::lround(s.gapMs)}};
  if (s.note >= 0) out["note"] = {{"name", noteText(s.note)}, {"midi", rounded(s.note, 0.01)}, {"sure", rounded(s.clarity, 0.01)}};
  return out;
}
// One line a file: everything needed to choose, in little space.
std::string lineOf(const SampleEntry& e, const fs::path& root, uint16_t words) {
  std::string out = root.empty() ? e.path.string() : e.path.lexically_relative(root).string();
  char text[96];
  std::snprintf(text, sizeof text, " | %s%s", e.category.c_str(), e.loop ? " loop" : "");
  out += text;
  if (e.bpm) out += " " + std::to_string(e.bpm) + "bpm";
  if (const auto beats = beatsOf(e); e.loop && !beats.is_null()) out += " " + std::to_string(beats.get<int>()) + "beats";
  if (!e.key.empty()) out += " " + e.key;
  std::snprintf(text, sizeof text, " | %.2fs", e.info.seconds);
  out += text;
  if (e.sound) {
    std::snprintf(text, sizeof text, " %.0fdB %.0fHz", e.sound->loudDb, e.sound->brightHz);
    out += text;
    if (e.sound->note >= 0 && !e.loop) out += " " + noteText(e.sound->note);
    std::string list;
    for (const auto& w : wordList(words)) list += " " + w.get<std::string>();
    if (!list.empty()) out += " |" + list;
  }
  if (e.starred) out += " | starred";
  if (!e.about.genres.empty()) out += " | " + e.about.genres;
  if (!e.about.pack.empty()) out += " | from " + e.about.pack;
  if (!e.tags.empty()) out += " | #" + e.tags;
  return out;
}

json entry(const SampleEntry& e, const fs::path& project, uint16_t soundBits) {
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
          {"key_hint", e.key.empty() ? json(nullptr) : json(e.key)},
          {"loop", e.loop},
          {"beats", beatsOf(e)},
          {"genres", e.about.genres},
          {"pack", e.about.pack},
          {"words", e.about.words},
          {"is", wordList(soundBits)},
          {"sound", soundOf(e)}};
}
}  // namespace

// Folders holding one instrument, a file per note.
json instruments(const Paths& paths, const std::vector<std::string>& args) {
  std::string query;
  std::vector<fs::path> roots;
  for (std::size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "--query")
      query = next(args, i);
    else if (args[i] == "--root")
      roots.push_back(fs::absolute(expandHome(next(args, i))).lexically_normal());
    else
      throw std::invalid_argument("unknown multisamples option: " + args[i]);
  }
  std::istringstream in(query);
  std::vector<std::string> words;
  const auto lowered = [](std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  for (std::string w; in >> w;) words.push_back(lowered(w));
  json items = json::array();
  std::vector<fs::path> files;
  for (const auto& entry : listMultisamples(paths, roots)) {
    const auto text = lowered(entry.name + " " + entry.file.stem().string() + " " + entry.file.parent_path().filename().string());
    if (!std::all_of(words.begin(), words.end(), [&](const auto& w) { return text.find(w) != std::string::npos; })) continue;
    char line[160];
    std::snprintf(line, sizeof line, " | %d notes %s-%s | %.1f s | %.0f Hz", entry.notes, noteName(entry.low).c_str(),
                  noteName(entry.high).c_str(), entry.seconds, static_cast<double>(entry.bright));
    items.push_back(entry.name + line);
    files.push_back(entry.file);
  }
  fs::path root = files.empty() ? fs::path{} : files.front().parent_path();
  for (const auto& file : files)
    while (root != root.root_path() && file.lexically_relative(root).string().starts_with("..")) root = root.parent_path();
  for (std::size_t i = 0; i < files.size(); ++i) items[i] = items[i].get<std::string>() + " | " + files[i].lexically_relative(root).string();
  return {{"total", items.size()}, {"columns", "name | notes, as named | longest | centre of its spectrum (higher is brighter) | file, from folder"},
          {"folder", root.string()}, {"items", items}, {"field", "tracks[].multisample, as folder/file"}};
}

// What's in one file: where its phrases are and which notes they have.
json phrases(const Paths& paths, const Args& args) {
  if (args.size() != 2 && !(args.size() == 4 && args[2] == "--longest"))
    throw std::invalid_argument("phrases FILE [--longest SECONDS]");
  const auto file = fs::absolute(expandHome(args[1])).lexically_normal();
  const double longest = args.size() == 4 ? static_cast<double>(natural(args[3], 1, 300)) : 4;
  std::string error;
  const auto sample = SampleLoader::loadNow(file, error);
  if (!sample) throw std::invalid_argument(error.empty() ? "Can't read " + file.string() : error);
  const auto about = sampleAbout(paths, file);
  static constexpr const char* tones[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  auto items = json::array();
  constexpr int most = 64;
  const auto found = samplePhrases(*sample, longest, most);
  for (const auto& p : found) {
    char line[128];
    int n = std::snprintf(line, sizeof line, "%.2f | %.2f", p.from, p.to - p.from);
    if (about.bpm) n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " | %.2f | %.2f", p.from * about.bpm / 60, (p.to - p.from) * about.bpm / 60);
    std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " | %.0f dB |", static_cast<double>(p.loudDb));
    std::string text = line;
    for (int tone : p.tones) text += std::string(" ") + tones[tone];
    items.push_back(std::move(text));
  }
  json out = {{"file", file.string()},
              {"seconds", std::round(sample->seconds() * 100) / 100},
              {"bpm", about.bpm ? json(about.bpm) : json(nullptr)},
              {"key", about.key.empty() ? json(nullptr) : json(about.key)},
              {"columns", std::string("offset | seconds") + (about.bpm ? " | starts on beat | beats" : "") + " | level | strongest pitches, overtones among them"},
              {"phrases", items},
              {"use", "{\"op\":\"loop\",\"file\":…,\"track\":…,\"row\":…,\"offset\":…,\"seconds\":…} plays one in time with the song"}};
  if (static_cast<int>(found.size()) == most) out["more"] = "Only the first " + std::to_string(most) + " are listed";
  return out;
}

json sampleCommand(const Paths& paths, const std::vector<std::string>& args) {
  if (args.at(0) == "phrases") return phrases(paths, args);
  if (args.at(0) == "multisamples") return instruments(paths, args);
  if (args.at(0) == "scan-samples") return scan(paths, args);
  if (args[0] == "tag-sample") return tag(paths, args);
  if (args.size() == 2 && args[1] == "--roots") {  // the folders set up in ion
    std::vector<std::string> warnings;
    auto roots = json::array();
    for (const auto& root : Config::load(paths.configFile, warnings).sampleRoots) roots.push_back(expandHome(root).string());
    return {{"roots", roots}};
  }
  SampleFilter filter;
  std::size_t offset = 0, limit = 64;
  fs::path project;
  bool current = false, lines = false;
  fs::path like;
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
    else if (option == "--like")
      like = expandHome(next(args, i));
    else if (option == "--lines")
      lines = true;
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
  // Nothing has every word: say how many would match without each of them.
  json without;
  if (matches.empty()) {
    std::istringstream in(filter.query);
    const std::vector<std::string> terms{std::istream_iterator<std::string>(in), {}};
    auto fewer = filter;
    for (std::size_t skip = 0; terms.size() > 1 && terms.size() <= 12 && skip < terms.size(); ++skip) {
      fewer.query.clear();
      for (std::size_t i = 0; i < terms.size(); ++i)
        if (i != skip) fewer.query += terms[i] + " ";
      if (const auto n = findSamples(entries, fewer).size()) without[terms[skip]] = n;
    }
    if (!filter.category.empty()) {
      fewer = filter;
      fewer.category.clear();
      if (const auto n = findSamples(entries, fewer).size()) without["the category"] = n;
    }
  }
  if (!like.empty()) {
    like = fs::absolute(like).lexically_normal();
    const auto target = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.path == like; });
    if (target == entries.end()) throw std::invalid_argument("not in the sample index: " + like.string());
    matches = alikeSamples(entries, *target, std::move(matches));
  }
  const auto words = soundWords(entries);
  if (current) std::erase_if(matches, [&](int index) { return !currentSample(entries[index], roots); });
  const auto last = std::min(matches.size(), offset + limit);
  json items = json::array();
  if (lines) {
    // Paths from the folder they share.
    fs::path root;
    for (std::size_t i = offset; i < last; ++i) {
      const auto folder = entries[matches[i]].path.parent_path();
      if (i == offset) root = folder;
      while (root != root.root_path() && folder != root && folder.lexically_relative(root).string().starts_with(".."))
        root = root.parent_path();
    }
    for (std::size_t i = offset; i < last; ++i) items.push_back(lineOf(entries[matches[i]], root, words[matches[i]]));
    if (matches.empty()) {
      json nothing = {{"total", 0}};
      if (!without.empty())
        nothing["matches_without"] = std::move(without);
      else if (entries.empty())
        nothing["hint"] = "No samples are indexed here. See samples --roots, then scan-samples";
      else
        nothing["hint"] = "Nothing is called that. Try another word for it, a --category with is: words, or --like a file that's close";
      return nothing;
    }
    return {{"total", matches.size()},
            {"next", last < matches.size() ? json(last) : json(nullptr)},
            {"folder", root.string()},
            {"files", std::move(items)}};
  }
  for (std::size_t i = offset; i < last; ++i) items.push_back(entry(entries[matches[i]], project, words[matches[i]]));
  return {{"total", matches.size()},
          {"offset", offset},
          {"next", last < matches.size() ? json(last) : json(nullptr)},
          {"items", std::move(items)}};
}
}  // namespace ion
