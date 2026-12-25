#include "project/proposal.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <ctime>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "project/changes.h"
#include "project/document.h"
#include "project/guard.h"
#include "project/session.h"

namespace ion {
namespace fs = std::filesystem;
using nlohmann::json;
namespace {
constexpr std::size_t headerLimit = 4096;
constexpr std::size_t bodyLimit = 3ull * 256 * 1024 * 1024 + 3;
constexpr std::string_view extension = ".ionproposal";

void check(bool ok, const std::string& error) {
  if (!ok) throw std::invalid_argument(error);
}

bool token(const std::string& id) {
  return id.size() == 16 && id.find_first_not_of("0123456789abcdef") == std::string::npos;
}
bool label(const std::string& text, std::size_t limit) {
  return text.size() <= limit &&
         std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
void validate(const ProposalInfo& info) {
  check(validProjectName(info.project), "Invalid proposal project");
  check(label(info.title, 96) && info.title.find_first_not_of(' ') != std::string::npos,
        "Use a title with 1..96 bytes on one line");
  check(label(info.message, 512), "Use a message with at most 512 bytes on one line");
  check(token(info.revision), "A proposal needs a saved base revision");
  check(label(info.createdAt, 32), "Invalid proposal date");
}

// Like a project revision this is an opaque change token, never a security
// credential. Compare actual contents on retry and again on acceptance.
std::string packetId(const Proposal& p) {
  const auto& info = p.info;
  const auto metadata = json::array({1, info.project, info.revision, info.title, info.message}).dump();
  uint64_t key = 14695981039346656037ULL;
  for (const auto* bytes : {&metadata, &p.body})
    for (unsigned char c : *bytes) key = (key ^ c) * 1099511628211ULL;
  char id[17]{};
  std::snprintf(id, sizeof id, "%016llx", static_cast<unsigned long long>(key));
  return id;
}

std::string encodeInfo(const ProposalInfo& info) {
  return json{{"version", 1},
              {"project", info.project},
              {"id", info.id},
              {"base_revision", info.revision},
              {"title", info.title},
              {"message", info.message},
              {"created_at", info.createdAt}}
      .dump();
}
ProposalInfo decodeInfo(const Session& s, std::string_view line, const std::string& id, bool archived) {
  auto data = parseDocument(line);
  check(data.is_object() && data.size() == 7 && data.at("version") == 1 && data.at("id") == id &&
            data.at("project") == s.name(),
        "Invalid proposal header");
  ProposalInfo info;
  info.id = id;
  info.archived = archived;
  info.project = s.name();
  info.title = data.at("title").get<std::string>();
  info.message = data.at("message").get<std::string>();
  info.revision = data.at("base_revision").get<std::string>();
  info.createdAt = data.at("created_at").get<std::string>();
  validate(info);
  check(encodeInfo(info) == line, "Invalid proposal header");
  return info;
}

struct File {
  int fd;
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  explicit File(int f) : fd(f) {}
  ~File() {
    if (fd >= 0) ::close(fd);
  }
};
bool directory(const fs::path& path, bool create) {
  std::error_code ec;
  if (create) fs::create_directory(path, ec);
  auto status = fs::symlink_status(path, ec);
  if (!create && status.type() == fs::file_type::not_found) return false;
  check(!ec && fs::is_directory(status), "Proposal directory unavailable");
  return true;
}
bool prepare(const Session& s, bool archived, bool create = false) {
  check(validProjectName(s.name()), "Open a project first");
  return directory(proposalDirectory(s), create) && (!archived || directory(proposalDirectory(s, true), create));
}
fs::path packetPath(const Session& s, const std::string& id, bool archived) {
  check(token(id), "Invalid proposal ID");
  return proposalDirectory(s, archived) / (id + std::string(extension));
}
bool exists(const Session& s, const std::string& id, bool archived) {
  if (!prepare(s, archived)) return false;
  const auto path = packetPath(s, id, archived);
  std::error_code ec;
  auto status = fs::symlink_status(path, ec);
  if (status.type() == fs::file_type::not_found) return false;
  check(!ec && fs::is_regular_file(status), "Invalid proposal file");
  return true;
}

void readAll(int fd, char* out, std::size_t count) {
  while (count) {
    const auto got = ::read(fd, out, count);
    if (got < 0 && errno == EINTR) continue;
    check(got > 0, "Could not read proposal");
    out += got;
    count -= static_cast<std::size_t>(got);
  }
}
Proposal load(const Session& s, const std::string& id, bool archived, bool headerOnly = false) {
  const auto path = packetPath(s, id, archived);
  File file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
  struct stat stats{};
  check(file.fd >= 0 && ::fstat(file.fd, &stats) == 0 && S_ISREG(stats.st_mode) && stats.st_size > 0 &&
            static_cast<std::size_t>(stats.st_size) <= bodyLimit + headerLimit,
        "Cannot read proposal file");
  std::array<char, headerLimit> buf;
  auto size = static_cast<std::size_t>(stats.st_size);
  auto initial = std::min(size, buf.size());
  readAll(file.fd, buf.data(), initial);
  auto first = std::string_view(buf.data(), initial);
  auto end = first.find('\n');
  check(end != std::string_view::npos, "Invalid proposal header");
  Proposal p;
  p.info = decodeInfo(s, first.substr(0, end), id, archived);
  if (headerOnly) return p;
  p.body.resize(size - end - 1);
  first.substr(end + 1).copy(p.body.data(), initial - end - 1);
  readAll(file.fd, p.body.data() + initial - end - 1, size - initial);
  check(!p.body.empty() && p.body.size() <= bodyLimit && p.body.back() == '\n' &&
            std::count(p.body.begin(), p.body.end(), '\n') == 3 && packetId(p) == id,
        "Incomplete or modified proposal");
  return p;
}

void syncParent(const fs::path& path) {
  File parent(::open(path.parent_path().c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
  if (parent.fd >= 0) ::fsync(parent.fd);
}
void publish(const Session& s, const Proposal& p) {
  prepare(s, false, true);
  auto path = packetPath(s, p.info.id, false);
  auto prefix = encodeInfo(p.info) + "\n";
  struct Temp {
    std::string path;
    ~Temp() {
      if (!path.empty()) ::unlink(path.c_str());
    }
  } temp{(path.parent_path() / ".pending-XXXXXX").string()};
  File file(::mkostemp(temp.path.data(), O_CLOEXEC));
  if (file.fd < 0) {
    temp.path.clear();
    throw std::runtime_error("Cannot stage proposal");
  }
  for (auto data : {std::string_view(prefix), std::string_view(p.body)}) {
    while (!data.empty()) {
      const auto wrote = ::write(file.fd, data.data(), data.size());
      if (wrote < 0 && errno == EINTR) continue;
      check(wrote > 0, "Cannot write proposal");
      data.remove_prefix(static_cast<std::size_t>(wrote));
    }
  }
  check(::fsync(file.fd) == 0, "Cannot flush proposal");
  check(::link(temp.path.c_str(), path.c_str()) == 0, "Cannot publish proposal");
  syncParent(path);
}

std::string_view record(const std::string& bytes, int row) {
  auto data = std::string_view(bytes);
  while (row--) {
    auto next = data.find('\n');
    if (next == std::string_view::npos) return {};
    data.remove_prefix(next + 1);
  }
  return data.substr(0, data.find('\n'));
}
}  // namespace

std::string_view Proposal::edit() const {
  return record(body, 0);
}
std::string_view Proposal::base() const {
  return record(body, 1);
}
std::string_view Proposal::proposed() const {
  return record(body, 2);
}

fs::path proposalDirectory(const Session& s, bool archived) {
  auto path = s.paths().projectDir(s.name()) / "proposals";
  return archived ? path / "archive" : path;
}

std::vector<ProposalInfo> listProposals(const Session& s, bool archived) {
  std::vector<ProposalInfo> results;
  if (!prepare(s, archived)) return results;
  for (const auto& entry : fs::directory_iterator(proposalDirectory(s, archived))) {
    if (entry.path().extension() != extension) continue;
    auto id = entry.path().stem().string();
    if (!token(id)) continue;
    try {
      results.push_back(load(s, id, archived, true).info);
    } catch (const std::exception& e) {
      ProposalInfo info;
      info.id = id;
      info.project = s.name();
      info.archived = archived;
      info.title = "Unreadable proposal";
      info.error = e.what();
      results.push_back(std::move(info));
    }
  }
  std::sort(results.begin(), results.end(),
            [](const auto& a, const auto& b) { return std::tie(a.createdAt, a.id) > std::tie(b.createdAt, b.id); });
  return results;
}
Proposal readProposal(const Session& s, const std::string& id) {
  check(token(id), "Invalid proposal ID");
  bool archived = !exists(s, id, false);
  check(!archived || exists(s, id, true), "Proposal not found");
  return load(s, id, archived);
}

json proposalSummary(const ProposalInfo& info) {
  auto data = parseDocument(encodeInfo(info));
  data["archived"] = info.archived;
  if (!info.error.empty()) data["error"] = info.error;
  return data;
}

ProposalSubmission submitProposal(const Session& s, const json& before, const json& request, const std::string& title,
                                  const std::string& message, bool dryRun) {
  Proposal p;
  p.info.project = s.name();
  p.info.title = title;
  p.info.message = message;
  p.info.revision = s.revision();
  std::time_t now = std::time(nullptr);
  std::tm utc{};
  char date[32]{};
  ::gmtime_r(&now, &utc);
  std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%SZ", &utc);
  p.info.createdAt = date;
  validate(p.info);
  check(request.is_object(), "A proposal requires an edit object");
  check(!request.contains("revision") || request["revision"] == p.info.revision, "Proposal base revision changed");
  auto clean = [](json data) {
    data.erase("saved_at");
    data.erase("saved_by");
    return data;
  };
  auto base = clean(before);
  const auto result = clean(parseDocument(s.toJson()));
  check(base != result, "Proposal does not change the project");
  p.body = request.dump();
  p.body += '\n';
  p.body += base.dump();
  p.body += '\n';
  p.body += result.dump();
  p.body += '\n';
  check(p.body.size() <= bodyLimit, "Proposal is too large");
  p.info.id = packetId(p);
  if (dryRun) return {p.info, false};
  ProjectGuard guard(s.paths().projectDir(s.name()));
  check(guard.fd >= 0, "Project folder busy or unavailable");
  check(!s.changedOnDisk(), "Project changed while preparing proposal");
  if (exists(s, p.info.id, false) || exists(s, p.info.id, true)) {
    auto existing = readProposal(s, p.info.id);
    p.info.createdAt = existing.info.createdAt;
    check(encodeInfo(p.info) == encodeInfo(existing.info) && p.body == existing.body, "Proposal ID already in use");
    return {existing.info, false};
  }
  publish(s, p);
  return {p.info, true};
}
namespace detail {
void checkProposalLocked(const Session& s, const Proposal& p) {
  auto now = readProposal(s, p.info.id);
  check(encodeInfo(now.info) == encodeInfo(p.info) && now.info.archived == p.info.archived && now.body == p.body,
        "Proposal changed since review");
}
void moveProposalLocked(const Session& s, const std::string& id, bool archive) {
  check(token(id), "Invalid proposal ID");
  check(exists(s, id, !archive), "Proposal moved or missing");
  auto from = packetPath(s, id, !archive);
  prepare(s, archive, true);
  auto to = packetPath(s, id, archive);
  check(::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0, "Cannot move proposal");
  syncParent(from);
  syncParent(to);
}
}  // namespace detail

void archiveProposal(const Session& s, const std::string& id, bool archive) {
  check(validProjectName(s.name()) && token(id), "Invalid project or proposal ID");
  ProjectGuard guard(s.paths().projectDir(s.name()));
  check(guard.fd >= 0, "Project folder busy or unavailable");
  detail::moveProposalLocked(s, id, archive);
}
}  // namespace ion
