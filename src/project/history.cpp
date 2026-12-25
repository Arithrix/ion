#include "project/history.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

#include "project/guard.h"
#include "project/session.h"

namespace ion {
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace std::chrono;
constexpr std::uintmax_t kAutoBytes = 256LL * 1024 * 1024;
constexpr std::string_view extension = ".ion.json";
constexpr std::size_t idSize = 34;  // kind, 16 hexadecimal microseconds, dash, revision
void require(bool ok, const std::string& error) {
  if (!ok) throw std::invalid_argument(error);
}
std::string hex(uint64_t n) {
  std::ostringstream out;
  out << std::hex << std::setw(16) << std::setfill('0') << n;
  return out.str();
}
std::string iso(uint64_t us) {
  const std::time_t seconds = static_cast<std::time_t>(us / 1000000);
  std::tm utc{};
  char buf[40];
  if (!gmtime_r(&seconds, &utc) || !std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &utc)) return {};
  return std::string(buf) + "." + std::to_string(1000000 + us % 1000000).substr(1) + "Z";
}

bool validTitle(const std::string& title) {
  if (title.empty() || title.size() > 96 || title.front() == ' ' || title.back() == ' ' ||
      std::any_of(title.begin(), title.end(), [](unsigned char c) { return c == '/' || c < 32 || c == 127; }))
    return false;
  try {
    // Validate UTF-8 before passing a filesystem name to the terminal or a client.
    (void)json(title).dump();
    return true;
  } catch (const json::exception&) {
    return false;
  }
}
fs::path folder(const Session& s) {
  require(validProjectName(s.name()), "Choose a project first");
  return s.paths().projectDir(s.name()) / "versions";
}
bool prepare(const Session& s, bool create) {
  const auto dir = folder(s);
  if (create) fs::create_directories(dir);
  const auto state = fs::symlink_status(dir);
  if (!fs::exists(state)) return false;
  require(fs::is_directory(state), "Versions needs a local folder without links");
  return true;
}

// Parse only filenames created by Studio. Never treat hand-placed JSON,
// linked paths or named checkpoints as disposable rolling history.
bool parseInfo(const fs::directory_entry& entry, VersionInfo& out) {
  std::string name = entry.path().filename().string();
  if (!name.ends_with(extension) || name.size() < idSize + extension.size() || name[17] != '-') return false;
  name.resize(name.size() - extension.size());
  const auto id = name.substr(0, idSize);
  if (id.substr(1, 16).find_first_not_of("0123456789abcdef") != std::string::npos ||
      id.substr(18).find_first_not_of("0123456789abcdef") != std::string::npos)
    return false;
  uint64_t us = 0;
  auto [end, ec] = std::from_chars(id.data() + 1, id.data() + 17, us, 16);
  if (ec != std::errc{} || end != id.data() + 17 || us > 253402300799999999ULL) return false;
  if (id.front() == 'a' && name.size() == idSize) {
    out.kind = VersionKind::Automatic;
    out.title = "Previous save";
  } else if (id.front() == 'k' && name.size() > idSize + 1 && name[idSize] == ' ') {
    out.kind = VersionKind::Named;
    out.title = name.substr(idSize + 1);
    if (!validTitle(out.title)) return false;
  } else
    return false;
  std::error_code error;
  if (!fs::is_regular_file(entry.symlink_status(error))) return false;
  out.path = entry.path();
  out.id = id;
  out.revision = id.substr(18);
  out.createdAt = iso(us);
  out.bytes = entry.file_size(error);
  return !error;
}

void addConflicts(const Session& s, std::vector<VersionInfo>& out) {
  const auto dir = s.paths().projectDir(s.name());
  if (!fs::is_directory(dir)) return;
  for (const auto& entry : fs::directory_iterator(dir)) {
    auto name = entry.path().filename().string();
    if (!name.starts_with("project.conflict-") || !name.ends_with(".json") || name.size() > 64) continue;
    auto tag = name.substr(17, name.size() - 22);
    if (tag.empty() || tag.find_first_not_of("0123456789-") != std::string::npos) continue;
    std::error_code error;
    if (!fs::is_regular_file(entry.symlink_status(error))) continue;
    auto bytes = entry.file_size(error);
    if (error) continue;
    auto when = fs::file_time_type::clock::to_sys(entry.last_write_time(error));
    if (error) continue;
    auto us = static_cast<uint64_t>(duration_cast<microseconds>(when.time_since_epoch()).count());
    out.push_back(
        {"conflict-" + tag, "Unsaved edits · session " + tag, iso(us), "", VersionKind::Conflict, entry.path(), bytes});
  }
}

ProjectVersion load(const VersionInfo& info) {
  struct File {
    int fd;
    ~File() {
      if (fd >= 0) ::close(fd);
    }
  } file{::open(info.path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
  struct stat st{};
  require(file.fd >= 0 && ::fstat(file.fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 &&
              static_cast<std::uintmax_t>(st.st_size) == info.bytes,
          "Version unavailable or changed · refresh the list");
  ProjectVersion version{info, {}};
  std::string& doc = version.document;
  doc.resize(static_cast<std::size_t>(info.bytes));
  for (std::size_t offset = 0; offset < doc.size();) {
    const auto n = ::read(file.fd, doc.data() + offset, doc.size() - offset);
    if (n < 0 && errno == EINTR) continue;
    require(n > 0, "Incomplete version document");
    offset += static_cast<std::size_t>(n);
  }
  char last;
  require(::read(file.fd, &last, 1) == 0, "Version changed during read");
  const auto revision = revisionOf(doc);
  require(info.kind == VersionKind::Conflict || revision == info.revision,
          "Version bytes changed outside Studio · check the JSON file");
  version.info.revision = revision;
  return version;
}

VersionInfo store(const Session& s, const std::string& title, const std::string& doc, VersionKind kind) {
  require(!doc.empty(), "Save the project or use the working document first");
  prepare(s, true);
  const auto now = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
  const auto us = static_cast<uint64_t>(now);
  const auto revision = revisionOf(doc);
  const bool named = kind == VersionKind::Named;
  auto id = (named ? "k" : "a") + hex(us) + "-" + revision;
  auto path = folder(s) / (id + (named ? " " + title : "") + std::string(extension));
  std::string error;
  if (!writeNewFileAtomic(path, doc, error)) throw std::runtime_error(error);
  return {id, title, iso(us), revision, kind, path, doc.size()};
}
}  // namespace

std::string revisionOf(std::string_view bytes) {
  uint64_t id = 14695981039346656037ULL;
  for (unsigned char ch : bytes) id = (id ^ ch) * 1099511628211ULL;
  return bytes.empty() ? "new" : hex(id);
}

std::vector<VersionInfo> listVersions(const Session& s, bool includeConflicts) {
  std::vector<VersionInfo> out;
  if (prepare(s, false)) {
    for (const auto& entry : fs::directory_iterator(folder(s))) {
      VersionInfo item;
      if (parseInfo(entry, item)) out.push_back(std::move(item));
    }
  }
  if (includeConflicts) addConflicts(s, out);
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.createdAt != b.createdAt ? a.createdAt > b.createdAt : a.id > b.id;
  });
  return out;
}

ProjectVersion readVersion(const Session& s, const std::string& id, bool includeConflicts) {
  auto items = listVersions(s, includeConflicts);
  const VersionInfo* match = nullptr;
  for (const auto& info : items) {
    if (info.id != id) continue;
    require(!match, "Duplicate version ID · check the versions folder");
    match = &info;
  }
  require(match, "Version unavailable · refresh the list");
  return load(*match);
}

json versionSummary(const VersionInfo& info) {
  return {{"id", info.id},
          {"title", info.title},
          {"created_at", info.createdAt},
          {"revision", info.revision},
          {"bytes", info.bytes},
          {"kind", info.kind == VersionKind::Named       ? "named"
                   : info.kind == VersionKind::Automatic ? "automatic"
                                                         : "conflict"}};
}

VersionInfo checkpoint(const Session& s, const std::string& title, bool workingCopy, const ProjectVersion* keep) {
  require(validTitle(title), "Use a name of 1–96 UTF-8 bytes, without /, padding or line breaks");
  require(validProjectName(s.name()), "Choose a project first");
  ProjectGuard guard(s.paths().projectDir(s.name()));
  require(guard.fd >= 0, "Project folder busy or unavailable");
  if (keep) {
    if (!workingCopy) require(!s.changedOnDisk(), "Project changed · read the latest revision before naming it");
    auto current = readVersion(s, keep->info.id, true);
    require(current.document == keep->document, "Version changed · refresh before keeping it");
    return store(s, title, keep->document, VersionKind::Named);
  }
  if (workingCopy) return store(s, title, s.toJson(), VersionKind::Named);
  require(!s.changedOnDisk(), "Project changed · read the latest revision before naming it");
  return store(s, title, s.savedDocument(), VersionKind::Named);
}

namespace detail {
void savePriorVersion(const Session& s) {
  if (s.config().previousSaves <= 0 || s.savedDocument().empty()) return;
  store(s, "Previous save", s.savedDocument(), VersionKind::Automatic);
}

void trimVersions(const Session& s) {
  if (s.config().previousSaves <= 0) return;
  int retained = 0;
  std::uintmax_t total = 0;
  for (const auto& info : listVersions(s)) {
    if (info.kind != VersionKind::Automatic) continue;
    total += info.bytes;
    if (++retained <= s.config().previousSaves && (total <= kAutoBytes || retained == 1)) continue;
    // A modified archive member is now user content. Leave it in place.
    try {
      (void)load(info);
    } catch (const std::invalid_argument&) {
      continue;
    }
    fs::remove(info.path);
  }
}
}  // namespace detail
}  // namespace ion
