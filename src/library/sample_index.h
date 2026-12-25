#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "library/sample_loader.h"

namespace ion {
struct Paths;

// The catalog owns metadata only. Projects keep ordinary file references.
struct SampleEntry {
  std::filesystem::path path;
  std::string name, tags;
  int64_t modified = 0, bytes = 0;
  AudioFileInfo info;
  bool available = true, starred = false;
  // Parsed from explicit tags or file names, never inferred from sound.
  std::string category, key, searchable;
  int bpm = 0;
  std::string_view status() const;
};
struct ScanProgress {
  std::atomic<int> visited{0}, examined{0}, written{0};
  std::atomic<bool> cancel{false};
};
struct ScanReport {
  int added = 0, updated = 0, kept = 0, missing = 0, invalid = 0, skipped = 0;
  bool cancelled = false;
  std::vector<std::string> problems;
};

// Scan with a private connection. Existing rows are refreshed in one short
// transaction, preserving personal metadata on concurrent edits and rescans.
ScanReport scanSamples(const Paths& paths, std::span<const std::filesystem::path> roots, ScanProgress& progress,
                       bool refresh = false);
// No database is created by a read. Optional roots constrain visible paths.
std::vector<SampleEntry> indexedSamples(const Paths& paths, std::span<const std::filesystem::path> roots = {});
void labelSample(const Paths& paths, const std::filesystem::path& file, std::optional<bool> star,
                 const std::optional<std::string>& tags = {});
// A cached row can become stale between opening the index and loading.
bool fileCurrent(const SampleEntry& entry);
bool currentSample(const SampleEntry& entry, std::span<const std::filesystem::path> roots = {});
std::string normalizeSampleTags(const std::string& text);
void describeSample(SampleEntry& entry);
std::span<const std::string_view> sampleCategories();
enum class SampleOrder { Name, Shortest, Longest, Recent, Tempo, Folder };
std::string_view sampleSortName(SampleOrder by);
struct SampleFilter {
  std::string query{}, category{};
  SampleOrder order = SampleOrder::Name;
  bool starred = false;
  std::string status = "ready";  // any, ready, missing, invalid, long
};
// Optional ordering contains the whole catalog already sorted by filter.order.
std::vector<int> findSamples(std::span<const SampleEntry> entries, const SampleFilter& filter,
                             std::span<const int> ordering = {});
std::vector<int> sampleOrdering(std::span<const SampleEntry> entries, SampleOrder by);
}  // namespace ion
