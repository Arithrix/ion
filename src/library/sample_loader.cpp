#include "library/sample_loader.h"

#include <dr_wav.h>  // the implementation is in audio/wav.cpp

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "library/audio_excerpt.h"
#include "library/drum_sounds.h"
#define DR_FLAC_IMPLEMENTATION
#include <dr_flac.h>
#include <samplerate.h>

namespace ion {
namespace fs = std::filesystem;

namespace {

std::string lowerExtension(const fs::path& p) {
  std::string e = p.extension().string();
  for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return e;
}

bool isFlac(const fs::path& p) {
  return lowerExtension(p) == ".flac";
}

// Keep only the final planar sample and bounded decoder/resampler blocks.
// Long stereo recordings and high-rate multichannel imports used to require
// two or three full-file interleaved copies before publishing the sample.
class AudioReader {
 public:
  AudioReader() = default;
  AudioReader(const AudioReader&) = delete;
  AudioReader& operator=(const AudioReader&) = delete;
  ~AudioReader() {
    if (flac_) drflac_close(flac_);
    if (wavOpen_) drwav_uninit(&wav_);
  }
  void open(const fs::path& path, bool excerpt = false) {
    if (isFlac(path)) {
      flac_ = drflac_open_file(path.c_str(), nullptr);
      if (!flac_) throw std::runtime_error("not a readable FLAC file");
      rate = flac_->sampleRate;
      channels = flac_->channels;
      bits = flac_->bitsPerSample;
      frames = flac_->totalPCMFrameCount;
    } else {
      wavOpen_ = drwav_init_file(&wav_, path.c_str(), nullptr);
      if (!wavOpen_) throw std::runtime_error("not a readable WAV or AIFF file");
      rate = wav_.sampleRate;
      channels = wav_.channels;
      bits = wav_.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT ? 0 : wav_.bitsPerSample;
      frames = wav_.totalPCMFrameCount;
    }
    if (!rate || !channels || !frames) throw std::runtime_error("no audio in the file");
    if (channels > 256) throw std::runtime_error("more than 256 source channels");
    if (excerpt && static_cast<double>(frames) / rate > 86400)
      throw std::runtime_error("Reference longer than 24 hours");
    if (!excerpt && static_cast<double>(frames) / rate > SampleLoader::kMaxSeconds)
      throw std::runtime_error("longer than 15 minutes");
    if (!src_is_valid_ratio(48000.0 / rate)) throw std::runtime_error("unsupported sample rate");
  }
  void seek(uint64_t start) {
    if (start >= frames) throw std::runtime_error("Offset beyond the end of the reference");
    if (start && !(flac_ ? drflac_seek_to_pcm_frame(flac_, start) : drwav_seek_to_pcm_frame(&wav_, start)))
      throw std::runtime_error("Could not seek to reference position");
    frames -= start;
  }
  void read(std::size_t n, float* dest) {
    const auto got = flac_ ? drflac_read_pcm_frames_f32(flac_, n, dest) : drwav_read_pcm_frames_f32(&wav_, n, dest);
    if (got != n) throw std::runtime_error("audio file ended before the declared length");
    const auto keep = std::min(2, channels);
    for (std::size_t i = 0; i < n; ++i) {
      for (int c = 0; c < keep; ++c) {
        auto v = dest[i * channels + c];
        dest[i * keep + c] = std::isfinite(v) ? v : 0.f;
      }
    }
  }
  uint64_t frames = 0;
  unsigned rate = 0;
  int channels = 0, bits = 0;

 private:
  drflac* flac_ = nullptr;
  drwav wav_{};
  bool wavOpen_ = false;
};

void overview(Sample& sample) {
  for (int b = 0; b < Sample::kOverview; ++b) {
    const int64_t from = sample.frames * b / Sample::kOverview;
    const int64_t end = std::min(sample.frames, std::max(from + 1, sample.frames * (b + 1) / Sample::kOverview));
    float p = 0;
    for (int c = 0; c < sample.channels; ++c)
      for (int64_t i = from; i < end; ++i) p = std::max(p, std::fabs(sample.channel(c)[i]));
    sample.overview[b] = std::min(1.0f, p);
    sample.peak = std::max(sample.peak, p);
  }
}

SampleLoader::Ptr convert(AudioReader& source, const fs::path& path, const std::atomic<bool>* cancel = nullptr) {
  auto sample = std::make_shared<Sample>();
  const int keep = std::min(source.channels, 2);
  sample->path = path;
  sample->channels = keep;
  sample->sourceChannels = source.channels;
  sample->sourceRate = source.rate;
  sample->sourceBits = source.bits;
  const double ratio = 48000. / source.rate;
  const auto maximum =
      static_cast<std::size_t>(std::ceil(static_cast<double>(source.frames) * ratio)) + (source.rate == 48000 ? 0 : 16);
  constexpr auto guard = Sample::kGuard;
  const auto stride = maximum + 2 * guard;
  sample->data.assign(stride * keep, 0.f);
  std::size_t used = 0;
  auto append = [&](const float* data, std::size_t frames) {
    if (frames > maximum - used) throw std::runtime_error("sample-rate conversion exceeded expected length");
    for (int c = 0; c < keep; ++c) {
      auto* channel = sample->data.data() + stride * c + guard + used;
      for (std::size_t i = 0; i < frames; ++i) {
        float v = data[i * keep + c];
        channel[i] = std::isfinite(v) ? v : 0.f;
      }
    }
    used += frames;
  };
  constexpr std::size_t block = 16384;
  // Leave room for the filter tail and keep decoder allocations bounded
  // independently of the source channel count or sample rate.
  const auto chunk = std::min<std::size_t>(std::min<std::size_t>(block, 262144 / source.channels),
                                           static_cast<std::size_t>(block / std::max(1., ratio)));
  std::vector<float> input(chunk * source.channels);
  std::vector<float> output;
  std::unique_ptr<SRC_STATE, decltype(&src_delete)> state(nullptr, src_delete);
  if (source.rate != 48000) {
    int error = 0;
    state.reset(src_new(SRC_SINC_MEDIUM_QUALITY, keep, &error));
    if (!state) throw std::runtime_error(src_strerror(error));
    output.resize(block * keep);
  }
  for (uint64_t remaining = source.frames; remaining;) {
    const auto n = static_cast<std::size_t>(std::min<uint64_t>(remaining, chunk));
    if (cancel && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Reference cancelled");
    source.read(n, input.data());
    remaining -= n;
    if (!state) {
      append(input.data(), n);
      continue;
    }
    std::size_t at = 0;
    while (true) {
      SRC_DATA src{};
      src.data_in = input.data() + at * keep;
      src.input_frames = static_cast<long>(n - at);
      src.data_out = output.data();
      src.output_frames = static_cast<long>(block);
      src.src_ratio = ratio;
      src.end_of_input = !remaining;
      const int err = src_process(state.get(), &src);
      if (err) throw std::runtime_error(std::string("sample-rate conversion failed: ") + src_strerror(err));
      at += static_cast<std::size_t>(src.input_frames_used);
      append(output.data(), static_cast<std::size_t>(src.output_frames_gen));
      if (at == n && (remaining || src.output_frames_gen < src.output_frames)) break;
      if (!src.input_frames_used && !src.output_frames_gen) throw std::runtime_error("sample-rate conversion stalled");
    }
  }
  if (!used) throw std::runtime_error("no audio in the file");
  const auto finalStride = used + 2 * guard;
  if (keep == 2 && finalStride != stride)
    std::memmove(sample->data.data() + finalStride, sample->data.data() + stride, finalStride * sizeof(float));
  sample->data.resize(finalStride * keep);
  sample->frames = static_cast<int64_t>(used);
  overview(*sample);
  return sample;
}

SampleLoader::Ptr decode(const fs::path& path) {
  AudioReader source;
  source.open(path);
  return convert(source, path);
}
}  // namespace

AudioExcerpt readExcerpt(const fs::path& file, double seconds, std::size_t frames, const std::atomic<bool>* cancel) {
  if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400 || frames == 0 || frames > 30 * 48000)
    throw std::invalid_argument("Choose a valid reference offset and up to 30 seconds");
  std::error_code ec;
  if (!isAudioFile(file) || !fs::is_regular_file(file, ec))
    throw std::invalid_argument("Choose a local WAV, AIFF or FLAC recording");
  AudioReader reader;
  reader.open(file, true);
  AudioExcerpt result;
  result.duration = static_cast<double>(reader.frames) / reader.rate;
  result.rate = reader.rate;
  result.channels = reader.channels;
  if (seconds >= result.duration) throw std::invalid_argument("Offset beyond the end of the reference");
  // Start the converter on a whole-second, phase-aligned boundary.
  // Include pre-roll and a guard at the tail for sinc interpolation.
  const auto offset = static_cast<uint64_t>(std::llround(seconds * 48000.));
  result.offset = static_cast<double>(offset) / 48000.;
  const uint64_t begin = offset / 48000 > 0 ? offset / 48000 - 1 : 0;
  const auto skip = offset - begin * 48000;
  reader.seek(begin * reader.rate);
  const auto need = ((skip + frames + 4800) * reader.rate + 47999) / 48000;
  reader.frames = std::min<uint64_t>(reader.frames, need);
  auto sample = convert(reader, file, cancel);
  if (static_cast<uint64_t>(sample->frames) <= skip) throw std::invalid_argument("No audio at that reference offset");
  const auto n = std::min<std::size_t>(frames, static_cast<std::size_t>(sample->frames) - skip);
  result.stereo.resize(n * 2);
  const auto* l = sample->channel(0) + skip;
  const auto* r = sample->channel(sample->channels - 1) + skip;
  for (std::size_t i = 0; i < n; ++i) {
    result.stereo[2 * i] = l[i];
    result.stereo[2 * i + 1] = r[i];
  }
  return result;
}

bool isAudioFile(const fs::path& path) {
  const std::string e = lowerExtension(path);
  return e == ".wav" || e == ".wave" || e == ".aif" || e == ".aiff" || e == ".aifc" || e == ".flac";
}

AudioFileInfo probeAudioFile(const fs::path& path) {
  AudioFileInfo info;
  if (isFlac(path)) {
    if (drflac* f = drflac_open_file(path.c_str(), nullptr)) {
      info = {f->sampleRate > 0, f->sampleRate ? static_cast<double>(f->totalPCMFrameCount) / f->sampleRate : 0,
              f->sampleRate, f->channels};
      drflac_close(f);
    }
    return info;
  }
  drwav w;
  if (drwav_init_file(&w, path.c_str(), nullptr)) {
    info = {w.sampleRate > 0, w.sampleRate ? static_cast<double>(w.totalPCMFrameCount) / w.sampleRate : 0, w.sampleRate,
            w.channels};
    drwav_uninit(&w);
  }
  return info;
}

std::shared_ptr<Sample> makeSample(const float* left, const float* right, int64_t frames, const fs::path& path) {
  auto s = std::make_shared<Sample>();
  const int keep = right ? 2 : 1;
  s->channels = s->sourceChannels = keep;
  s->frames = std::max<int64_t>(frames, 0);
  s->path = path;
  const std::size_t stride = static_cast<std::size_t>(s->frames + 2 * Sample::kGuard);
  s->data.assign(stride * static_cast<std::size_t>(keep), 0.0f);
  for (int c = 0; c < keep; ++c) {
    const float* src = c == 0 ? left : right;
    float* dst = s->data.data() + stride * static_cast<std::size_t>(c) + Sample::kGuard;
    for (int64_t i = 0; i < s->frames; ++i) {
      const float v = std::isfinite(src[i]) ? src[i] : 0.0f;
      dst[i] = v;
    }
  }
  overview(*s);
  return s;
}

SampleLoader::Ptr SampleLoader::loadNow(const fs::path& path, std::string& error) {
  error.clear();
  try {
    if (const auto key = builtinDrum(path.native())) return drumSample(*key);
    return decode(path);
  } catch (const std::bad_alloc&) {
    error = "Insufficient memory for this sample";
  } catch (const std::exception& ex) {
    error = ex.what();
  }
  return nullptr;
}

// ---- the disk thread ----------------------------------------------------------------

SampleLoader::SampleLoader() : thread_([this] { run(); }) {}

SampleLoader::~SampleLoader() {
  {
    std::lock_guard lock(mutex_);
    stop_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

void SampleLoader::request(const fs::path& path, uint64_t tag, bool preview) {
  {
    std::lock_guard lock(mutex_);
    if (preview) std::erase_if(jobs_, [](const Job& j) { return j.preview; });
    jobs_.push_back({path, tag, preview});
  }
  wake_.notify_one();
}

std::vector<SampleLoader::Result> SampleLoader::poll() {
  std::lock_guard lock(mutex_);
  return std::exchange(done_, {});
}

int SampleLoader::pending() const {
  std::lock_guard lock(mutex_);
  return static_cast<int>(jobs_.size()) + running_;
}

SampleLoader::Ptr SampleLoader::cached(const fs::path& path) {
  std::error_code ec;
  const auto time = fs::last_write_time(path, ec);
  const auto size = fs::file_size(path, ec);
  if (ec) return nullptr;
  std::lock_guard lock(mutex_);
  auto it = cache_.find(path);
  if (it == cache_.end() || it->second.time != time || it->second.size != size) return nullptr;
  return it->second.sample.lock();
}

void SampleLoader::run() {
  for (;;) {
    Job job;
    {
      std::unique_lock lock(mutex_);
      wake_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
      if (stop_) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
      ++running_;
    }
    const bool internal = builtinDrum(job.path.native()).has_value();
    Result r{job.tag, job.path, internal ? nullptr : cached(job.path), {}, job.preview};
    if (internal) {
      r.sample = loadNow(job.path, r.error);
    } else if (!r.sample) {
      std::error_code ec;
      if (!fs::is_regular_file(job.path, ec))
        r.error = "file not found";
      else
        r.sample = loadNow(job.path, r.error);
      if (r.sample) {
        const auto time = fs::last_write_time(job.path, ec);
        const auto size = fs::file_size(job.path, ec);
        std::lock_guard lock(mutex_);
        std::erase_if(cache_, [](const auto& e) { return e.second.sample.expired(); });
        cache_[job.path] = {r.sample, time, size};
      }
    }
    std::lock_guard lock(mutex_);
    done_.push_back(std::move(r));
    --running_;
  }
}

}  // namespace ion
