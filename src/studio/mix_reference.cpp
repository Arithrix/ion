#include "studio/mix_reference.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "library/audio_excerpt.h"
#include "studio/meter.h"

namespace ion {
namespace {
using nlohmann::json;

ReferenceStats measure(const std::vector<float>& stereo, const std::atomic<bool>* cancel) {
  ProgrammeMeter meter;
  SpectrumAnalysis fft;
  ReferenceStats result;
  double lr = 0, ll = 0, rr = 0, mm = 0, ss = 0;
  const auto total = stereo.size() / 2;
  for (std::size_t i = 0; i < total;) {
    if (cancel && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Comparison cancelled");
    const auto block = std::min<std::size_t>(kSampleRate / 10, total - i);
    const float* samples = stereo.data() + i * 2;
    float peak = 0;
    for (std::size_t j = 0; j < block; ++j) {
      const float l = samples[2 * j], r = samples[2 * j + 1];
      if (!(std::abs(l) <= 16 && std::abs(r) <= 16))
        throw std::runtime_error("Invalid sample or extreme overload in comparison");
      peak = std::max({peak, std::abs(l), std::abs(r)});
      ll += static_cast<double>(l) * l;
      rr += static_cast<double>(r) * r;
      lr += static_cast<double>(l) * r;
      const double m = (static_cast<double>(l) + r) * .5;
      const double s = (static_cast<double>(l) - r) * .5;
      mm += m * m;
      ss += s * s;
      meter.push(l, r);
    }
    fft.append(samples, block);
    result.history.push_back({meter.momentary(), meter.shortTerm(), peak});
    i += block;
  }
  meter.flushPeaks();
  result.truePeak = meter.truePeak();
  result.samplePeak = meter.samplePeak();
  result.peakFrame = meter.truePeakFrame();
  result.integrated = meter.integrated();
  result.range = meter.finalRange();
  result.maxMomentary = meter.maxMomentary();
  result.maxShort = meter.maxShortTerm();
  result.stereoEnergy = ll > 0 && rr > 0;
  if (result.stereoEnergy) result.correlation = std::clamp(lr / std::sqrt(ll * rr), -1., 1.);
  result.spectrum = fft.finish();
  // Broadband M/S can cancel exactly. Don't reintroduce the packed FFT's
  // roundoff floor by summing bins when we have the samples themselves.
  result.spectrum.total = SpectrumBin{ll, rr, mm, ss}.scaled(1. / static_cast<double>(total));
  return result;
}

json db(double amplitude) {
  return amplitude > 0 ? json(20. * std::log10(amplitude)) : json(nullptr);
}
json loud(float value) {
  return value > -100 ? json(value) : json(nullptr);
}
json level(double power) {
  return power > 0 ? json(10. * std::log10(power)) : json(nullptr);
}
json summary(const MixReference& r, int side) {
  const auto& s = r.stats[side];
  const auto energy = s.spectrum.total;
  json result = {{"integrated_lufs", loud(s.integrated)},
                 {"true_peak_dbtp", db(s.truePeak)},
                 {"sample_peak_dbfs", db(s.samplePeak)},
                 {"max_momentary_lufs", loud(s.maxMomentary)},
                 {"max_short_term_lufs", loud(s.maxShort)},
                 {"range_lu", s.range >= 0 ? json(s.range) : json(nullptr)},
                 {"peak_seconds", s.truePeak > 0 ? json(s.peakFrame / kSampleRate) : json(nullptr)},
                 {"correlation", s.stereoEnergy ? json(s.correlation) : json(nullptr)},
                 {"rms_dbfs", level(energy.power(SpectrumChannel::Stereo))},
                 {"mid_dbfs", level(energy.mid)},
                 {"side_dbfs", level(energy.side)},
                 {"left_dbfs", level(energy.left)},
                 {"right_dbfs", level(energy.right)},
                 {"plr_db", s.integrated > -100 && s.truePeak > 0 ? json(20. * std::log10(s.truePeak) - s.integrated)
                                                                  : json(nullptr)},
                 {"match_db", r.audio->measurable() ? json(r.matchDb(side)) : json(nullptr)}};
  return result;
}
}  // namespace

double MixReference::matchDb(int side) const {
  return 20. * std::log10(static_cast<double>(audio->matchGain(side)));
}
double MixReference::bandDb(int side, std::size_t band, SpectrumChannel channel, bool match) const {
  const auto power = stats.at(side).spectrum.bands.at(band).energy.power(channel);
  return power > 0. ? 10. * std::log10(power) + (match ? matchDb(side) : 0.) : -160.;
}

MixReference compareReference(ReferenceAudio mix, const std::filesystem::path& path, double offset,
                              const std::atomic<bool>* cancel) {
  if (!mix.frames() || mix.stereo.size() % 2) throw std::invalid_argument("Choose a starting row inside the song");
  if (cancel && cancel->load()) throw std::runtime_error("Comparison cancelled");
  MixReference result;
  auto pair = std::make_shared<Comparison>();
  auto excerpt = readExcerpt(path, offset, mix.frames(), cancel);
  result.fileDuration = excerpt.duration;
  result.offset = excerpt.offset;
  result.fileRate = excerpt.rate;
  result.fileChannels = excerpt.channels;
  result.mixFrames = mix.frames();
  if (!mix.warning.empty()) result.warnings.push_back(mix.warning);
  if (excerpt.channels > 2) result.warnings.push_back("Only the first two reference channels are compared");
  if (excerpt.stereo.size() < mix.stereo.size()) {
    result.warnings.push_back("Short reference · both sides end with the available excerpt");
    mix.stereo.resize(excerpt.stereo.size());
  }
  pair->side[0] = std::move(mix);
  pair->side[1].stereo = std::move(excerpt.stereo);
  result.audio = pair;
  float peak = 0;
  for (int i = 0; i < 2; ++i) {
    auto& stream = pair->side[i];
    auto& stats = result.stats[i];
    stats = measure(stream.stereo, cancel);
    stream.peak = stats.truePeak;
    stream.loudness = stats.integrated;
    peak = std::max(peak, stats.truePeak);
  }
  if (!pair->measurable())
    result.warnings.push_back("Level matching unavailable · check silence or choose at least 400 ms");
  // File samples can exceed unity before the comparison player's final
  // limiter. Lower both sides by the same amount to retain their ratio.
  // The report and matched differences always use the original samples.
  constexpr float maxPeak = .8912509381f;  // -1 dBTP
  if (peak > maxPeak) {
    const auto gain = maxPeak / peak;
    result.headroom = 20.f * std::log10(gain);
    for (auto& side : pair->side)
      for (float& sample : side.stereo) sample *= gain;
  }
  return result;
}

json referenceReport(const MixReference& r) {
  const auto& pair = *r.audio;
  json bands = json::array();
  for (std::size_t i = 0; i < r.stats[0].spectrum.bands.size(); ++i) {
    const auto& a = r.stats[0].spectrum.bands[i];
    const auto& b = r.stats[1].spectrum.bands[i];
    json band = {{"low_hz", a.lowHz}, {"high_hz", a.highHz}};
    for (auto ch : {SpectrumChannel::Stereo, SpectrumChannel::Mid, SpectrumChannel::Side}) {
      auto name = ch == SpectrumChannel::Stereo ? "stereo" : ch == SpectrumChannel::Mid ? "mid" : "side";
      const auto x = a.energy.power(ch), y = b.energy.power(ch);
      // Suppress unstable ratios in effectively silent bands.
      const bool both = x > 1e-12 && y > 1e-12;
      const auto raw = both ? 10. * std::log10(x / y) : 0.;
      band[name] = {
          {"mix_dbfs", level(x)},
          {"reference_dbfs", level(y)},
          {"delta_db", both ? json(raw) : json(nullptr)},
          {"matched_delta_db", both && pair.measurable() ? json(raw + r.matchDb(0) - r.matchDb(1)) : json(nullptr)}};
    }
    bands.push_back(std::move(band));
  }
  return {
      {"sample_rate", kSampleRate},
      {"from", pair.side[0].from},
      {"end", pair.side[0].end},
      {"mix_window_frames", r.mixFrames},
      {"frames", pair.frames()},
      {"seconds", static_cast<double>(pair.frames()) / kSampleRate},
      {"reference_offset", r.offset},
      {"reference_duration", r.fileDuration},
      {"reference_rate", r.fileRate},
      {"reference_channels", r.fileChannels},
      {"can_match", pair.measurable()},
      {"monitor_gain_db", r.headroom},
      {"mix", summary(r, 0)},
      {"reference", summary(r, 1)},
      {"difference", "mix minus reference, matched by reducing the louder excerpt"},
      {"loudness_delta_lu", pair.measurable() ? json(r.stats[0].integrated - r.stats[1].integrated) : json(nullptr)},
      {"bands", std::move(bands)},
      {"warnings", r.warnings}};
}
}  // namespace ion
