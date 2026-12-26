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
#include "library/sample_sound.h"

namespace ion {
struct Paths;

// The catalog owns metadata only. Projects keep ordinary file references.
struct SampleEntry {
  std::filesystem::path path;
  std::string name, tags;
  // What the library's own index says about it (see scanSamples).
  struct About {
    std::string words, genres, pack, folder;
  } about;
  std::optional<SampleSound> sound;  // once listened to
  int64_t modified = 0, bytes = 0;
  AudioFileInfo info;
  bool available = true, starred = false;
  // Parsed from explicit tags, the library's index or file names, never inferred from sound.
  std::string category, key, searchable;
  bool loop = false;  // a phrase in time, not a single hit
  int bpm = 0;
  std::string_view status() const;
};
struct ScanProgress {
  std::atomic<int> visited{0}, examined{0}, written{0}, heard{0}, toHear{0};
  std::atomic<bool> cancel{false};
};
struct ScanReport {
  int added = 0, updated = 0, kept = 0, missing = 0, invalid = 0, skipped = 0;
  int copies = 0;  // other names of a file already listed (hard links)
  bool cancelled = false;
  std::vector<std::string> problems;
};

// Scan with a private connection. Existing rows are refreshed in one short
// transaction, preserving personal metadata on concurrent edits and rescans.
// A file with several names (hard links) is listed once. A library that comes
// with an .index.csv (columns by_type, genres, pack, original_path, key,
// chord_type, bpm, tags) has its words, genres, keys and tempos read from it.
ScanReport scanSamples(const Paths& paths, std::span<const std::filesystem::path> roots, ScanProgress& progress,
                       bool refresh = false);
// Listens to files under `roots` (all when empty) that are new or have changed
// since the last time, on every processor. Returns how many. Can be cancelled;
// what's done is kept.
int listenSamples(const Paths& paths, std::span<const std::filesystem::path> roots, ScanProgress& progress);
// No database is created by a read. Optional roots constrain visible paths.
std::vector<SampleEntry> indexedSamples(const Paths& paths, std::span<const std::filesystem::path> roots = {});
// One file, from the index when it's there, or as far as its name tells.
SampleEntry sampleAbout(const Paths& paths, const std::filesystem::path& file);
void labelSample(const Paths& paths, const std::filesystem::path& file, std::optional<bool> star,
                 const std::optional<std::string>& tags = {});
// A cached row can become stale between opening the index and loading.
bool fileCurrent(const SampleEntry& entry);
bool currentSample(const SampleEntry& entry, std::span<const std::filesystem::path> roots = {});
std::string normalizeSampleTags(const std::string& text);
void describeSample(SampleEntry& entry);
std::span<const std::string_view> sampleCategories();
// Words for how a sample sounds beside the others of its type (a dark kick is
// dark for a kick): dark, bright, short, long, punchy, soft, noisy, tonal, sub,
// busy, sparse. Aligned with `entries`; bits index sampleSoundWords().
std::vector<uint16_t> soundWords(std::span<const SampleEntry> entries);
std::span<const std::string_view> sampleSoundWords();
// Orders `hits` by how alike they sound to `target`, the closest first, leaving
// out `target` and files not listened to.
std::vector<int> alikeSamples(std::span<const SampleEntry> entries, const SampleEntry& target, std::vector<int> hits);
// Semitones, −6…6, that take a sample in `from` to `to`, letting a minor key
// meet its relative major. Both as sampleKey gives them.
int keyShift(const std::string& from, const std::string& to);
// How a loop repeats: its beats, and the seconds of source they take (0 when
// that's all of it; a loop can end in a tail). None without a tempo.
struct LoopLength {
  double beats = 0, seconds = 0;
};
std::optional<LoopLength> loopLength(double seconds, double bpm);
// "Bb" and "A#" are one key. Empty when the text isn't a key.
std::string sampleKey(const std::string& text);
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
