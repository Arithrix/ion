#pragma once

#include <filesystem>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <span>
#include <string>
#include <vector>

#include "library/sample_index.h"

namespace ion {
class Session;

struct MediaUse {
  int track = 0;
  int pad = -1;
  std::string pattern;
  int clip = -1;
  double row = 0;
};
struct MediaAsset {
  std::string file;  // Exact, as stored in the project
  std::filesystem::path resolved;
  std::vector<MediaUse> uses;
  std::string error;
  bool missing = false, loading = false, local = false, sampler = false;
  double lastOffset = 0, windowEnd = 0;
  bool needsRepair() const { return missing || !error.empty(); }
  std::string_view status() const;
  bool accepts(const AudioFileInfo& info) const;
};
std::vector<MediaAsset> projectMedia(const Session& s);
std::string projectReference(const Session& s, const std::filesystem::path& absolute);

struct MediaLink {
  std::string from, file;
  int uses = 0;
};
inline constexpr int kMaxMediaLinks = 4096;
std::vector<MediaLink> readMediaLinks(const nlohmann::json& edits);

// Candidate matches compare case-insensitive leaf names. Prefer matching
// parent directories and old metadata. Never assume the same audio content.
struct MediaMatch {
  int index;
  int commonParents = 0;
  bool sameSize = false, exactName = false, shortWindow = false;
};
class MediaMatches {
 public:
  explicit MediaMatches(std::span<const SampleEntry> entries, std::span<const std::filesystem::path> roots = {});
  std::vector<MediaMatch> find(const MediaAsset& asset, bool includeCurrent = false) const;

 private:
  std::span<const SampleEntry> entries_;
  std::vector<std::filesystem::path> roots_;
  std::map<std::string, std::vector<int>, std::less<>> names_;
};
struct MediaOptions {
  int offset = 0, limit = 64;
  std::string source;
  bool missing = false, candidates = false;
  std::vector<std::filesystem::path> roots;
};
nlohmann::json mediaReport(const Session& s, const MediaOptions& options);
}  // namespace ion
