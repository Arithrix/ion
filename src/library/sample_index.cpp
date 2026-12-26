#include "library/sample_index.h"

#include <sqlite3.h>
#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "project/paths.h"

namespace ion {
namespace {
namespace fs = std::filesystem;

constexpr auto schema = R"sql(
CREATE TABLE IF NOT EXISTS sample (
 path TEXT PRIMARY KEY,
 modified INTEGER NOT NULL,
 bytes INTEGER NOT NULL,
 seconds REAL NOT NULL,
 rate INTEGER NOT NULL,
 channels INTEGER NOT NULL,
 valid INTEGER NOT NULL,
 available INTEGER NOT NULL DEFAULT 1,
 starred INTEGER NOT NULL DEFAULT 0,
 tags TEXT NOT NULL DEFAULT ''
) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS sample_about (
 path TEXT PRIMARY KEY,
 words TEXT NOT NULL,
 genres TEXT NOT NULL,
 pack TEXT NOT NULL,
 folder TEXT NOT NULL,
 key TEXT NOT NULL,
 bpm INTEGER NOT NULL
) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS sample_sound (
 path TEXT PRIMARY KEY,
 modified INTEGER NOT NULL,
 bytes INTEGER NOT NULL,
 version INTEGER NOT NULL,
 sound TEXT NOT NULL
) WITHOUT ROWID;
)sql";
constexpr int kSoundVersion = 1;  // listenTo changed: listen again

using Connection = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
[[noreturn]] void fail(sqlite3* db) {
  throw std::runtime_error(std::string("sample index: ") + (db ? sqlite3_errmsg(db) : "database error"));
}
void exec(sqlite3* db, const char* sql) {
  if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) fail(db);
}
Connection connect(const Paths& paths, bool write) {
  const auto file = paths.dataDir / "samples.db";
  if (!write && !fs::exists(file)) return {nullptr, sqlite3_close};
  if (write) fs::create_directories(file.parent_path());
  sqlite3* raw = nullptr;
  const auto mode = write ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
  const int rc = sqlite3_open_v2(file.c_str(), &raw, mode | SQLITE_OPEN_NOFOLLOW, nullptr);
  Connection db(raw, sqlite3_close);
  if (rc != SQLITE_OK) fail(raw);
  sqlite3_busy_timeout(raw, 3500);
  exec(raw, "PRAGMA trusted_schema=OFF");
  if (write) exec(raw, schema);
  return db;
}
class Query {
 public:
  Query(sqlite3* db, const char* sql) : db_(db) {
    if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) fail(db);
  }
  Query(const Query&) = delete;
  Query& operator=(const Query&) = delete;
  ~Query() { sqlite3_finalize(stmt_); }
  void text(int n, const std::string& v) {
    if (sqlite3_bind_text(stmt_, n, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT) != SQLITE_OK) fail(db_);
  }
  void integer(int n, int64_t v) {
    if (sqlite3_bind_int64(stmt_, n, v) != SQLITE_OK) fail(db_);
  }
  void real(int n, double v) {
    if (sqlite3_bind_double(stmt_, n, v) != SQLITE_OK) fail(db_);
  }
  bool step() {
    const auto rc = sqlite3_step(stmt_);
    if (rc == SQLITE_DONE) return false;
    if (rc == SQLITE_ROW) return true;
    fail(db_);
  }
  void apply() {
    step();
    if (sqlite3_reset(stmt_) != SQLITE_OK) fail(db_);
  }
  std::string str(int n) const {
    const auto* p = sqlite3_column_text(stmt_, n);
    if (!p) fail(db_);
    return {reinterpret_cast<const char*>(p), static_cast<std::size_t>(sqlite3_column_bytes(stmt_, n))};
  }
  int64_t num(int n) const { return sqlite3_column_int64(stmt_, n); }
  double decimal(int n) const { return sqlite3_column_double(stmt_, n); }

 private:
  sqlite3* db_;
  sqlite3_stmt* stmt_ = nullptr;
};

bool safeText(const std::string& value) {
  bool plain = true;
  for (unsigned char c : value) {
    if (c < 32 || c == 127) return false;
    if (c >= 128) plain = false;
  }
  if (!plain) {
    // CLI responses and saved project paths must both be valid UTF-8.
    try {
      (void)nlohmann::json(value).dump();
    } catch (const nlohmann::json::exception&) {
      return false;
    }
  }
  return true;
}

struct Stamp {
  int64_t modified, bytes;
  bool available;
  // One file, whatever it's called.
  uint64_t device = 0, inode = 0;
  bool shared = false;  // it has other names
};
using FileId = std::pair<uint64_t, uint64_t>;
struct FileIdHash {
  std::size_t operator()(const FileId& id) const { return std::hash<uint64_t>{}(id.second * 31 + id.first); }
};
std::optional<Stamp> stamp(const fs::path& path) {
  struct stat st{};
  if (::lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) return {};
  const auto s = st.st_mtim.tv_sec;
  // Clamp the file system's timestamp before converting it to nanoseconds.
  constexpr int64_t maxSeconds = (std::numeric_limits<int64_t>::max() - 999999999) / 1000000000;
  return Stamp{std::clamp<int64_t>(s, -maxSeconds, maxSeconds) * 1000000000 + st.st_mtim.tv_nsec, st.st_size, true,
               st.st_dev, st.st_ino, st.st_nlink > 1};
}
bool within(const std::string& path, const std::vector<std::string>& roots) {
  if (roots.empty()) return true;
  return std::any_of(roots.begin(), roots.end(), [&](const std::string& r) {
    return path == r || r == "/" || (path.size() > r.size() && path[r.size()] == '/' && path.starts_with(r));
  });
}
std::string normalized(const fs::path& input) {
  if (input.empty() || !safeText(input.string())) throw std::invalid_argument("invalid sample path");
  auto path = fs::absolute(input).lexically_normal();
  if (!path.has_filename() && path != path.root_path()) path = path.parent_path();
  if (!safeText(path.string())) throw std::invalid_argument("invalid sample path");
  return path.string();
}
std::vector<std::string> filters(std::span<const fs::path> roots) {
  std::vector<std::string> list;
  for (const auto& p : roots) list.push_back(normalized(p));
  return list;
}

struct Update {
  std::string path;
  Stamp stat;
  AudioFileInfo info;
};
void issue(ScanReport& report, const std::string& message) {
  ++report.skipped;
  if (report.problems.size() < 16) report.problems.push_back(safeText(message) ? message : "invalid file name");
}

bool hasTable(sqlite3* db, const char* name) {
  Query q(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1");
  q.text(1, name);
  return q.step();
}

// One line of the library's index. `path` is the file where the index says it is.
struct Described {
  fs::path path, original;
  SampleEntry::About about;
  std::string key;
  int bpm = 0;
};
std::vector<std::vector<std::string>> readCsv(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> row;
  std::string cell;
  bool quoted = false, any = false;
  const auto endCell = [&] { row.push_back(std::exchange(cell, {})); };
  const auto endRow = [&] {
    if (any) endCell(), rows.push_back(std::exchange(row, {}));
    any = false;
  };
  for (char c; in.get(c);) {
    if (quoted) {
      if (c != '"')
        cell += c;
      else if (in.peek() == '"')
        cell += static_cast<char>(in.get());
      else
        quoted = false;
      continue;
    }
    if (c == '\n') {
      endRow();
      continue;
    }
    if (c == '\r') continue;
    any = true;
    if (c == '"')
      quoted = true;
    else if (c == ',')
      endCell();
    else
      cell += c;
    if (rows.size() > 1000000 || cell.size() > 65536) return rows;
  }
  endRow();
  return rows;
}
std::vector<Described> readLibraryIndex(const fs::path& file) {
  const auto rows = readCsv(file);
  std::vector<Described> out;
  if (rows.empty()) return out;
  const auto column = [&](std::string_view name) {
    const auto it = std::find(rows[0].begin(), rows[0].end(), name);
    return it == rows[0].end() ? std::string::npos : static_cast<std::size_t>(it - rows[0].begin());
  };
  const auto type = column("by_type"), original = column("original_path"), genres = column("genres"), pack = column("pack"),
             key = column("key"), chord = column("chord_type"), bpm = column("bpm"), words = column("tags");
  if (type == std::string::npos) return out;
  for (std::size_t i = 1; i < rows.size(); ++i) {
    const auto cell = [&](std::size_t c) { return c < rows[i].size() && safeText(rows[i][c]) ? rows[i][c].substr(0, 1024) : std::string(); };
    if (cell(type).empty()) continue;
    Described d;
    d.path = file.parent_path() / "By Type" / cell(type);
    if (!cell(original).empty()) d.original = file.parent_path().parent_path() / cell(original);
    d.about = {cell(words), cell(genres), cell(pack), fs::path(cell(type)).parent_path().string()};
    d.key = sampleKey(cell(key) + (cell(chord) == "minor" ? "m" : ""));
    d.bpm = std::atoi(cell(bpm).c_str());
    if (d.bpm < 20 || d.bpm > 400) d.bpm = 0;
    out.push_back(std::move(d));
  }
  return out;
}
}  // namespace

std::string_view SampleEntry::status() const {
  if (!available) return "missing";
  if (!info.ok || !info.rate || info.channels < 1 || !std::isfinite(info.seconds) || info.seconds <= 0)
    return "invalid";
  if (info.seconds > SampleLoader::kMaxSeconds) return "long";
  return "ready";
}

bool fileCurrent(const SampleEntry& entry) {
  auto current = stamp(entry.path);
  return current && entry.available && current->modified == entry.modified && current->bytes == entry.bytes;
}

bool currentSample(const SampleEntry& entry, std::span<const fs::path> roots) {
  if (entry.status() != "ready" || !fileCurrent(entry)) return false;
  std::error_code ec;
  const auto canonical = fs::canonical(entry.path, ec);
  if (ec || canonical != entry.path || !isAudioFile(entry.path)) return false;
  if (roots.empty()) return true;
  for (const auto& root : roots) {
    const auto relative = canonical.lexically_relative(root);
    if (!relative.empty() && std::none_of(relative.begin(), relative.end(), [](const auto& part) {
          return part.string().starts_with('.') || part == "proposals";
        }))
      return true;
  }
  return false;
}

std::vector<SampleEntry> indexedSamples(const Paths& paths, std::span<const fs::path> roots) {
  const auto allowed = filters(roots);
  auto db = connect(paths, false);
  std::vector<SampleEntry> entries;
  if (!db) return entries;
  // An index from before these tables has neither until its next scan.
  const bool more = hasTable(db.get(), "sample_about") && hasTable(db.get(), "sample_sound");
  Query rows(db.get(), more ? R"sql(SELECT s.path,s.modified,s.bytes,seconds,rate,channels,valid,available,starred,tags,
    ifnull(a.words,''),ifnull(a.genres,''),ifnull(a.pack,''),ifnull(a.folder,''),ifnull(a.key,''),ifnull(a.bpm,0),
    CASE WHEN h.modified=s.modified AND h.bytes=s.bytes THEN h.sound ELSE '' END
    FROM sample s LEFT JOIN sample_about a ON a.path=s.path LEFT JOIN sample_sound h ON h.path=s.path)sql"
    : "SELECT path,modified,bytes,seconds,rate,channels,valid,available,starred,tags FROM sample");
  while (rows.step()) {
    auto file = rows.str(0);
    if (!within(file, allowed)) continue;
    if (!safeText(file) || file.size() > 4096 || !fs::path(file).is_absolute() || normalized(file) != file) continue;
    auto& item = entries.emplace_back();
    item.path = file;
    item.modified = rows.num(1);
    item.bytes = rows.num(2);
    item.info = {rows.num(6) != 0, rows.decimal(3), static_cast<unsigned>(rows.num(4)), static_cast<int>(rows.num(5))};
    item.available = rows.num(7) != 0;
    item.starred = rows.num(8) != 0;
    item.tags = rows.str(9);
    if (!safeText(item.tags) || item.tags.size() > 256) item.tags.clear();
    if (more) {
      item.about = {rows.str(10), rows.str(11), rows.str(12), rows.str(13)};
      item.key = rows.str(14);
      item.bpm = static_cast<int>(rows.num(15));
      item.sound = SampleSound::parse(rows.str(16));
    }
    describeSample(item);
  }
  return entries;
}

SampleEntry sampleAbout(const Paths& paths, const fs::path& file) {
  const std::array only{file};
  if (auto entries = indexedSamples(paths, only); entries.size() == 1 && entries[0].path == file) return entries[0];
  SampleEntry entry;
  entry.path = file;
  entry.info = probeAudioFile(file);
  describeSample(entry);
  return entry;
}

void labelSample(const Paths& paths, const fs::path& path, std::optional<bool> star,
                 const std::optional<std::string>& tags) {
  if (!tags && !star) throw std::invalid_argument("specify tags or a favorite");
  if (tags && !safeText(*tags)) throw std::invalid_argument("invalid sample tags");
  const auto id = normalized(path);
  const auto labels = tags ? normalizeSampleTags(*tags) : std::string();
  auto db = connect(paths, true);
  Query set(db.get(), "UPDATE sample SET tags=COALESCE(?1,tags),starred=COALESCE(?2,starred) WHERE path=?3");
  if (tags) set.text(1, labels);
  if (star) set.integer(2, *star);
  set.text(3, id);
  set.apply();
  if (sqlite3_changes(db.get()) != 1) throw std::invalid_argument("sample is not in the index");
}

ScanReport scanSamples(const Paths& paths, std::span<const fs::path> roots, ScanProgress& progress, bool refresh) {
  if (roots.empty()) throw std::invalid_argument("choose at least one sample folder");
  ScanReport report;
  const auto list = filters(roots);
  std::unordered_map<std::string, Stamp> previous;
  std::vector<std::string> known;  // in the index, under any folder
  std::unordered_set<std::string> seen;
  std::vector<Update> changes;
  auto cancelled = [&]() {
    if (!progress.cancel.load(std::memory_order_relaxed)) return false;
    report.cancelled = true;
    report.added = report.updated = report.kept = report.missing = report.invalid = 0;
    return true;
  };
  // Do not hold a reader or writer transaction while walking the file system.
  if (auto db = connect(paths, false)) {
    Query rows(db.get(), "SELECT path,modified,bytes,available FROM sample");
    while (rows.step()) {
      if (cancelled()) return report;
      auto path = rows.str(0);
      known.push_back(path);
      if (within(path, list)) previous.emplace(std::move(path), Stamp{rows.num(1), rows.num(2), rows.num(3) != 0});
    }
  }
  // The library's own index, wherever it is relative to the folder scanned.
  std::vector<Described> described;
  std::unordered_map<FileId, std::size_t, FileIdHash> describedAs;
  std::unordered_map<std::string, std::size_t> aboutPath;
  {
    std::unordered_set<std::string> read;
    for (const auto& root : list) {
      std::vector<fs::path> places;
      for (fs::path p = root; p.has_relative_path(); p = p.parent_path()) places.push_back(p);
      std::error_code ec;
      for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (std::error_code e; it->is_directory(e) && !it->is_symlink(e)) places.push_back(it->path());
      for (const auto& place : places) {
        const auto file = place / ".index.csv";
        if (cancelled()) return report;
        if (!stamp(file) || !read.insert(file.string()).second) continue;
        for (auto& d : readLibraryIndex(file)) {
          for (const auto& p : {d.path, d.original})
            if (auto s = p.empty() ? std::nullopt : stamp(p)) describedAs.emplace(FileId{s->device, s->inode}, described.size());
          described.push_back(std::move(d));
        }
      }
    }
  }
  // Which name a file with several goes by: one already indexed, or its place
  // in the library, or the first found.
  std::unordered_map<FileId, std::string, FileIdHash> names;
  for (const auto& path : known)
    if (const auto s = stamp(path); s && s->shared && isAudioFile(path)) {
      auto& name = names[{s->device, s->inode}];
      if (name.empty() || path < name) name = path;
    }
  for (const auto& [id, i] : describedAs) {
    const auto path = described[i].path.lexically_normal().string();
    if (const auto s = stamp(path); s && FileId{s->device, s->inode} == id && within(path, list)) names.emplace(id, path);
  }
  std::vector<std::string> renamed;  // indexed under a name it no longer goes by
  auto inspect = [&](const fs::path& file) {
    if (!isAudioFile(file)) return;
    auto path = file.string();
    if (!safeText(path) || path.size() > 4096) {
      issue(report, "unsupported file name");
      return;
    }
    if (seen.contains(path)) return;
    auto current = stamp(file);
    if (!current) {
      issue(report, "unreadable: " + path);
      return;
    }
    const FileId id{current->device, current->inode};
    if (current->shared && names.try_emplace(id, path).first->second != path) {
      ++report.copies;
      if (previous.contains(path)) renamed.push_back(path);
      return;
    }
    seen.insert(path);
    if (const auto it = describedAs.find(id); it != describedAs.end()) aboutPath.emplace(path, it->second);
    ++progress.visited;
    auto last = previous.find(path);
    if (!refresh && last != previous.end() && last->second.available && last->second.modified == current->modified &&
        last->second.bytes == current->bytes) {
      ++report.kept;
      return;
    }
    auto info = probeAudioFile(file);
    ++progress.examined;
    if (!std::isfinite(info.seconds) || info.seconds <= 0 || info.channels < 1 || !info.rate) info = {};
    if (!info.ok) ++report.invalid;
    if (last == previous.end())
      ++report.added;
    else
      ++report.updated;
    changes.push_back({std::move(path), *current, info});
  };
  for (const auto& root : list) {
    if (cancelled()) return report;
    std::error_code ec;
    const auto kind = fs::symlink_status(root, ec);
    if (ec || fs::is_symlink(kind) || !fs::exists(kind)) {
      issue(report, "folder unavailable or symlink: " + root);
      continue;
    }
    if (fs::is_regular_file(kind)) {
      if (isAudioFile(root))
        inspect(root);
      else
        issue(report, "expected WAV, FLAC or AIFF: " + root);
      continue;
    }
    if (!fs::is_directory(kind)) {
      issue(report, "not a sample folder: " + root);
      continue;
    }
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator{}; it.increment(ec)) {
      if (cancelled()) return report;
      const auto& path = it->path();
      const auto name = path.filename().string();
      std::error_code typeError;
      const auto type = it->symlink_status(typeError);
      if (name.starts_with('.') || name == "proposals" || fs::is_symlink(type) || typeError) {
        it.disable_recursion_pending();
        if (typeError) issue(report, "cannot inspect: " + path.string());
      } else if (fs::is_regular_file(type))
        inspect(path);
    }
    if (ec) issue(report, "folder scan incomplete: " + root);
  }
  std::vector<std::string> absent;
  const std::unordered_set<std::string> copies(renamed.begin(), renamed.end());
  for (const auto& [path, state] : previous)
    if (state.available && !seen.contains(path) && !copies.contains(path)) absent.push_back(path);
  if (cancelled() || (changes.empty() && absent.empty() && aboutPath.empty() && renamed.empty())) return report;

  auto db = connect(paths, true);
  exec(db.get(), "BEGIN IMMEDIATE");
  Query update(db.get(), R"sql(
    INSERT INTO sample (path,modified,bytes,seconds,rate,channels,valid) VALUES (?1,?2,?3,?4,?5,?6,?7)
    ON CONFLICT(path) DO UPDATE SET modified=excluded.modified,bytes=excluded.bytes,seconds=excluded.seconds,
      rate=excluded.rate,channels=excluded.channels,valid=excluded.valid,available=1
  )sql");
  for (const auto& row : changes) {
    if (cancelled()) return report;  // the connection rolls back on close
    update.text(1, row.path);
    update.integer(2, row.stat.modified);
    update.integer(3, row.stat.bytes);
    update.real(4, row.info.seconds);
    update.integer(5, row.info.rate);
    update.integer(6, row.info.channels);
    update.integer(7, row.info.ok);
    update.apply();
    ++progress.written;
  }
  Query about(db.get(), "INSERT OR REPLACE INTO sample_about (path,words,genres,pack,folder,key,bpm) VALUES (?1,?2,?3,?4,?5,?6,?7)");
  for (const auto& [path, i] : aboutPath) {
    const auto& d = described[i];
    about.text(1, path);
    about.text(2, d.about.words);
    about.text(3, d.about.genres);
    about.text(4, d.about.pack);
    about.text(5, d.about.folder);
    about.text(6, d.key);
    about.integer(7, d.bpm);
    about.apply();
  }
  Query drop(db.get(), "DELETE FROM sample WHERE path=?1 AND starred=0 AND tags=''");
  for (const auto& path : renamed) {
    drop.text(1, path);
    drop.apply();
  }
  // Do not mark a file stale if another scan replaced its metadata.
  Query mark(db.get(), "UPDATE sample SET available=0 WHERE path=?1 AND modified=?2 AND bytes=?3 AND available=1");
  for (const auto& path : absent) {
    if (cancelled()) return report;
    const auto& last = previous.at(path);
    mark.text(1, path);
    mark.integer(2, last.modified);
    mark.integer(3, last.bytes);
    mark.apply();
    report.missing += sqlite3_changes(db.get());
  }
  if (cancelled()) return report;
  exec(db.get(), "COMMIT");
  return report;
}

int listenSamples(const Paths& paths, std::span<const fs::path> roots, ScanProgress& progress) {
  struct Job {
    std::string path;
    int64_t modified, bytes;
    std::string sound;
  };
  std::vector<Job> jobs;
  const auto list = filters(roots);
  if (!connect(paths, false)) return 0;
  auto db = connect(paths, true);  // adds the tables to an older index
  {
    Query rows(db.get(), R"sql(SELECT s.path,s.modified,s.bytes FROM sample s LEFT JOIN sample_sound h ON h.path=s.path
      WHERE s.valid=1 AND s.available=1 AND s.seconds<=?1
        AND (h.path IS NULL OR h.modified!=s.modified OR h.bytes!=s.bytes OR h.version!=?2) ORDER BY s.path)sql");
    rows.real(1, SampleLoader::kMaxSeconds);
    rows.integer(2, kSoundVersion);
    while (rows.step())
      if (auto path = rows.str(0); within(path, list)) jobs.push_back({std::move(path), rows.num(1), rows.num(2), {}});
  }
  progress.toHear = static_cast<int>(jobs.size());
  Query put(db.get(), "INSERT OR REPLACE INTO sample_sound (path,modified,bytes,version,sound) VALUES (?1,?2,?3,?4,?5)");
  int done = 0;
  constexpr std::size_t kBatch = 256;
  for (std::size_t from = 0; from < jobs.size() && !progress.cancel.load(std::memory_order_relaxed); from += kBatch) {
    const auto end = std::min(jobs.size(), from + kBatch);
    std::atomic<std::size_t> next{from};
    {
      std::vector<std::jthread> threads;
      const auto listen = [&] {
        for (std::size_t i; (i = next.fetch_add(1)) < end && !progress.cancel.load(std::memory_order_relaxed);) {
          std::string error;
          try {
            if (const auto sample = SampleLoader::loadNow(jobs[i].path, error)) jobs[i].sound = listenTo(*sample).text();
          } catch (const std::exception&) { /* the file stays unheard */
          }
          ++progress.heard;
        }
      };
      const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, 32u);
      for (unsigned t = 1; t < count; ++t) threads.emplace_back(listen);
      listen();
    }
    exec(db.get(), "BEGIN IMMEDIATE");
    for (auto i = from; i < end; ++i) {
      if (jobs[i].sound.empty()) continue;
      put.text(1, jobs[i].path);
      put.integer(2, jobs[i].modified);
      put.integer(3, jobs[i].bytes);
      put.integer(4, kSoundVersion);
      put.text(5, jobs[i].sound);
      put.apply();
      ++done;
    }
    exec(db.get(), "COMMIT");
  }
  return done;
}
}  // namespace ion
