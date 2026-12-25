#include "studio/reference.h"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <thread>

#include "library/sample_loader.h"
#include "project/document.h"
#include "project/session.h"
#include "studio/bounce.h"
#include "studio/polyphony.h"
#include "studio/print.h"

namespace ion {
using nlohmann::json;
namespace {
constexpr int maxSeconds = 30;
constexpr int maxFrames = maxSeconds * kSampleRate;
constexpr std::size_t maxHeader = 32768, maxInput = 256ull * 1024 * 1024;
void check(bool valid, const std::string& why) {
  if (!valid) throw std::runtime_error(why);
}
void validate(ListenRange range) {
  check(range.from >= 0 && range.from <= kMaxSongRows && range.bars >= 1 && range.bars <= 16 &&
            range.draftTrack >= -1 && range.draftTrack < kTrackCount && range.order >= 0 && range.order < kMaxOrders,
        "Invalid listening range");
}

struct Buffer {
  int fd = ::memfd_create("ion-review", MFD_CLOEXEC);
  Buffer() {
    if (fd >= 0 && fd <= STDERR_FILENO) {
      int high = ::fcntl(fd, F_DUPFD_CLOEXEC, 3);
      ::close(fd);
      fd = high;
    }
    check(fd >= 0, "Cannot allocate comparison buffer");
  }
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
  ~Buffer() { ::close(fd); }
};
void writeData(int fd, const void* data, std::size_t count) {
  auto* from = static_cast<const char*>(data);
  while (count) {
    auto n = ::write(fd, from, count);
    if (n < 0 && errno == EINTR) continue;
    check(n > 0, "Could not fill comparison buffer");
    count -= static_cast<std::size_t>(n);
    from += n;
  }
}
void readData(int fd, void* data, std::size_t count, off_t offset = 0) {
  auto* to = static_cast<char*>(data);
  while (count) {
    auto n = ::pread(fd, to, count, offset);
    if (n < 0 && errno == EINTR) continue;
    check(n > 0, "Incomplete comparison buffer");
    count -= static_cast<std::size_t>(n);
    to += n;
    offset += n;
  }
}
std::size_t sizeOf(int fd) {
  struct stat stats{};
  check(::fstat(fd, &stats) == 0 && S_ISREG(stats.st_mode) && ::fcntl(fd, F_GET_SEALS) >= 0 && stats.st_size >= 0,
        "Expected an internal Studio comparison buffer");
  return static_cast<std::size_t>(stats.st_size);
}
int run(const std::vector<std::string>& command, int input, int output, const std::atomic<bool>& cancel, int timeout) {
  std::vector<char*> argv;
  for (const auto& arg : command) argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  posix_spawn_file_actions_t files;
  check(::posix_spawn_file_actions_init(&files) == 0, "Cannot prepare preview process");
  int result = ::posix_spawn_file_actions_adddup2(&files, input, STDIN_FILENO);
  if (!result) result = ::posix_spawn_file_actions_adddup2(&files, output, STDOUT_FILENO);
  if (!result) result = ::posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  pid_t pid = 0;
  if (!result) result = ::posix_spawn(&pid, argv[0], &files, nullptr, argv.data(), environ);
  ::posix_spawn_file_actions_destroy(&files);
  if (result) throw std::runtime_error("Cannot launch ion-song · " + std::string(std::strerror(result)));
  auto end = std::chrono::steady_clock::now() + std::chrono::seconds(timeout);
  int status = 0;
  for (;;) {
    auto done = ::waitpid(pid, &status, WNOHANG);
    if (done == pid) break;
    if (done < 0 && errno != EINTR) throw std::runtime_error("Cannot read preview process status");
    if (cancel.load() || std::chrono::steady_clock::now() > end) {
      ::kill(pid, SIGKILL);
      while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
      }
      throw std::runtime_error(cancel.load() ? "Render cancelled" : "Render timed out");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
ReferenceAudio launch(const std::vector<std::string>& command, const std::string& document,
                      const std::atomic<bool>& cancel, bool printing = false) {
  const auto frameLimit =
      printing ? static_cast<size_t>(SampleLoader::kMaxSeconds * kSampleRate) : static_cast<size_t>(maxFrames);
  check(!cancel.load(), "Comparison cancelled");
  check(!document.empty() && document.size() <= maxInput, "Preview document exceeds 256 MiB");
  Buffer input, output;
  writeData(input.fd, document.data(), document.size());
  auto status = run(command, input.fd, output.fd, cancel, printing ? 1800 : 90);
  check(!cancel.load(), "Comparison cancelled");
  auto length = sizeOf(output.fd);
  check(length && length <= maxHeader + frameLimit * 2 * sizeof(float), "Preview renderer returned no usable data");
  std::string head(std::min(length, maxHeader), '\0');
  readData(output.fd, head.data(), head.size());
  auto split = head.find('\n');
  check(split != std::string::npos, "Missing comparison header");
  auto data = parseDocument(std::string_view(head).substr(0, split));
  if (data.contains("error")) throw std::runtime_error(data.at("error").get<std::string>());
  check(!status, "Preview renderer failed");
  ReferenceAudio ref;
  auto samples = data.at("frames").get<std::size_t>();
  check(samples <= frameLimit && length == split + 1 + 2 * samples * sizeof(float), "Incomplete comparison audio");
  ref.from = data.at("from").get<int>();
  ref.end = data.at("end").get<int>();
  ref.loudness = data.at("loudness").get<float>();
  ref.peak = data.at("peak").get<float>();
  ref.warning = data.at("warning").get<std::string>();
  ref.stereo.resize(samples * 2);
  readData(output.fd, ref.stereo.data(), ref.stereo.size() * sizeof(float), static_cast<off_t>(split + 1));
  return ref;
}
}  // namespace

ReferenceAudio makeReference(Module& module, Session& session, ListenRange range) {
  validate(range);
  ReferenceAudio audio;
  bool draft = range.draftTrack >= 0;
  if (draft) {
    const auto& source = session.song();
    if (source.harmony.draft.empty()) {
      audio.warning = "Empty chord draft";
      return audio;
    }
    auto track = range.draftTrack;
    int order = std::min(range.order, static_cast<int>(source.order.size()) - 1);
    auto next = previewDraft(source, order, track);
    if (session.track(track).engine == EngineType::None) {
      session.setEngine(track, EngineType::Plaits);
      fitVoices(session, track, 8);
      audio.warning = "Using Plaits on the empty strip";
    }
    check(session.track(track).engine != EngineType::Drum, "Select a pitched strip for a draft comparison");
    std::string error;
    if (!session.setSong(std::move(next), "Draft audition", error)) throw std::runtime_error(error);
  }
  const auto& song = session.song();
  if (range.from >= song.totalRows()) {
    audio.warning = "Past the end";
    return audio;
  }
  int end = std::min(range.from + range.bars * song.rowsPerBeat * song.beatsPerBar, song.totalRows());
  // Round down to whole rows to keep the loop aligned and the buffer bounded.
  check(session.waitForSamples(60000), "Media load timeout");
  {
    auto time = session.timeline(song);
    auto limit = time->frameAt(range.from) + maxFrames;
    if (time->frameAt(end) > limit) end = std::clamp(time->rowIndex(limit), range.from + 1, end);
  }
  BounceOptions opts;
  opts.analyze = true;
  opts.bits = 32;
  opts.from = range.from;
  opts.end = end;
  opts.tail = 0;
  auto level = bounce(module, session, opts, &audio.stereo);
  audio.loudness = level.integrated;
  audio.peak = level.truePeak;
  audio.from = level.from;
  audio.end = level.end;
  if (!level.warnings.empty()) audio.warning = level.warnings.front();
  return audio;
}

int listenWorker(const std::string& project, const std::string& options) {
  if (::fcntl(STDOUT_FILENO, F_GET_SEALS) < 0 || ::fcntl(STDIN_FILENO, F_GET_SEALS) < 0) return 2;
  try {
    check(validProjectName(project), "Invalid preview project");
    check(sizeOf(STDOUT_FILENO) == 0, "Expected an empty output buffer");
    auto count = sizeOf(STDIN_FILENO);
    check(count > 0 && count <= maxInput, "Invalid project size for comparison");
    std::string text(count, '\0');
    readData(STDIN_FILENO, text.data(), count);
    auto args = parseDocument(options);
    Config config;
    auto module = std::make_unique<Module>();
    Session s(*module, Paths::defaults(), config);
    s.setBackground(true);
    s.newProject(project);
    std::string error;
    if (!s.fromJson(text, error)) throw std::runtime_error(error);
    ReferenceAudio ref;
    if (args.contains("print")) {
      const auto tap = args.at("print").get<int>();
      check(tap >= 0 && tap <= static_cast<int>(PrintTap::Instrument), "Invalid print tap");
      PrintSource source{args.at("scope").get<int>(), static_cast<PrintTap>(tap),    args.at("from").get<int>(),
                         args.at("end").get<int>(),   args.at("tail").get<double>(), args.at("preroll").get<bool>()};
      ref = makePrint(*module, s, source);
    } else {
      ListenRange range{args.at("from").get<int>(), args.at("bars").get<int>(), args.at("track").get<int>(),
                        args.at("order").get<int>()};
      ref = makeReference(*module, s, range);
    }
    auto head = json{{"frames", ref.frames()}, {"loudness", ref.loudness}, {"peak", ref.peak},
                     {"warning", ref.warning}, {"from", ref.from},         {"end", ref.end}}
                    .dump(-1, ' ', false, json::error_handler_t::replace) +
                "\n";
    check(head.size() <= maxHeader, "Comparison header too large");
    writeData(STDOUT_FILENO, head.data(), head.size());
    writeData(STDOUT_FILENO, ref.stereo.data(), ref.stereo.size() * sizeof(float));
    return 0;
  } catch (const std::exception& e) {
    auto head = json{{"error", e.what()}}.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
    writeData(STDOUT_FILENO, head.data(), head.size());
    return 1;
  }
}

ReferenceAudio renderPrint(const std::filesystem::path& renderer, const std::string& project,
                           const std::string& document, const PrintSource& source, const std::atomic<bool>& cancel) {
  const json args = {{"print", static_cast<int>(source.tap)},
                     {"scope", source.scope},
                     {"from", source.from},
                     {"end", source.end},
                     {"tail", source.tail},
                     {"preroll", source.preroll}};
  return launch({renderer.string(), "--comparison-worker", project, args.dump()}, document, cancel, true);
}

ReferenceAudio renderReference(const std::filesystem::path& renderer, const std::string& project,
                               const std::string& document, ListenRange range, const std::atomic<bool>& cancel) {
  validate(range);
  auto args = json{{"from", range.from}, {"bars", range.bars}, {"track", range.draftTrack}, {"order", range.order}};
  return launch({renderer.string(), "--comparison-worker", project, args.dump()}, document, cancel);
}

std::shared_ptr<const Comparison> renderComparison(const std::filesystem::path& renderer, const std::string& project,
                                                   const std::string& before, const std::string& after,
                                                   ListenRange range, const std::atomic<bool>& cancel) {
  auto result = std::make_shared<Comparison>();
  result->side[0] = renderReference(renderer, project, before, range, cancel);
  result->side[1] = renderReference(renderer, project, after, range, cancel);
  check(result->frames() > 0, range.draftTrack < 0 ? "No rows here · start at row 0" : "No chord draft to compare");
  return result;
}
}  // namespace ion
