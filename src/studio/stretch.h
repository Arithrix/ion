#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "studio/timeline.h"

namespace ion {
class Session;

struct StretchSettings {
  double rows = 0;       // 0 uses the current visible clip length
  double pitch = 0;      // semitones, independent of the output length
  bool visible = false;  // use existing rate, direction and trims as input
  bool fine = true;
  bool formants = false;
  bool operator==(const StretchSettings&) const = default;
};

struct StretchPlan {
  StretchSettings settings;
  Clip before, after;
  AudioRegion region;
  int order = 0, index = 0;
  std::string pattern;
  int64_t inputFrames = 0, outputFrames = 0;
  double ratio() const { return static_cast<double>(outputFrames) / static_cast<double>(inputFrames); }
};

struct StretchProgress {
  std::atomic<bool> cancel{false};
  std::atomic<float> done{0};
};

struct StretchAudio {
  std::shared_ptr<const Sample> sample;
  int engine = 0;
  int64_t rendered = 0;
};

bool canStretch();
StretchSettings initialStretch(const Clip& clip, int patternRows);
StretchPlan planStretch(const Session& s, int order, int index, StretchSettings settings);
StretchAudio stretchAudio(const StretchPlan& plan, StretchProgress& progress);

// A private temporary file is only linked to its public name on acceptance.
// Discarding the preview, cancelling or abandoning a job leaves no media.
class StretchFile {
 public:
  explicit StretchFile(const std::filesystem::path& directory, const Sample& sample);
  ~StretchFile();
  StretchFile(const StretchFile&) = delete;
  StretchFile& operator=(const StretchFile&) = delete;
  const std::string& name() const { return name_; }
  void publish();

 private:
  std::filesystem::path temp_, final_;
  std::string name_;
};
void applyStretch(Session& session, const StretchPlan& plan, StretchFile& file);

// Makes the copies Stretch clips play, on a few threads of its own. Finished
// ones are kept in `cache`, named by what went into them, for the next time a
// song is opened or rendered: up to 1 GB, the least recently used going first.
class Stretcher {
 public:
  struct Result {
    std::string name;
    std::shared_ptr<const Sample> sample;  // null on error
    std::string error;
  };
  explicit Stretcher(std::filesystem::path cache = {}) : cache_(std::move(cache)) {}
  ~Stretcher();
  Stretcher(const Stretcher&) = delete;
  Stretcher& operator=(const Stretcher&) = delete;
  // Setting `progress->cancel` drops it; nothing is reported then.
  void request(const StretchCopy& copy, std::shared_ptr<const Sample> source, std::shared_ptr<StretchProgress> progress);
  std::vector<Result> poll();

 private:
  struct Job {
    StretchCopy copy;
    std::shared_ptr<const Sample> source;
    std::shared_ptr<StretchProgress> progress;
  };
  void run();
  std::filesystem::path cache_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Job> jobs_;
  std::vector<std::shared_ptr<StretchProgress>> running_;
  std::vector<Result> done_;
  std::vector<std::thread> threads_;
  bool stop_ = false;
};
}  // namespace ion
