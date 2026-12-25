#pragma once

#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

#include "project/paths.h"

namespace ion {
class Session;

// The open program and `ion-song` meet on a local socket, one per project
// folder. While a project is open, ion-song reads what's on screen (saved or
// not) and hands finished edits back, so nobody has to save, reload or merge
// by hand. Only this user can connect.
namespace live {

// In the program. poll() answers whatever has arrived; call it every frame.
class Host {
 public:
  // Everything the project itself doesn't know: {"screen", "track", "row"…}.
  using Describe = std::function<void(nlohmann::json&)>;
  // "play", "stop" and "show", with the request's fields. Throws to refuse.
  using Control = std::function<void(const nlohmann::json&)>;
  Host(Session& session, Describe describe, Control control);
  ~Host();
  Host(const Host&) = delete;
  Host& operator=(const Host&) = delete;
  void poll();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// In ion-song: nothing if the project isn't open in a running program.
std::optional<nlohmann::json> ask(const Paths& paths, const std::string& project, const nlohmann::json& request);
std::filesystem::path socketPath(const Paths& paths, const std::string& project);

}  // namespace live
}  // namespace ion
