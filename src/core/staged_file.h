#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

namespace ion {

// Control thread only. A private temporary in the destination directory
// stays invisible to project/media readers until the entire write succeeds.
// Newly published files stay reversible until their entire set commits.
class StagedFile {
 public:
  explicit StagedFile(const std::filesystem::path& target);
  StagedFile(const StagedFile&) = delete;
  StagedFile& operator=(const StagedFile&) = delete;
  ~StagedFile();

  std::size_t write(const void* data, std::size_t length) noexcept;
  // Reposition a staged writer to finalize a variable-length audio header.
  bool seek(int offset, int origin) noexcept;
  void finish();
  // A taken name returns false. The staged data can be tried under a
  // different name in the same directory. All other failures throw.
  bool publish(const std::filesystem::path& target);
  void commit() noexcept;
  // Intentional replacement of an existing config, autosave or document.
  void replace();

 private:
  void syncDirectory() const noexcept;
  std::filesystem::path target_, directory_;
  std::string temp_;
  int fd_ = -1, pin_ = -1, failure_ = 0;
  bool complete_ = false, published_ = false;
};
}  // namespace ion
