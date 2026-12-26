#include "project/media.h"
#include "library/drum_sounds.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <tuple>

#include "project/session.h"

namespace ion {
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;

fs::path absolutePath(const fs::path& p) {
  return fs::absolute(p).lexically_normal();
}
std::string lower(std::string str) {
  for (char& c : str) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return str;
}
bool validPath(const std::string& file) {
  return !file.empty() && file.size() <= 4096 &&
         std::none_of(file.begin(), file.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

int common(fs::path a, fs::path b) {
  int depth = 0;
  while (a.has_filename() && b.has_filename() && lower(a.filename().string()) == lower(b.filename().string())) {
    ++depth;
    a = a.parent_path();
    b = b.parent_path();
  }
  return depth;
}
void require(bool allowed, const std::string& why) {
  if (!allowed) throw std::invalid_argument(why);
}
}  // namespace

bool MediaAsset::accepts(const AudioFileInfo& info) const {
  if (!info.ok || info.channels < 1 || !info.rate || !(info.seconds > 0 && info.seconds <= SampleLoader::kMaxSeconds))
    return false;
  auto frames = std::llround(info.seconds * kSampleRate);
  return frames > std::llround(lastOffset * kSampleRate) && (!sampler || frames >= 4);
}

std::string_view MediaAsset::status() const {
  if (missing) return "missing";
  if (!error.empty()) return "unreadable";
  return loading ? "loading" : "ready";
}

std::string projectReference(const Session& s, const fs::path& path) {
  if (!s.name().empty()) {
    auto relative = absolutePath(path).lexically_relative(absolutePath(s.paths().projectDir(s.name())));
    if (!relative.empty() && *relative.begin() != ".." && !relative.string().starts_with('~')) return relative.string();
  }
  return path.string();
}

std::vector<MediaAsset> projectMedia(const Session& s) {
  std::map<std::string, MediaAsset> bank;
  auto add = [&](const std::string& path) -> MediaAsset& {
    auto [it, first] = bank.try_emplace(path);
    auto& row = it->second;
    if (first) {
      row.file = path;
      row.resolved = absolutePath(s.resolveSample(path));
      std::error_code ec;
      row.missing = !fs::is_regular_file(row.resolved, ec);
      const auto rel = projectReference(s, row.resolved);
      row.local = !fs::path(rel).is_absolute();
    }
    return row;
  };
  for (int track = 0; track < s.trackCount(); ++track) {
    const auto& t = s.track(track);
    const bool sampler = t.engine == EngineType::Sampler;
    if (t.engine != EngineType::Drum && !sampler) continue;
    for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
      const auto& file = t.pads[pad].sample;
      if (file.empty() || builtinDrum(file)) continue;
      auto& row = add(file);
      row.uses.push_back({track, pad, {}, -1, 0});
      row.sampler |= sampler;
      row.loading |= s.padStatus(track, pad) == Session::PadStatus::Loading;
      if (auto err = s.padError(track, pad); !err.empty()) row.error = err;
      if (sampler && s.padSample(track, pad) && s.padSample(track, pad)->frames < 4)
        row.error = "sampler needs four frames";
    }
  }
  auto gather = [&](const std::string& pattern, const std::vector<Clip>& clips) {
    for (int i = 0; i < static_cast<int>(clips.size()); ++i) {
      const auto& c = clips[i];
      auto& row = add(c.file);
      row.uses.push_back({c.track, -1, pattern, i, c.row});
      row.lastOffset = std::max(row.lastOffset, c.offset);
      row.windowEnd = std::max(row.windowEnd, c.offset + c.span);
      if (auto err = s.clipError(c.file); !err.empty())
        row.error = err;
      else
        row.loading |= !s.clipSample(c.file);
    }
  };
  gather({}, s.song().clips);
  for (const auto& p : s.song().patterns) gather(p.id, p.clips);
  std::vector<MediaAsset> assets;
  assets.reserve(bank.size());
  for (auto& [_, row] : bank) assets.push_back(std::move(row));
  return assets;
}

std::vector<MediaLink> readMediaLinks(const json& edits) {
  require(edits.is_array() && !edits.empty() && edits.size() <= kMaxMediaLinks, "relink expects 1..4096 links");
  std::vector<MediaLink> links;
  for (const auto& item : edits) {
    require(
        item.is_object() && item.size() == 3 && item.contains("from") && item.contains("file") && item.contains("uses"),
        "each relink needs exactly from, file and uses");
    const auto& uses = item.at("uses");
    require(uses.is_number_integer() && uses.get<double>() >= 1 &&
                uses.get<double>() <= kMaxPatterns * kMaxClips + kMaxSongClips + kMaxTracks * DrumEngine::kPads,
            "invalid relink use count");
    links.push_back({item.at("from").get<std::string>(), item.at("file").get<std::string>(), uses.get<int>()});
  }
  return links;
}

void Session::relinkMedia(std::span<const MediaLink> links) {
  require(!links.empty() && links.size() <= kMaxMediaLinks, "expected 1..4096 media links");
  auto assets = projectMedia(*this);
  std::map<std::string, const MediaLink*, std::less<>> replace;
  std::map<fs::path, AudioFileInfo> probes;
  for (const auto& link : links) {
    require(validPath(link.from) && validPath(link.file), "invalid relink path");
    require(link.file != link.from, "source and replacement are identical");
    require(replace.emplace(link.from, &link).second, "duplicate relink source: " + link.from);
    auto found = std::lower_bound(assets.begin(), assets.end(), link.from,
                                  [](const auto& a, const auto& key) { return a.file < key; });
    require(found != assets.end() && found->file == link.from, "unreferenced media path: " + link.from);
    require(link.uses == static_cast<int>(found->uses.size()), "media use count changed: " + link.from);
    const auto path = resolveSample(link.file);
    auto [probe, added] = probes.try_emplace(path);
    if (added) {
      std::error_code ec;
      require(isAudioFile(path) && fs::is_regular_file(path, ec), "choose an existing WAV, FLAC or AIFF: " + link.file);
      probe->second = probeAudioFile(path);
    }
    require(found->accepts(probe->second), "replacement is unreadable or too short for its destination: " + link.file);
  }
  // Every assignment is evaluated against the original document. A→B and
  // B→C in one transaction must not cause an accidental A→C cascade.
  auto next = song();
  for (auto& clip : next.clips)
    if (auto it = replace.find(clip.file); it != replace.end()) clip.file = it->second->file;
  for (auto& p : next.patterns)
    for (auto& clip : p.clips)
      if (auto it = replace.find(clip.file); it != replace.end()) clip.file = it->second->file;

  std::string error;
  const auto title = "Relink " + std::to_string(links.size()) + (links.size() == 1 ? " file" : " files");
  if (!setSong(std::move(next), title, error)) throw std::invalid_argument(error);
  // A destination may have been referenced while its device was offline.
  // syncClips retains an existing entry, so queue a fresh read in that case.
  for (const auto& link : links) {
    auto found = clips_.find(link.file);
    if (found == clips_.end() || found->second.loading || found->second.error.empty()) continue;
    auto& entry = found->second;
    entry = {nextTag_++, true, nullptr, {}};
    loader_->request(resolveSample(link.file), entry.tag);
  }
  editLabel(title);
  for (const auto& asset : assets) {
    auto it = replace.find(asset.file);
    if (it == replace.end()) continue;
    for (const auto& use : asset.uses) {
      if (use.pad < 0) continue;
      if (zoneCount(use.track)) {
        auto& zone = tracks_[static_cast<std::size_t>(use.track)].pads[static_cast<std::size_t>(use.pad)];
        zone.sample = it->second->file;
        requestPad(use.track, use.pad);
        markDirty();
      } else
        setPadSample(use.track, use.pad, it->second->file);
    }
  }
}

int Session::retryUnavailableMedia() {
  int count = 0;
  for (int t = 0; t < trackCount(); ++t) {
    const auto kind = track(t).engine;
    const int n = kind == EngineType::Drum || kind == EngineType::Sampler ? DrumEngine::kPads : 0;
    for (int pad = 0; pad < n; ++pad)
      if (padStatus(t, pad) == PadStatus::Failed) {
        requestPad(t, pad);
        ++count;
      }
  }
  for (auto& [file, source] : clips_)
    if (!source.error.empty() && !source.loading) {
      source = {nextTag_++, true, nullptr, {}};
      loader_->request(resolveSample(file), source.tag);
      ++count;
    }
  return count;
}

MediaMatches::MediaMatches(std::span<const SampleEntry> entries, std::span<const fs::path> roots)
    : entries_(entries), roots_(roots.begin(), roots.end()) {
  for (int i = 0; i < static_cast<int>(entries.size()); i++) names_[lower(entries[i].name)].push_back(i);
}

std::vector<MediaMatch> MediaMatches::find(const MediaAsset& asset, bool includeCurrent) const {
  std::vector<MediaMatch> matches;
  auto leaf = asset.resolved.filename().string();
  auto list = names_.find(lower(leaf));
  if (list == names_.end()) return matches;
  int64_t oldSize = 0;
  for (int i : list->second)
    if (entries_[i].path == asset.resolved) oldSize = entries_[i].bytes;
  for (int i : list->second) {
    const auto& e = entries_[i];
    if ((!includeCurrent && e.path == asset.resolved) || !asset.accepts(e.info) || !currentSample(e, roots_)) continue;
    matches.push_back({i, common(e.path.parent_path(), asset.resolved.parent_path()), oldSize > 0 && e.bytes == oldSize,
                       e.name == leaf, e.info.seconds + 0.5 / kSampleRate < asset.windowEnd});
  }
  std::sort(matches.begin(), matches.end(), [&](const MediaMatch& a, const MediaMatch& b) {
    auto score = [](const auto& m) { return std::tuple{!m.shortWindow, m.sameSize, m.commonParents, m.exactName}; };
    if (score(a) != score(b)) return score(a) > score(b);
    return entries_[a.index].path < entries_[b.index].path;
  });
  return matches;
}

namespace {
json location(const MediaUse& use) {
  if (use.pad >= 0) return {{"track", use.track + 1}, {"pad", use.pad + 1}};
  if (use.pattern.empty()) return {{"track", use.track + 1}, {"scope", "song"}, {"clip", use.clip}, {"row", use.row}};
  return {{"track", use.track + 1}, {"pattern", use.pattern}, {"clip", use.clip}, {"row", use.row}};
}
}  // namespace

json mediaReport(const Session& s, const MediaOptions& options) {
  require(options.limit >= 1 && options.limit <= 256 && options.offset >= 0,
          "limit must be 1..256 and offset nonnegative");
  auto assets = projectMedia(s);
  auto entries = options.candidates ? indexedSamples(s.paths(), options.roots) : std::vector<SampleEntry>{};
  MediaMatches index(entries, options.roots);
  int unavailable = 0, references = 0;
  for (const auto& file : assets) {
    unavailable += file.needsRepair();
    references += static_cast<int>(file.uses.size());
  }
  const bool detail = !options.source.empty();
  require(!detail || !options.missing, "choose --file or --missing");
  json result = {{"project", s.name()},      {"revision", s.revision()},   {"files", assets.size()},
                 {"references", references}, {"unavailable", unavailable}, {"offset", options.offset}};
  json items = json::array();
  int total = 0;
  for (const auto& file : assets) {
    if ((detail && file.file != options.source) || (options.missing && !file.needsRepair())) continue;
    if (!detail) {
      int i = total++;
      if (i < options.offset || i - options.offset >= options.limit) continue;
    }
    const int uses = static_cast<int>(file.uses.size());
    int start = detail ? std::min(uses, options.offset) : 0;
    int end = std::min(uses, start + (detail ? options.limit : 64));
    auto locations = json::array();
    for (int i = start; i < end; ++i) locations.push_back(location(file.uses[i]));
    json entry = {{"file", file.file},
                  {"local", file.local},
                  {"status", file.status()},
                  {"uses", uses},
                  {"locations", std::move(locations)},
                  {"more_locations", end < uses},
                  {"last_offset", file.lastOffset},
                  {"window_end", file.windowEnd}};
    if (!file.error.empty()) entry["error"] = file.error;
    if (options.candidates) {
      auto candidates = json::array();
      auto matches = index.find(file);
      for (const auto& match : matches) {
        if (candidates.size() >= 16) break;
        const auto& candidate = entries[match.index];
        candidates.push_back({{"file", projectReference(s, candidate.path)},
                              {"seconds", candidate.info.seconds},
                              {"channels", candidate.info.channels},
                              {"rate", candidate.info.rate},
                              {"bytes", candidate.bytes},
                              {"same_bytes", match.sameSize},
                              {"same_folders", match.commonParents},
                              {"exact_name", match.exactName},
                              {"short_window", match.shortWindow}});
      }
      entry["candidates"] = std::move(candidates);
      entry["candidate_count"] = matches.size();
    }
    if (detail) {
      result["asset"] = std::move(entry);
      result["total"] = uses;
      result["next"] = end < uses ? json(end) : json(nullptr);
      return result;
    }
    items.push_back(std::move(entry));
  }
  require(!detail, "unreferenced media path: " + options.source);
  result["items"] = std::move(items);
  result["total"] = total;
  result["next"] = total - options.offset > options.limit ? json(options.offset + options.limit) : json(nullptr);
  return result;
}
}  // namespace ion
