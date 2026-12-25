#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>

#include "studio/comparison.h"
#include "studio/song.h"

namespace ion {
class WaveWriter;
class Session;
class Module;

// Isolated single-source mixdowns. Before/after the track strip, or any bus
// output, on the song's actual tempo map including swing and repeated orders.
enum class PrintTap { Post, Dry, Instrument };
enum class PrintTo { Clip, Sampler, Drum, File };
struct PrintSource {
  int scope = 0;
  PrintTap tap = PrintTap::Post;
  int from = 0, end = 0;  // [from,end) absolute song rows
  double tail = 0;
  bool preroll = false;
  bool operator==(const PrintSource&) const = default;
};
struct PrintTarget {
  PrintTo kind = PrintTo::Clip;
  int track = 0, pad = 0;
  bool layer = false, muteSource = false;
  bool operator==(const PrintTarget&) const = default;
};
struct PrintPlan {
  int64_t from = 0, frames = 0, available = 0;
  double length = 0;
  std::vector<std::string> warnings;
};
std::string printTapKey(PrintTap tap);
std::string printTargetKey(PrintTo target);
int availablePrintTrack(const Session& session, int source);
PrintPlan planPrint(const Session& session, const PrintSource& source, const PrintTarget& target,
                    std::optional<int64_t> capturedFrames = {});
ReferenceAudio makePrint(Module& module, Session& session, const PrintSource& source);
ReferenceAudio renderPrint(const std::filesystem::path& renderer, const std::string& project,
                           const std::string& document, const PrintSource& source, const std::atomic<bool>& cancel);

// Write in a private stage. Only a completed file can be published. If the
// destination edit fails, the stage drops its own new file on destruction.
class PrintFile {
 public:
  PrintFile(const std::filesystem::path& project, const PrintSource& source, const ReferenceAudio& audio,
            const std::atomic<bool>* cancel = nullptr, std::string folder = "prints");
  ~PrintFile();
  std::string publish();
  void commit() noexcept;

 private:
  std::unique_ptr<WaveWriter> writer_;
  std::filesystem::path project_;
  std::string name_, folder_;
};

nlohmann::json printEdit(const PrintPlan& plan, const PrintSource& source, const PrintTarget& target,
                         const std::string& file);
void placePrint(Session& session, const PrintSource& source, const PrintTarget& target, const std::string& file);
}  // namespace ion
