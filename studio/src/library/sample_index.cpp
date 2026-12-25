#include "library/sample_index.h"

#include <sqlite3.h>
#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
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
)sql";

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
};
std::optional<Stamp> stamp(const fs::path& path) {
  struct stat st{};
  if (::lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) return {};
  const auto s = st.st_mtim.tv_sec;
  // Clamp the file system's timestamp before converting it to nanoseconds.
  constexpr int64_t maxSeconds = (std::numeric_limits<int64_t>::max() - 999999999) / 1000000000;
  return Stamp{std::clamp<int64_t>(s, -maxSeconds, maxSeconds) * 1000000000 + st.st_mtim.tv_nsec, st.st_size, true};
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
  Query rows(db.get(), "SELECT path,modified,bytes,seconds,rate,channels,valid,available,starred,tags FROM sample");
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
    describeSample(item);
  }
  return entries;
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
      if (within(path, list)) previous.emplace(std::move(path), Stamp{rows.num(1), rows.num(2), rows.num(3) != 0});
    }
  }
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
    seen.insert(path);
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
  for (const auto& [path, state] : previous)
    if (state.available && !seen.contains(path)) absent.push_back(path);
  if (cancelled() || (changes.empty() && absent.empty())) return report;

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
}  // namespace ion
