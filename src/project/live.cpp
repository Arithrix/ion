#include "project/live.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <vector>

#include "project/session.h"

namespace ion::live {
namespace fs = std::filesystem;
using json = nlohmann::json;
namespace {
constexpr std::size_t kLimit = 512u << 20;
constexpr auto kPatience = std::chrono::seconds(10);

uint64_t hash(const std::string& text) {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : text) h = (h ^ c) * 1099511628211ull;
  return h;
}
bool address(const fs::path& path, sockaddr_un& out) {
  const auto text = path.string();
  if (text.size() >= sizeof out.sun_path) return false;
  out = {};
  out.sun_family = AF_UNIX;
  std::memcpy(out.sun_path, text.c_str(), text.size() + 1);
  return true;
}
// Another process of this user, not merely someone who found the socket.
bool sameUser(int fd) {
  ucred who{};
  socklen_t size = sizeof who;
  return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &size) == 0 && who.uid == ::getuid();
}
int open(int flags) { return ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | flags, 0); }
}  // namespace

fs::path socketPath(const Paths& paths, const std::string& project) {
  char name[32];
  std::snprintf(name, sizeof name, "ion-%016llx.sock",
                static_cast<unsigned long long>(hash(paths.projectDir(project).lexically_normal().string())));
  // Long folder names don't fit in a socket address.
  auto path = paths.dataDir / "live" / name;
  sockaddr_un unused;
  if (!address(path, unused)) path = fs::path("/tmp") / ("ion-" + std::to_string(::getuid())) / name;
  return path;
}

struct Host::Impl {
  Session& session;
  Describe describe;
  Control control;
  int listener = -1;
  std::string project;
  fs::path path;
  struct Client {
    int fd;
    std::string in, out;
    std::size_t sent = 0;
    bool complete = false;
    std::chrono::steady_clock::time_point since;
  };
  std::deque<Client> clients;
  // What was handed out lately: the starting points of edits still to come.
  std::deque<std::string> served;

  void close() {
    for (auto& c : clients) ::close(c.fd);
    clients.clear();
    if (listener >= 0) {
      ::close(listener);
      ::unlink(path.c_str());
    }
    listener = -1;
  }
  void listen() {
    close();
    served.clear();
    project = session.name();
    if (project.empty()) return;
    path = socketPath(session.paths(), project);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    ::chmod(path.parent_path().c_str(), 0700);
    struct stat folder{};
    if (::lstat(path.parent_path().c_str(), &folder) != 0 || !S_ISDIR(folder.st_mode) || folder.st_uid != ::getuid()) return;
    sockaddr_un at;
    if (!address(path, at)) return;
    const int probe = open(0);
    const bool taken = probe >= 0 && ::connect(probe, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0;
    if (probe >= 0) ::close(probe);
    if (taken) return;  // the same project is open in another window: that one answers
    ::unlink(path.c_str());
    const int fd = open(SOCK_NONBLOCK);
    if (fd < 0) return;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&at), sizeof at) < 0 || ::listen(fd, 8) < 0) {
      ::close(fd);
      return;
    }
    ::chmod(path.c_str(), 0600);
    listener = fd;
  }

  json answer(const json& request) {
    const auto command = request.at("cmd").get<std::string>();
    json out = {{"ok", true}, {"project", session.name()}};
    if (command == "state") {
      const auto& text = session.liveDocument();
      std::erase(served, text);
      served.push_back(text);
      while (served.size() > 8) served.pop_front();
      out["document"] = text;
    } else if (command == "apply") {
      const auto revision = request.at("revision").get<std::string>();
      const auto base = std::find_if(served.begin(), served.end(),
                                     [&](const auto& text) { return revisionOf(text) == revision; });
      if (base == served.end()) throw std::invalid_argument("Read the project again before editing it");
      const bool clean = !session.dirty();
      std::string error;
      if (!session.adopt(*base, request.at("document").get<std::string>(), request.value("label", std::string("agent edit")), error))
        throw std::invalid_argument(error);
      // Unsaved work of the player's own stays theirs to save.
      if (clean && !session.save(error)) out["save_error"] = error;
      const auto& text = session.liveDocument();
      served.push_back(text);
      out["document"] = text;
      control({{"cmd", "adopted"}, {"label", request.value("label", std::string("agent edit"))}});
    } else
      control(request);
    out["unsaved"] = session.dirty();
    describe(out);
    return out;
  }

  void poll() {
    if (session.name() != project) listen();
    if (listener < 0) return;
    for (int fd; (fd = ::accept4(listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0;) {
      if (!sameUser(fd) || clients.size() >= 8)
        ::close(fd);
      else
        clients.push_back({fd, {}, {}, 0, false, std::chrono::steady_clock::now()});
    }
    for (auto& c : clients) serve(c);
    std::erase_if(clients, [](const Client& c) { return c.fd < 0; });
  }
  void serve(Client& c) {
    auto finish = [&] {
      ::close(c.fd);
      c.fd = -1;
    };
    if (std::chrono::steady_clock::now() - c.since > kPatience) return finish();
    while (!c.complete) {
      char block[65536];
      const auto n = ::recv(c.fd, block, sizeof block, 0);
      if (n < 0 && errno == EINTR) continue;
      if (n < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) finish();
        return;
      }
      if (n > 0) {
        c.in.append(block, static_cast<std::size_t>(n));
        if (c.in.size() > kLimit) return finish();
        continue;
      }
      c.complete = true;
      try {
        c.out = answer(json::parse(c.in)).dump(-1, ' ', false, json::error_handler_t::replace);
      } catch (const std::exception& e) {
        c.out = json{{"ok", false}, {"error", e.what()}}.dump(-1, ' ', false, json::error_handler_t::replace);
      }
      c.in.clear();
    }
    while (c.sent < c.out.size()) {
      const auto n = ::send(c.fd, c.out.data() + c.sent, c.out.size() - c.sent, MSG_NOSIGNAL);
      if (n < 0 && errno == EINTR) continue;
      if (n < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) finish();
        return;
      }
      c.sent += static_cast<std::size_t>(n);
    }
    finish();
  }
};

Host::Host(Session& session, Describe describe, Control control)
    : impl_(new Impl{session, std::move(describe), std::move(control), -1, {}, {}, {}, {}}) {}
Host::~Host() { impl_->close(); }
void Host::poll() { impl_->poll(); }

std::optional<json> ask(const Paths& paths, const std::string& project, const json& request) {
  // ION_LIVE=0: work on the saved files, whatever is open.
  if (const char* live = std::getenv("ION_LIVE"); live && std::string_view(live) == "0") return std::nullopt;
  sockaddr_un at;
  if (!address(socketPath(paths, project), at)) return std::nullopt;
  const int fd = open(0);
  if (fd < 0) return std::nullopt;
  struct Close {
    int fd;
    ~Close() { ::close(fd); }
  } guard{fd};
  if (::connect(fd, reinterpret_cast<sockaddr*>(&at), sizeof at) < 0 || !sameUser(fd)) return std::nullopt;
  timeval wait{std::chrono::seconds(kPatience).count(), 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
  const auto text = request.dump();
  for (std::size_t sent = 0; sent < text.size();) {
    const auto n = ::send(fd, text.data() + sent, text.size() - sent, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) throw std::runtime_error("The open program stopped answering");
    sent += static_cast<std::size_t>(n);
  }
  ::shutdown(fd, SHUT_WR);
  std::string reply;
  char block[65536];
  for (;;) {
    const auto n = ::recv(fd, block, sizeof block, 0);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) throw std::runtime_error("The open program isn't answering. Is it stopped or busy?");
    if (n == 0) break;
    reply.append(block, static_cast<std::size_t>(n));
    if (reply.size() > kLimit) throw std::runtime_error("The open program sent too much");
  }
  auto out = json::parse(reply, nullptr, false);
  if (!out.is_object()) throw std::runtime_error("The open program closed before answering");
  if (!out.value("ok", false)) throw std::runtime_error(out.value("error", std::string("The open program refused")));
  return out;
}

}  // namespace ion::live
