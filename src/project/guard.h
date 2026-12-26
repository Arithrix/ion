#pragma once

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>

#include <filesystem>

namespace ion {
// All Studio writers lock the stable project directory inode. The project file
// is replaced atomically, so a lock on it would not cover the next writer.
struct ProjectGuard {
  int fd = -1;
  explicit ProjectGuard(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (!ec) fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    // Another save takes a few milliseconds: wait a little rather than fail.
    for (int attempt = 0; fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) < 0; ++attempt) {
      if (attempt < 25 && (errno == EWOULDBLOCK || errno == EINTR)) {
        ::usleep(10000);
        continue;
      }
      ::close(fd);
      fd = -1;
    }
  }
  ProjectGuard(const ProjectGuard&) = delete;
  ProjectGuard& operator=(const ProjectGuard&) = delete;
  ~ProjectGuard() {
    if (fd >= 0) ::close(fd);
  }
};
}  // namespace ion
