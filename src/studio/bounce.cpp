#include "studio/bounce.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>

#include "audio/wave_writer.h"
#include "project/session.h"

namespace ion {
namespace {
void check(bool ok, const std::string& error) {
  if (!ok) throw std::runtime_error(error);
}

struct Levels {
  double ll = 0, rr = 0, lr = 0;
  float peak = 0;
  int64_t at = 0;
  void add(const float* stereo, int64_t first, size_t n, int scope) {
    for (size_t i = 0; i < n; ++i) {
      const auto l = stereo[2 * i], r = stereo[2 * i + 1];
      if (!std::isfinite(l) || !std::isfinite(r)) throw std::runtime_error("Non-finite output from " + scopeKey(scope));
      ll += double(l) * l;
      rr += double(r) * r;
      lr += double(l) * r;
      const auto x = std::max(std::abs(l), std::abs(r));
      if (x > peak) {
        peak = x;
        at = first + static_cast<int64_t>(i);
      }
    }
  }
  float rms(int64_t frames) const {
    return static_cast<float>(std::sqrt((ll + rr) / (2. * static_cast<double>(frames))));
  }
  float correlation() const {
    return ll * rr > 1e-20 ? static_cast<float>(std::clamp(lr / std::sqrt(ll * rr), -1., 1.)) : 0;
  }
};
}  // namespace

BounceResult bounce(Module& module, Session& session, const BounceOptions& options, std::vector<float>* reference) {
  check(options.bits == 16 || options.bits == 24 || options.bits == 32, "choose 16, 24 or 32 bits");
  check(options.tail >= 0 && options.tail <= 60, "tail must be 0..60 seconds");
  check(!options.target || (*options.target >= -60 && *options.target <= 0), "target must be -60..0 LUFS");
  check(options.peak >= -24 && options.peak <= 0, "peak must be -24..0 dBTP");
  check(options.profile >= 0 && options.profile <= kMaxProfileColumns, "invalid master profile length");
  check(options.spectrum >= -1 && options.spectrum < kScopeCount, "invalid spectrum scope");
  if (isTrack(options.spectrum)) requireTrack(options.spectrum, session.trackCount());
  // Exports always play the instruments themselves, so the last notes ring out in full.
  struct Live {
    Session& session;
    ~Live() { session.playFrozen(true); }
  } live{session};
  session.playFrozen(false);
  check(session.waitForSamples(60000), "media load timeout");
  auto t = session.timeline(session.song());
  const int end = options.end ? options.end : t->count();
  check(options.from >= 0 && end > options.from && end <= t->count(), "invalid render row range");
  BounceResult result;
  Module::Offline processors(module);
  result.warnings = t->warnings;
  for (int tr = 0; tr < session.trackCount(); ++tr)
    for (int pad = 0; pad < DrumEngine::kPads; ++pad)
      if (session.padStatus(tr, pad) == Session::PadStatus::Failed)
        result.warnings.push_back("Missing sample: " + session.padError(tr, pad));
  const int64_t songFrames = t->frameAt(end) - t->frameAt(options.from);
  result.frames = songFrames + std::llround(options.tail * kSampleRate);
  if (reference) {
    check(options.analyze && !options.target && !options.capOnly && result.frames <= kSampleRate * 60,
          "Reference must be a short unnormalized analysis");
    reference->clear();
    reference->reserve(static_cast<std::size_t>(result.frames) * 2);
  }
  result.from = options.from;
  result.end = end;
  const auto firstFrame = t->frameAt(options.from);
  auto location = [&](double frame) {
    frame = std::clamp(frame, 0., static_cast<double>(result.frames - 1));
    const bool tail = frame >= static_cast<double>(songFrames);
    const auto whole = firstFrame + static_cast<int64_t>(std::floor(frame));
    const auto row =
        tail ? static_cast<double>(end) : std::lerp(t->rowAt(whole), t->rowAt(whole + 1), frame - std::floor(frame));
    return BounceLocation{frame, row, tail};
  };
  // Work in file frames. Meter readings are held between 100 ms updates.
  // The last pass supplies all levels, with normalization if requested.
  const auto columns = std::min<int64_t>(options.profile, result.frames);
  result.profile.resize(static_cast<std::size_t>(columns));
  for (int64_t i = 0; i < columns; ++i) {
    auto& col = result.profile[static_cast<std::size_t>(i)];
    col.first = result.frames * i / columns;
    col.end = result.frames * (i + 1) / columns;
    col.firstRow = location(static_cast<double>(col.first)).row;
    col.endRow = i + 1 == columns ? end : location(static_cast<double>(col.end)).row;
  }
  int64_t printed = 0;
  std::size_t column = 0;
  Levels energy;
  auto measureOutput = [&](ProgrammeMeter& meter, const float* src, std::size_t count, bool final) {
    if (!columns || !final) {
      for (std::size_t i = 0; i < count; ++i) meter.push(src[2 * i], src[2 * i + 1]);
      return;
    }
    while (count) {
      auto& col = result.profile.at(column);
      const auto n = std::min(count, static_cast<std::size_t>(col.end - printed));
      energy.add(src, printed, n, kMasterScope);
      for (std::size_t i = 0; i < n; ++i) {
        meter.push(src[2 * i], src[2 * i + 1]);
        col.momentary = std::max(col.momentary, meter.momentary());
        col.shortTerm = std::max(col.shortTerm, meter.shortTerm());
      }
      src += 2 * n;
      count -= n;
      printed += static_cast<int64_t>(n);
      if (printed == col.end) {
        const auto frames = static_cast<double>(col.end - col.first);
        col.rms = energy.rms(col.end - col.first);
        col.left = static_cast<float>(std::sqrt(energy.ll / frames));
        col.right = static_cast<float>(std::sqrt(energy.rr / frames));
        if (energy.ll * energy.rr > 1.e-20) col.correlation = energy.correlation();
        col.peak = energy.peak;
        col.peakAt = location(static_cast<double>(energy.at));
        energy = {};
        ++column;
      }
    }
  };
  std::array<Levels, kScopeCount> levels{};
  for (int scope = 0; scope < kScopeCount; ++scope) {
    result.dynamics.push_back({scope, -1, 0, "duck", -120, 0, 0, 0, 0, {}});
    for (int slot = 0; slot < kInsertSlots; ++slot) {
      const auto type = session.insert(scope, slot);
      if (type != EffectType::Compressor && type < EffectType::DynamicEq) continue;
      const int count = type == EffectType::Multiband ? 3 : 1;
      for (int band = 0; band < count; ++band)
        result.dynamics.push_back({scope, slot, band, effectKey(type), -120, 0, 0, 0, 0, {}});
    }
  }
  std::unique_ptr<SpectrumAnalysis> spectrum;
  if (options.spectrum >= 0) spectrum = std::make_unique<SpectrumAnalysis>();
  std::unique_ptr<WaveWriter> mix;
  std::array<std::unique_ptr<WaveWriter>, kScopeCount> stems{};
  std::array<std::unique_ptr<WaveWriter>, kMaxTracks> sources{};
  auto routes = [](const std::vector<PlaybackLane>& lanes) {
    return std::any_of(lanes.begin(), lanes.end(), [](const auto& lane) { return lane.ref.index == kOutput; });
  };
  bool grouped = routes(t->lanes) || std::any_of(t->local.begin(), t->local.end(), routes);
  for (uint16_t i = 0; i < session.trackCount(); ++i) grouped |= session.param({i, kOutput}) != 0.f;
  const int channels = grouped ? kScopeCount : kFirstGroup;
  if (!options.analyze) {
    mix = std::make_unique<WaveWriter>(options.output, options.bits, result.frames);
    if (!options.stems.empty())
      for (int i = 0; i < channels; i = nextScope(i, session.trackCount()))
        if (i != kMasterScope)
          stems[i] = std::make_unique<WaveWriter>(options.stems / (scopeKey(i) + ".wav"), 32, result.frames);
    if (!options.sources.empty())
      for (int i = 0; i < session.trackCount(); ++i)
        sources[i] = std::make_unique<WaveWriter>(options.sources / (scopeKey(i) + ".wav"), 32, result.frames);
  }
  auto close = [](FILE* f) { std::fclose(f); };
  std::unique_ptr<FILE, decltype(close)> scratch(nullptr, close);
  if (options.target || options.capOnly) {
    scratch.reset(std::tmpfile());
    check(scratch != nullptr, "cannot create normalization scratch file");
  }
  std::array<float, 2 * kBlockSize> buf{}, tap{};
  // Settle static mute/solo, pan and bypass ramps on silence before frame 0.
  module.process(buf.data(), kBlockSize);
  session.tick();
  // Play into a section from up to four seconds before it, so held notes,
  // delays and reverb are already there as they are in the song.
  const auto preroll = static_cast<int>(std::min<int64_t>(4 * kSampleRate, firstFrame) / static_cast<int64_t>(kBlockSize)) *
                       static_cast<int>(kBlockSize);
  PlayRequest request{options.from, LoopMode::Once, 0, end, false, true};
  request.preroll = preroll;
  session.play(request);
  for (int f = 0; f < preroll; f += static_cast<int>(kBlockSize)) {
    module.process(buf.data(), kBlockSize);
    session.tick();
  }
  ProgrammeMeter meter;
  constexpr int64_t delay = Limiter::kLookahead;
  for (int64_t f = 0; f < result.frames + delay; f += kBlockSize) {
    module.process(buf.data(), kBlockSize);
    const auto reduction = module.status().limiterPeak.load();
    const auto at = f - delay + module.status().limiterPeakOffset.load();
    // Limiter telemetry is the maximum of each audio block. Assign it
    // to the column containing the triggering frame after lookahead.
    if (columns && reduction > 0 && at < result.frames) {
      const auto index = ((std::max<int64_t>(0, at) + 1) * columns - 1) / result.frames;
      auto& col = result.profile.at(static_cast<std::size_t>(index));
      if (reduction > col.reduction) {
        col.reduction = reduction;
        col.limiterAt = location(static_cast<double>(at));
      }
    }
    if (reduction > result.reduction && at < result.frames) {
      result.reduction = reduction;
      result.limiterAt = location(static_cast<double>(at));
    }
    if (f < result.frames) {
      auto count = static_cast<std::size_t>(std::min<int64_t>(kBlockSize, result.frames - f));
      // The control meters represent the end of each 64-frame block.
      // Measure before the master limiter, with no lookahead offset.
      const auto& meters = module.status();
      for (auto& row : result.dynamics) {
        float db = 0;
        if (row.slot < 0)
          db = -meters.duck[row.scope].load(std::memory_order_relaxed);
        else if (session.insert(row.scope, row.slot) == EffectType::Compressor)
          db = -meters.reduction[row.scope][row.slot].load(std::memory_order_relaxed);
        else {
          const auto reading = meters.dynamics[row.scope][row.slot].read();
          row.keyPeak = std::max(row.keyPeak, reading.levels[row.band]);
          db = reading.changes[row.band];
        }
        if (std::abs(db) > std::max(row.cut, row.lift))
          row.where = location(static_cast<double>(f + static_cast<int64_t>(count) - 1));
        row.cut = std::max(row.cut, -db);
        row.lift = std::max(row.lift, db);
        row.mean += static_cast<double>(db) * static_cast<double>(count);
        if (std::abs(db) >= .1f) row.active += static_cast<double>(count);
      }
      for (int i = 0; i < kScopeCount; i = nextScope(i, session.trackCount()))
        if (i != kMasterScope && (i < channels || options.spectrum == i)) {
          module.copyStem(i, tap.data());
          levels[i].add(tap.data(), f, count, i);
          if (options.spectrum == i) spectrum->append(tap.data(), count);
          if (options.tap) options.tap(i, tap.data(), count);
          if (i < kMaxTracks && sources[i]) sources[i]->append(tap.data(), count);
          if (stems[i]) {
            // Source files retain the whole track. Additive stems contain
            // only what reaches the master directly during a route change.
            if (grouped && i < kMaxTracks) module.copyMixStem(i, tap.data());
            stems[i]->append(tap.data(), count);
          }
        }
    }
    const auto start = static_cast<std::size_t>(std::max<int64_t>(0, delay - f));
    const auto n = static_cast<std::size_t>(std::min<int64_t>(kBlockSize, result.frames + delay - f)) - start;
    const float* src = buf.data() + 2 * start;
    if (options.spectrum == kMasterScope) spectrum->append(src, n);
    if (reference) reference->insert(reference->end(), src, src + 2 * n);
    if (options.tap) options.tap(kMasterScope, src, n);
    measureOutput(meter, src, n, !scratch);
    if (scratch) {
      if (std::fwrite(src, 2 * sizeof(float), n, scratch.get()) != n)
        throw std::runtime_error("normalization scratch file full");
    } else if (mix)
      mix->append(src, n);
  }
  std::erase_if(result.dynamics, [&](const auto& r) {
    return r.slot < 0 && r.cut <= 0 && session.param({static_cast<uint16_t>(r.scope), kDuckSource}) < .5f;
  });
  for (auto& row : result.dynamics) {
    row.mean /= static_cast<double>(result.frames);
    row.active /= static_cast<double>(result.frames);
  }
  for (int i = 0; i < channels; i = nextScope(i, session.trackCount()))
    if (i != kMasterScope) {
      const auto& level = levels[i];
      result.levels.push_back(
          {i, level.peak, level.rms(result.frames), level.correlation(), location(static_cast<double>(level.at))});
    }
  auto measure = [&](ProgrammeMeter& current) {
    current.flushPeaks();
    result.integrated = current.integrated();
    result.samplePeak = current.samplePeak();
    result.truePeak = current.truePeak();
    result.sampleAt = location(static_cast<double>(current.samplePeakFrame()));
    result.trueAt = location(current.truePeakFrame());
    result.maxMomentary = current.maxMomentary();
    result.maxShort = current.maxShortTerm();
  };
  measure(meter);
  result.inputIntegrated = result.integrated;
  result.inputPeak = result.truePeak;
  if (result.samplePeak == 0) result.warnings.push_back("Silent output");
  if (scratch) {
    double requested = 0.;
    if (options.target) {
      if (result.integrated <= -100)
        result.warnings.push_back("Too quiet or short for a loudness target");
      else
        requested = *options.target - result.integrated;
    }
    if (result.truePeak > 0) {
      // Leave a tiny margin for float rounding through the second meter pass.
      result.gain = std::min(requested, options.peak - 0.0001 - 20 * std::log10(static_cast<double>(result.truePeak)));
      if (options.target && result.gain < requested - .01) result.warnings.push_back("Gain limited by peak cap");
    }
    check(std::fseek(scratch.get(), 0, SEEK_SET) == 0, "cannot rewind normalization scratch file");
    const float gain = static_cast<float>(std::pow(10., result.gain / 20.));
    ProgrammeMeter normalized;
    for (int64_t f = 0; f < result.frames; f += kBlockSize) {
      auto n = static_cast<std::size_t>(std::min<int64_t>(kBlockSize, result.frames - f));
      if (std::fread(buf.data(), 2 * sizeof(float), n, scratch.get()) != n)
        throw std::runtime_error("scratch read failed");
      for (std::size_t i = 0; i < 2 * n; ++i) buf[i] *= gain;
      measureOutput(normalized, buf.data(), n, true);
      if (mix) mix->append(buf.data(), n);
    }
    measure(normalized);
    result.range = normalized.finalRange();
  } else
    result.range = meter.finalRange();
  if (spectrum) result.spectrum = spectrum->finish(options.spectrum == kMasterScope ? result.gain : 0.);
  if (mix) {
    mix->finish();
    for (auto& writer : stems)
      if (writer) writer->finish();
    for (auto& writer : sources)
      if (writer) writer->finish();
    for (auto& writer : stems)
      if (writer) writer->publish(result.paths);
    for (auto& writer : sources)
      if (writer) writer->publish(result.paths);
    mix->publish(result.paths);
    for (auto& writer : stems)
      if (writer) writer->commit();
    for (auto& writer : sources)
      if (writer) writer->commit();
    mix->commit();
  }
  return result;
}
}  // namespace ion
