#include "studio/stretch.h"

#include <dlfcn.h>
#include <dr_wav.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "library/sample_loader.h"
#include "project/session.h"
#include "studio/clip_edit.h"

struct RubberBandState_;

namespace ion {
namespace {
namespace fs = std::filesystem;
void require(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error(message);
}

// The public offline C interface of Rubber Band, ABI 2. Resolve the subset
// used here at runtime so a Studio build also runs without the optional DSP.
struct RubberBand {
  using Handle = ::RubberBandState_;
  using State = Handle*;
  using Feed = void (*)(State, const float* const*, unsigned, int);
  using SetLength = void (*)(State, unsigned);
  using Count = int (*)(State);
  void* lib = dlopen("librubberband.so.2", RTLD_NOW | RTLD_LOCAL);
  template <class T>
  T symbol(const char* name) const {
    return lib ? reinterpret_cast<T>(dlsym(lib, name)) : nullptr;
  }
  State (*create)(unsigned, unsigned, int, double, double) = symbol<decltype(create)>("rubberband_new");
  void (*destroy)(State) = symbol<decltype(destroy)>("rubberband_delete");
  Count version = symbol<Count>("rubberband_get_engine_version");
  SetLength duration = symbol<SetLength>("rubberband_set_expected_input_duration");
  SetLength block = symbol<SetLength>("rubberband_set_max_process_size");
  Feed study = symbol<Feed>("rubberband_study");
  Feed process = symbol<Feed>("rubberband_process");
  Count available = symbol<Count>("rubberband_available");
  unsigned (*retrieve)(State, float* const*, unsigned) = symbol<decltype(retrieve)>("rubberband_retrieve");

  bool ready() const { return create && destroy && duration && block && study && process && available && retrieve; }
  ~RubberBand() {
    if (lib) dlclose(lib);
  }
};
const RubberBand& library() {
  static const RubberBand rb;
  return rb;
}
constexpr unsigned blockSize = 2048;
constexpr int threadNever = 0x00010000;
constexpr int preserveFormants = 0x01000000;
constexpr int linkedChannels = 0x10000000;
constexpr int finerEngine = 0x20000000;
constexpr int64_t maxFrames = 300LL * kSampleRate;
using Buffer = std::array<std::array<float, blockSize>, 2>;

void checkCancel(const StretchProgress& progress) {
  if (progress.cancel.load(std::memory_order_relaxed)) throw std::runtime_error("Stretch cancelled");
}

// Use a short scratch block for visible clips. The original input can wrap,
// be filtered and reversed. Clip gain and edge fades stay editable afterwards.
void inputBlock(const StretchPlan& plan, int64_t start, unsigned frames, Buffer& buffer, const float** input) {
  const auto& a = plan.region;
  if (plan.settings.visible) {
    for (auto& ch : buffer) std::fill_n(ch.data(), frames, 0.f);
    a.add(buffer[0].data(), buffer[1].data(), a.start + start, static_cast<int>(frames));
    input[0] = buffer[0].data();
    input[1] = buffer[1].data();
  } else {
    for (int ch = 0; ch < a.sample->channels; ++ch) input[ch] = a.sample->channel(ch) + a.first + start;
  }
}

size_t writeBytes(void* data, const void* bytes, size_t length) noexcept {
  const int fd = *static_cast<int*>(data);
  size_t done = 0;
  while (done < length) {
    const auto n = ::write(fd, static_cast<const char*>(bytes) + done, length - done);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    done += static_cast<size_t>(n);
  }
  return done;
}

void writeAudio(int fd, const Sample& s) {
  drwav_data_format format{drwav_container_riff, DR_WAVE_FORMAT_IEEE_FLOAT, static_cast<unsigned>(s.channels),
                           kSampleRate, 32};
  drwav writer{};
  require(drwav_init_write_sequential_pcm_frames(&writer, &format, s.frames, writeBytes, &fd, nullptr) != 0,
          "Could not write the stretch file header");
  std::array<float, blockSize * 2> interleaved;
  bool ok = true;
  for (int64_t i = 0; i < s.frames; i += blockSize) {
    const auto count = static_cast<unsigned>(std::min<int64_t>(s.frames - i, blockSize));
    for (int c = 0; c < s.channels; ++c) {
      auto in = s.channel(c) + i;
      for (unsigned k = 0; k < count; ++k) interleaved[k * static_cast<unsigned>(s.channels) + c] = in[k];
    }
    if (drwav_write_pcm_frames(&writer, count, interleaved.data()) != count) {
      ok = false;
      break;
    }
  }
  require(drwav_uninit(&writer) == DRWAV_SUCCESS && ok && ::fsync(fd) == 0, "Could not finish writing stretch audio");
}
}  // namespace

bool canStretch() {
  return library().ready();
}

StretchSettings initialStretch(const Clip& clip, int patternRows) {
  StretchSettings result;
  result.rows = std::min(clip.length, patternRows - clip.row);
  result.visible = clip.trimIn > 0 || clip.trimOut > 0 || clip.mode != ClipMode::Once || clip.pitch != 0;
  result.fine = library().version != nullptr;
  return result;
}

StretchPlan planStretch(const Session& s, int order, int index, StretchSettings settings) {
  require(canStretch(), "Stretch requires the optional librubberband.so.2 audio library");
  const auto& song = s.song();
  require(order >= -1 && order < static_cast<int>(song.order.size()), "Invalid section for stretch");
  const auto& section = song.order[std::max(order, 0)];
  const auto& p = song.patterns.at(song.index(section.pattern));
  const auto& clips = order < 0 ? song.clips : p.clips;
  const int rows = order < 0 ? song.totalRows() : p.rows;
  require(index >= 0 && index < static_cast<int>(clips.size()), "Clip index out of range");
  const auto& source = clips[index];
  const auto sample = s.clipSample(source.file);
  require(bool(sample), "Source not ready or missing");
  require(source.mode != ClipMode::Stretch, "This clip already follows the tempo");
  if (settings.rows == 0) settings.rows = std::min(source.length, rows - source.row);
  require(settings.rows > 0 && settings.rows + source.row <= rows + 1e-9, "Length must fit in the selected timeline");
  require(settings.pitch >= -24 && settings.pitch <= 24, "Choose pitch in -24…24 semitones");
  auto grid = compileTimeline(isolatedClip(song, order, source), {}, [&](const std::string& file) { return file == source.file ? sample : nullptr; });
  require(!grid->regions.empty(), "No audio in this source window");
  auto region = grid->regions.front();
  region.gain = 1;
  region.fadeIn = region.fadeOut = 0;
  const int64_t input = settings.visible ? region.end - region.start : region.samples;
  const int64_t output = grid->frameAt(source.row + settings.rows) - grid->frameAt(source.row);
  require(input >= 480 && input <= maxFrames && output >= 480 && output <= maxFrames,
          "Source and target must each be 10 ms to 5 minutes");
  require(input * 16 >= output && output * 16 >= input, "Use a duration between 1/16× and 16× the input");
  Clip target;
  target.track = source.track;
  target.row = source.row;
  target.length = settings.rows;
  target.reverse = !settings.visible && source.reverse;
  target.gain = source.gain;
  target.fadeIn = source.fadeIn;
  target.fadeOut = source.fadeOut;
  target.inCurve = source.inCurve;
  target.outCurve = source.outCurve;
  return {settings, source, target, std::move(region), order, index, order < 0 ? "" : p.id, input, output};
}

StretchAudio stretchAudio(const StretchPlan& plan, StretchProgress& progress) {
  checkCancel(progress);
  const auto& rb = library();
  require(rb.ready() && plan.region.sample && plan.inputFrames > 0 && plan.inputFrames <= maxFrames &&
              plan.outputFrames > 0 && plan.outputFrames <= maxFrames,
          "Invalid stretch plan or missing Rubber Band library");
  const int channels = plan.region.sample->channels;
  const bool exact = plan.inputFrames == plan.outputFrames && plan.settings.pitch == 0;
  const int options = threadNever | linkedChannels | (plan.settings.fine ? finerEngine : 0) |
                      (plan.settings.formants ? preserveFormants : 0);
  std::unique_ptr<RubberBand::Handle, decltype(rb.destroy)> instance(nullptr, rb.destroy);
  int engine = 0;
  if (!exact) {
    instance.reset(rb.create(kSampleRate, static_cast<unsigned>(channels), options, plan.ratio(),
                             std::exp2(plan.settings.pitch / 12.)));
    require(bool(instance), "Time-stretch initialization failed");
    engine = rb.version ? rb.version(instance.get()) : 2;
    require(!plan.settings.fine || engine >= 3, "Fine mode needs Rubber Band 3 · use Fast");
    rb.duration(instance.get(), static_cast<unsigned>(plan.inputFrames));
    rb.block(instance.get(), blockSize);
  }
  std::array<std::vector<float>, 2> result;
  for (int c = 0; c < channels; ++c) result[c].resize(static_cast<size_t>(plan.outputFrames));
  Buffer scratch{};
  int64_t rendered = 0;
  auto append = [&](const float* const* data, unsigned count) {
    const auto n = std::max<int64_t>(0, std::min<int64_t>(count, plan.outputFrames - rendered));
    if (n > 0)
      for (int c = 0; c < channels; ++c) std::copy_n(data[c], n, result[c].data() + rendered);
    rendered += count;
  };
  for (int pass = exact ? 1 : 0; pass < 2; ++pass) {
    for (int64_t i = 0; i < plan.inputFrames; i += blockSize) {
      checkCancel(progress);
      const auto count = static_cast<unsigned>(std::min<int64_t>(blockSize, plan.inputFrames - i));
      const int final = i + count == plan.inputFrames;
      const float* input[2] = {};
      inputBlock(plan, i, count, scratch, input);
      if (exact)
        append(input, count);
      else if (!pass)
        rb.study(instance.get(), input, count, final);
      else {
        rb.process(instance.get(), input, count, final);
        // Asking for more than there is works, but Rubber Band prints a warning over the screen.
        for (int ready; (ready = rb.available(instance.get())) > 0;) {
          checkCancel(progress);
          float* output[2] = {scratch[0].data(), scratch[1].data()};
          const auto got = rb.retrieve(instance.get(), output, std::min<unsigned>(blockSize, static_cast<unsigned>(ready)));
          require(got > 0 && got <= blockSize, "Could not retrieve stretched audio");
          append(output, got);
        }
      }
      const auto part = static_cast<float>(i + count) / static_cast<float>(plan.inputFrames);
      progress.done.store(exact ? part : (static_cast<float>(pass) + part) * .5f, std::memory_order_relaxed);
    }
  }
  checkCancel(progress);
  require(rendered > 0 && std::abs(rendered - plan.outputFrames) <= std::max<int64_t>(128, plan.outputFrames / 100),
          "Time stretcher returned an unexpected length");
  for (int c = 0; c < channels; ++c) {
    if (std::any_of(result[c].begin(), result[c].end(), [](float v) { return !std::isfinite(v); }))
      throw std::runtime_error("Time stretcher produced non-finite audio");
  }
  auto sample = makeSample(result[0].data(), channels == 2 ? result[1].data() : nullptr, plan.outputFrames, {});
  return {std::move(sample), engine, rendered};
}

StretchFile::StretchFile(const fs::path& directory, const Sample& sample) {
  require(sample.frames > 0 && (sample.channels == 1 || sample.channels == 2), "No stretch audio to write");
  fs::create_directories(directory);
  require(!fs::is_symlink(directory), "Choose a project without a linked samples folder");
  auto path = (directory / ".stretch-XXXXXX").string();
  int fd = ::mkstemp(path.data());
  require(fd >= 0, "Could not create a temporary stretch file");
  try {
    temp_ = path;
    name_ = temp_.filename().string().substr(1) + ".wav";
    final_ = directory / name_;
    writeAudio(fd, sample);
    const int closeStatus = ::close(fd);
    fd = -1;
    require(closeStatus == 0, "Closing stretch audio failed");
  } catch (...) {
    if (fd >= 0) ::close(fd);
    ::unlink(path.c_str());
    throw;
  }
}
StretchFile::~StretchFile() {
  if (!temp_.empty()) ::unlink(temp_.c_str());
}
void StretchFile::publish() {
  require(::link(temp_.c_str(), final_.c_str()) == 0, "Could not publish stretch audio without replacing a file");
}

void applyStretch(Session& session, const StretchPlan& plan, StretchFile& file) {
  auto song = session.song();
  const int pattern = song.index(plan.pattern);
  require(plan.order < 0 || pattern >= 0, "Source pattern changed during stretch");
  auto& clips = plan.order < 0 ? song.clips : song.patterns[pattern].clips;
  require(plan.index >= 0 && plan.index < static_cast<int>(clips.size()) && clips[plan.index] == plan.before &&
              session.clipSample(plan.before.file) == plan.region.sample,
          "Source clip changed during stretch");
  auto& clip = clips[plan.index];
  clip = plan.after;
  clip.file = "samples/" + file.name();
  normalizeSong(song);
  file.publish();
  std::string error;
  if (!session.setSong(std::move(song), "Stretch clip", error)) throw std::runtime_error(error);
}

namespace {
// A copy's file: this, then every channel's frames.
struct CacheHeader {
  std::array<char, 8> magic{'i', 'o', 'n', 'c', 'o', 'p', 'y', '1'};
  int64_t channels = 0, frames = 0;
};
constexpr uintmax_t cacheLimit = uintmax_t{1} << 30;

fs::path cacheFile(const fs::path& cache, const StretchCopy& copy, const Sample& source) {
  uint64_t a = 1469598103934665603u, b = 0x9e3779b97f4a7c15u;
  const auto mix = [&](uint64_t v) {
    a = (a ^ v) * 1099511628211u;
    b = std::rotl(b ^ (v * 0xff51afd7ed558ccdu), 29) * 5 + 0x52dce729u;
  };
  for (const auto v : {static_cast<uint64_t>(library().version != nullptr), static_cast<uint64_t>(source.channels), static_cast<uint64_t>(source.frames),
                       static_cast<uint64_t>(copy.first), static_cast<uint64_t>(copy.samples), static_cast<uint64_t>(copy.frames), std::bit_cast<uint64_t>(copy.pitch)})
    mix(v);
  for (int c = 0; c < source.channels; ++c)
    for (int64_t i = 0; i < source.frames; ++i) mix(std::bit_cast<uint32_t>(source.channel(c)[i]));
  char name[48];
  std::snprintf(name, sizeof name, "%016llx%016llx.copy", static_cast<unsigned long long>(a), static_cast<unsigned long long>(b));
  return cache / name;
}

std::shared_ptr<const Sample> readCopy(const fs::path& file, int channels, int64_t frames) {
  const std::unique_ptr<FILE, int (*)(FILE*)> in(std::fopen(file.c_str(), "rb"), &std::fclose);
  if (!in) return nullptr;
  CacheHeader header;
  const auto magic = header.magic;
  if (std::fread(&header, sizeof header, 1, in.get()) != 1 || header.magic != magic || header.channels != channels || header.frames != frames) return nullptr;
  std::array<std::vector<float>, 2> audio;
  for (int c = 0; c < channels; ++c) {
    audio[static_cast<std::size_t>(c)].resize(static_cast<std::size_t>(frames));
    if (std::fread(audio[static_cast<std::size_t>(c)].data(), sizeof(float), static_cast<std::size_t>(frames), in.get()) != static_cast<std::size_t>(frames)) return nullptr;
  }
  std::error_code ec;
  fs::last_write_time(file, fs::file_time_type::clock::now(), ec);  // used again
  return makeSample(audio[0].data(), channels == 2 ? audio[1].data() : nullptr, frames, {});
}

// Only saves time later, so a full disk or a read-only folder is no error.
void keepCopy(const fs::path& file, const Sample& sample) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  auto temp = (file.parent_path() / ".copy-XXXXXX").string();
  const int fd = ::mkstemp(temp.data());
  if (fd < 0) return;
  FILE* out = ::fdopen(fd, "wb");
  if (!out) {
    ::close(fd);
    ::unlink(temp.c_str());
    return;
  }
  CacheHeader header;
  header.channels = sample.channels;
  header.frames = sample.frames;
  bool ok = std::fwrite(&header, sizeof header, 1, out) == 1;
  const auto count = static_cast<std::size_t>(sample.frames);
  for (int c = 0; ok && c < sample.channels; ++c) ok = std::fwrite(sample.channel(c), sizeof(float), count, out) == count;
  ok = std::fclose(out) == 0 && ok;
  if (!ok || std::rename(temp.c_str(), file.c_str()) != 0) {
    ::unlink(temp.c_str());
    return;
  }
  struct Kept {
    fs::file_time_type at;
    uintmax_t bytes;
    fs::path path;
  };
  std::vector<Kept> all;
  uintmax_t total = 0;
  for (const auto& entry : fs::directory_iterator(file.parent_path(), ec)) {
    if (entry.path().extension() != ".copy") continue;
    std::error_code gone;
    Kept k{entry.last_write_time(gone), entry.file_size(gone), entry.path()};
    if (gone) continue;
    total += k.bytes;
    all.push_back(std::move(k));
  }
  std::sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.at < y.at; });
  for (const auto& k : all) {
    if (total <= cacheLimit) break;
    if (fs::remove(k.path, ec)) total -= k.bytes;
  }
}
}  // namespace

Stretcher::~Stretcher() {
  {
    std::lock_guard lock(mutex_);
    stop_ = true;
    for (auto& p : running_) p->cancel = true;
  }
  wake_.notify_all();
  for (auto& t : threads_) t.join();
}

void Stretcher::request(const StretchCopy& copy, std::shared_ptr<const Sample> source,
                        std::shared_ptr<StretchProgress> progress) {
  std::lock_guard lock(mutex_);
  jobs_.push_back({copy, std::move(source), std::move(progress)});
  const std::size_t most = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
  if (threads_.size() < std::min(most, jobs_.size() + running_.size())) threads_.emplace_back([this] { run(); });
  wake_.notify_one();
}

std::vector<Stretcher::Result> Stretcher::poll() {
  std::lock_guard lock(mutex_);
  return std::exchange(done_, {});
}

void Stretcher::run() {
  std::unique_lock lock(mutex_);
  for (;;) {
    wake_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
    if (stop_) return;
    const Job job = std::move(jobs_.front());
    jobs_.pop_front();
    if (job.progress->cancel) continue;
    running_.push_back(job.progress);
    lock.unlock();
    Result result{job.copy.name, nullptr, {}};
    try {
      const auto kept = cache_.empty() ? fs::path{} : cacheFile(cache_, job.copy, *job.source);
      if (!kept.empty()) result.sample = readCopy(kept, job.source->channels, job.copy.frames);
      StretchPlan plan;
      plan.settings.pitch = job.copy.pitch;
      plan.settings.fine = library().version != nullptr;
      plan.region.sample = job.source;
      plan.region.first = job.copy.first;
      plan.inputFrames = job.copy.samples;
      plan.outputFrames = job.copy.frames;
      if (!result.sample) {
        result.sample = stretchAudio(plan, *job.progress).sample;
        if (!kept.empty() && !job.progress->cancel) keepCopy(kept, *result.sample);
      }
    } catch (const std::exception& error) {
      result.error = error.what();
    }
    lock.lock();
    std::erase(running_, job.progress);
    if (!job.progress->cancel) done_.push_back(std::move(result));
  }
}
}  // namespace ion
