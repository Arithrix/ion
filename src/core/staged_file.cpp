#include "core/staged_file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <system_error>

namespace ion {
namespace fs = std::filesystem;
namespace {
[[noreturn]] void failed(int code, const char* action, const fs::path& file) {
  throw std::system_error(code, std::generic_category(), std::string(action) + " " + file.string());
}
bool sameFile(int fd, const char* path) noexcept {
  struct stat file{}, dest{};
  return ::fstat(fd, &file) == 0 && ::lstat(path, &dest) == 0 && file.st_dev == dest.st_dev &&
         file.st_ino == dest.st_ino;
}
}  // namespace

StagedFile::StagedFile(const fs::path& target)
    : target_(target), directory_(target.has_parent_path() ? target.parent_path() : ".") {
  if (!target.has_filename()) throw std::invalid_argument("missing output path");
  if (target.has_parent_path()) fs::create_directories(target.parent_path());
  temp_ = (target.parent_path() / ".ion.writing-XXXXXX").string();
  fd_ = ::mkostemp(temp_.data(), O_CLOEXEC);
  if (fd_ < 0) failed(errno, "cannot stage", target_);
}

StagedFile::~StagedFile() {
  if (fd_ >= 0) ::close(fd_);
  // An earlier member of a batch may need rollback. Keep the inode
  // pinned so a replacement at the same path can't be mistaken for ours.
  if (published_ && sameFile(pin_, target_.c_str())) ::unlink(target_.c_str());
  if (pin_ >= 0) ::close(pin_);
  if (!temp_.empty()) ::unlink(temp_.c_str());
}

std::size_t StagedFile::write(const void* data, std::size_t length) noexcept {
  std::size_t done = 0;
  while (!failure_ && done < length) {
    auto n = ::write(fd_, static_cast<const char*>(data) + done, length - done);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) {
      failure_ = n < 0 ? errno : EIO;
      break;
    }
    done += static_cast<std::size_t>(n);
  }
  return done;
}

bool StagedFile::seek(int offset, int origin) noexcept {
  if (failure_ || fd_ < 0) return false;
  if (::lseek(fd_, offset, origin) >= 0) return true;
  failure_ = errno;
  return false;
}

void StagedFile::finish() {
  if (fd_ < 0) throw std::logic_error("output already closed");
  if (!failure_ && ::fsync(fd_) < 0) failure_ = errno;
  if (::close(fd_) < 0 && !failure_) failure_ = errno;
  fd_ = -1;
  if (failure_) failed(failure_, "cannot finish", target_);
  complete_ = true;
}

bool StagedFile::publish(const fs::path& target) {
  if (!complete_ || !target.has_filename() || target.parent_path() != target_.parent_path())
    throw std::logic_error("invalid publication target");
  target_ = target;
  if (pin_ < 0) {
    pin_ = ::open(temp_.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC);
    if (pin_ < 0) failed(errno, "cannot publish", target_);
  }
  if (::renameat2(AT_FDCWD, temp_.c_str(), AT_FDCWD, target_.c_str(), RENAME_NOREPLACE) == 0) {
    temp_.clear();
  } else {
    // Older filesystems can lack RENAME_NOREPLACE. An exclusive hard
    // link has the same no-clobber behaviour.
    if (errno == EEXIST) return false;
    if (errno != EINVAL && errno != EOPNOTSUPP && errno != ENOSYS) failed(errno, "cannot publish", target_);
    if (::link(temp_.c_str(), target_.c_str()) < 0) {
      if (errno == EEXIST) return false;
      failed(errno, "cannot publish", target_);
    }
  }
  complete_ = false;
  published_ = true;
  return true;
}

void StagedFile::syncDirectory() const noexcept {
  // Directory fsync may be unsupported. The file itself has already
  // been synced, closed and published by the time we reach this point.
  const int dir = ::open(directory_.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
  if (dir >= 0) {
    ::fsync(dir);
    ::close(dir);
  }
}

void StagedFile::commit() noexcept {
  if (!published_) return;
  published_ = false;
  syncDirectory();
}

void StagedFile::replace() {
  if (fd_ < 0) throw std::logic_error("output already closed");
  struct stat old{};
  if (::lstat(target_.c_str(), &old) == 0 && S_ISREG(old.st_mode) && ::fchmod(fd_, old.st_mode & 0777) < 0)
    failed(errno, "cannot set permissions on", target_);
  finish();
  if (::rename(temp_.c_str(), target_.c_str()) < 0) failed(errno, "cannot replace", target_);
  temp_.clear();
  complete_ = false;
  syncDirectory();
}
}  // namespace ion
