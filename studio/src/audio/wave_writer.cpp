#include "audio/wave_writer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "engine/engine.h"

namespace ion {
namespace fs = std::filesystem;
namespace {
drwav_bool32 seekBytes(void* output, int offset, drwav_seek_origin origin) noexcept {
  const int whence = origin == DRWAV_SEEK_SET ? SEEK_SET : origin == DRWAV_SEEK_CUR ? SEEK_CUR : SEEK_END;
  return static_cast<StagedFile*>(output)->seek(offset, whence) ? DRWAV_TRUE : DRWAV_FALSE;
}
size_t writeBytes(void* output, const void* data, size_t length) noexcept {
  return static_cast<StagedFile*>(output)->write(data, length);
}

// Some readers require WAVEFORMATEX and the frame count for IEEE float.
// Keep the ordinary stereo RIFF header independent of dr_wav's compact one.
bool floatHeader(StagedFile& output, uint32_t frames) {
  std::array<uint8_t, 58> header{};
  size_t pos = 0;
  auto tag = [&](const char (&s)[5]) {
    for (int i = 0; i < 4; ++i) header[pos++] = static_cast<uint8_t>(s[i]);
  };
  auto number = [&](uint32_t value, int width = 4) {
    for (int i = 0; i < width; ++i) header[pos++] = static_cast<uint8_t>(value >> (8 * i));
  };
  tag("RIFF");
  number(50 + frames * 8);
  tag("WAVE");
  tag("fmt ");
  number(18);
  number(DR_WAVE_FORMAT_IEEE_FLOAT, 2);
  number(2, 2);
  number(kSampleRate);
  number(8 * kSampleRate);
  number(8, 2);
  number(32, 2);
  number(0, 2);
  tag("fact");
  number(4);
  number(frames);
  tag("data");
  number(frames * 8);
  return pos == header.size() && output.write(header.data(), header.size()) == header.size();
}
}  // namespace

WaveWriter::WaveWriter(const fs::path& destination, int bits, int64_t frames, Name name)
    : final_(destination), output_(destination), bits_(bits), remaining_(frames) {
  if (frames < 0 || (bits != 16 && bits != 24 && bits != 32)) throw std::invalid_argument("invalid WAV format");
  if (name == Name::Exact && fs::exists(fs::symlink_status(final_)))
    throw std::runtime_error("file exists: " + final_.string());
  drwav_data_format fmt{};
  fmt.container = frames > 0xffff0000LL / (2 * (bits / 8)) ? drwav_container_rf64 : drwav_container_riff;
  fmt.format = bits == 32 ? DR_WAVE_FORMAT_IEEE_FLOAT : DR_WAVE_FORMAT_PCM;
  fmt.channels = 2;
  fmt.sampleRate = kSampleRate;
  fmt.bitsPerSample = static_cast<drwav_uint32>(bits);
  variable_ = name == Name::Recording;
  floatRiff_ = bits == 32 && fmt.container == drwav_container_riff && std::endian::native == std::endian::little;
  if (floatRiff_)
    opened_ = floatHeader(output_, static_cast<uint32_t>(frames));
  else if (variable_)
    opened_ = drwav_init_write(&file_, &fmt, writeBytes, seekBytes, &output_, nullptr);
  else
    opened_ = drwav_init_write_sequential_pcm_frames(&file_, &fmt, static_cast<drwav_uint64>(frames), writeBytes,
                                                     &output_, nullptr);
  if (!opened_) throw std::runtime_error("cannot open output: " + final_.string());
}

WaveWriter::~WaveWriter() {
  if (opened_ && !floatRiff_) drwav_uninit(&file_);
}

double WaveWriter::uniform() {
  state_ = state_ * 1664525U + 1013904223U;
  return static_cast<double>(state_) / 4294967296.;
}

void WaveWriter::append(const float* data, std::size_t frames) {
  if (!opened_ || frames > static_cast<std::size_t>(remaining_)) throw std::logic_error("unexpected WAV length");
  if (floatRiff_) {
    if (output_.write(data, frames * 8) != frames * 8) throw std::runtime_error("write failed: " + final_.string());
    floatFrames_ += static_cast<uint32_t>(frames);
    remaining_ -= static_cast<int64_t>(frames);
    return;
  }
  while (frames > 0) {
    const void* src = data;
    const auto count = bits_ == 32 ? frames : std::min(frames, kBlockSize);
    std::array<uint8_t, kBlockSize * 2 * 3> bytes;
    if (bits_ != 32) {
      const int scale = 1 << (bits_ - 1);
      std::size_t pos = 0;
      for (std::size_t i = 0; i < count * 2; ++i) {
        const double a = uniform();
        const double dither = a - uniform();
        const double x = std::clamp(static_cast<double>(data[i]), -1., 1.) * scale;
        const auto v = static_cast<uint32_t>(std::clamp(static_cast<int>(std::lround(x + dither)), -scale, scale - 1));
        for (int shift = 0; shift < bits_; shift += 8) bytes[pos++] = static_cast<uint8_t>(v >> shift);
      }
      src = bytes.data();
    }
    if (drwav_write_pcm_frames(&file_, count, src) != count)
      throw std::runtime_error("write failed: " + final_.string());
    remaining_ -= static_cast<int64_t>(count);
    data += count * 2;
    frames -= count;
  }
}

void WaveWriter::finish() {
  if (!opened_ || (!variable_ && remaining_)) throw std::logic_error("incomplete WAV data");
  opened_ = false;
  if (floatRiff_) {
    if (variable_ && (!output_.seek(0, SEEK_SET) || !floatHeader(output_, floatFrames_)))
      throw std::runtime_error("cannot finalize recording: " + final_.string());
  } else if (drwav_uninit(&file_) != DRWAV_SUCCESS) {
    throw std::runtime_error("cannot finish " + final_.string());
  }
  output_.finish();
}

void WaveWriter::publish(std::vector<std::string>& written) {
  if (!publishAs(final_)) throw std::runtime_error("file exists: " + final_.string());
  written.push_back(final_.string());
}
}  // namespace ion
