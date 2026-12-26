#include "studio/print.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "audio/wave_writer.h"
#include "library/sample_loader.h"
#include "project/session.h"
#include "studio/timing.h"

namespace ion {
namespace {
using nlohmann::json;
namespace fs = std::filesystem;
void check(bool valid, const std::string& message) {
  if (!valid) throw std::invalid_argument(message);
}

bool hasMusic(const Song& song, int track) {
  auto onTrack = [=](const auto& e) { return e.track == track; };
  if (std::any_of(song.clips.begin(), song.clips.end(), onTrack)) return true;
  for (const auto& p : song.patterns) {
    if (std::any_of(p.notes.begin(), p.notes.end(), onTrack) || std::any_of(p.clips.begin(), p.clips.end(), onTrack))
      return true;
  }
  return false;
}

bool automates(const Song& song, int track, const std::string& control) {
  const auto key = scopeKey(track) + "." + control;
  auto matches = [&](const Lane& lane) {
    return lane.enabled && !lane.points.empty() &&
           (control.empty() ? lane.target.starts_with(key) : lane.target == key);
  };
  if (std::any_of(song.lanes.begin(), song.lanes.end(), matches)) return true;
  for (const auto& p : song.patterns)
    if (std::any_of(p.lanes.begin(), p.lanes.end(), matches)) return true;
  return false;
}

bool empty(const Session& s, int track) {
  return s.track(track).engine == EngineType::None && !s.song().midiOut.tracks[track].channel &&
         !hasMusic(s.song(), track) && !automates(s.song(), track, "");
}

PrintPlan layout(const Timeline& t, const PrintSource& source) {
  check(source.from >= 0 && source.end > source.from && source.end <= t.count(),
        "Choose an ordered range inside the song");
  check(source.scope >= 0 && source.scope < kScopeCount, "Choose a track, return, group or master");
  check(!printTapKey(source.tap).empty() && (source.tap == PrintTap::Post || source.scope < kMaxTracks),
        "Instrument and dry taps need a track");
  check(source.tail >= 0 && source.tail <= 60, "Tail must be 0–60 seconds");
  PrintPlan p;
  p.from = t.frameAt(source.from);
  p.frames = t.frameAt(source.end) - p.from + std::llround(source.tail * kSampleRate);
  check(p.frames > 0 && p.frames <= static_cast<int64_t>(SampleLoader::kMaxSeconds * kSampleRate),
        "Use a shorter range · maximum 15 minutes including tail");
  p.available = std::min(p.frames, t.duration() - p.from);
  p.length = t.rowAt(p.from + p.available) - source.from;
  return p;
}

Clip clipFor(const PrintPlan& p, const PrintSource& source, const PrintTarget& target, const std::string& file) {
  Clip clip;
  clip.file = file;
  clip.track = target.track;
  clip.row = source.from;
  clip.length = p.length;
  clip.fadeIn = clip.fadeOut = 0;
  return clip;
}
EngineType device(const PrintTarget& t) {
  return t.kind == PrintTo::Sampler ? EngineType::Sampler : EngineType::Drum;
}
void projectFolder(const fs::path& root, const std::string& folder) {
  check(!fs::is_symlink(root) && !fs::is_symlink(root / folder), "Choose a project without a linked print folder");
}
}  // namespace

std::string printTapKey(PrintTap tap) {
  switch (tap) {
    case PrintTap::Dry:
      return "dry";
    case PrintTap::Instrument:
      return "instrument";
    case PrintTap::Post:
      return "post";
  }
  return {};
}
std::string printTargetKey(PrintTo target) {
  switch (target) {
    case PrintTo::Clip:
      return "clip";
    case PrintTo::File:
      return "file";
    case PrintTo::Sampler:
      return "sampler";
    case PrintTo::Drum:
      return "drum";
  }
  return {};
}
int availablePrintTrack(const Session& session, int source) {
  for (int i = 0; i < session.trackCount(); ++i)
    if (i != source && empty(session, i)) return i;
  return -1;
}

PrintPlan planPrint(const Session& s, const PrintSource& source, const PrintTarget& target,
                    std::optional<int64_t> capturedFrames) {
  PrintPlan plan;
  if (!capturedFrames) {
    plan = layout(*compileTiming(s.song()), source);
  } else {
    // When transferring audio from another version, the destination may
    // have a different tempo map, song length and set of free strips.
    check(source.scope >= 0 && source.scope < kScopeCount, "Invalid source");
    plan.frames = *capturedFrames;
    check(plan.frames > 0 && plan.frames <= static_cast<int64_t>(SampleLoader::kMaxSeconds * kSampleRate),
          "Invalid print duration");
    if (target.kind == PrintTo::Clip) {
      auto t = compileTiming(s.song());
      check(source.from >= 0 && source.from < t->count(), "First row outside saved project · use file only");
      plan.from = t->frameAt(source.from);
      plan.available = std::min(plan.frames, t->duration() - plan.from);
      plan.length = t->rowAt(plan.from + plan.available) - source.from;
    }
  }
  if (isTrack(source.scope)) requireTrack(source.scope, s.trackCount());
  auto& warn = plan.warnings;
  auto kind = target.kind;
  check(!printTargetKey(kind).empty(), "Choose Clip, Sampler, Drum or File");
  check(!target.layer || kind == PrintTo::Clip, "Layer only applies to audio clips");
  check(!target.muteSource || (kind == PrintTo::Clip && source.scope < kMaxTracks && source.scope != target.track),
        "Mute source needs a clip on another strip");
  check(kind == PrintTo::Drum || target.pad == 0, "Only drum strips have a pad selector");
  if (source.scope < kMaxTracks && s.song().midiOut.tracks[source.scope].channel)
    warn.push_back("External MIDI instruments need a recorded audio return");
  if (kind == PrintTo::File) return plan;
  int t = target.track;
  requireTrack(t, s.trackCount());
  const auto& strip = s.track(t);
  if (kind == PrintTo::Clip) {
    check(s.song().clips.size() < kMaxSongClips, "Song clip limit reached");
    check(target.layer || empty(s, t), "Destination is in use · choose a free strip or enable Layer");
    if (plan.available < plan.frames) warn.push_back("WAV extends beyond the last song row");
    if (target.muteSource) {
      check(!automates(s.song(), source.scope, "mute"),
            "Source mute is automated · layer the clip or edit the lane first");
      warn.push_back("Mute applies to the whole source strip");
      if (source.tap != PrintTap::Post) warn.push_back("A dry copy leaves out source strip processing");
    } else
      warn.push_back("Clip plays alongside the original");
    if (source.scope == kMasterScope) warn.push_back("This clip passes through the master twice");
    if (source.scope < kMaxTracks && source.tap == PrintTap::Post)
      warn.push_back("Post excludes groups and shared returns");
  } else {
    check(target.pad >= 0 && target.pad < DrumEngine::kPads, "Choose pad 1–16");
    check(strip.engine == device(target) || empty(s, t), "Choose an empty strip or the matching instrument");
    check(strip.pads[target.pad].sample.empty(), "Destination already has a sample");
  }
  if (s.param({static_cast<uint16_t>(t), kMute}) > .5f) warn.push_back("Destination is muted");
  if (automates(s.song(), t, "")) warn.push_back("Destination has automation");
  return plan;
}

ReferenceAudio makePrint(Module& module, Session& session, const PrintSource& source) {
  // As in an export, instruments play themselves and ring out.
  struct Live {
    Session& session;
    ~Live() { session.playFrozen(true); }
  } live{session};
  session.playFrozen(false);
  check(session.waitForSamples(60000), "Timed out loading audio");
  auto t = session.timeline(session.song());
  auto plan = layout(*t, source);
  ReferenceAudio out;
  out.from = source.from;
  out.end = source.end;
  if (!t->warnings.empty()) out.warning = t->warnings.front();
  // An incomplete bounce followed by "mute source" could silence part
  // of the song. Refuse missing material inside the selected audio range.
  if (source.tap != PrintTap::Instrument) {
    const int start = source.preroll ? 0 : source.from;
    auto verify = [&](const Clip& c, int first) {
      if (source.scope < kMaxTracks && source.scope != c.track) return;
      const double begin = first + c.row;
      if (begin < source.end && begin + c.length > start && !session.clipSample(c.file))
        throw std::runtime_error("Missing clip · " + c.file);
    };
    for (const auto& clip : session.song().clips) verify(clip, 0);
    for (int first = 0; first < source.end; first = t->rows[first].end)
      for (const auto& clip : session.song().patterns[t->rows[first].pattern].clips) verify(clip, first);
  }
  for (int track = 0; track < session.trackCount(); ++track) {
    if (source.scope < kMaxTracks && track != source.scope) continue;
    for (int i = 0; i < DrumEngine::kPads; ++i)
      if (session.padStatus(track, i) == Session::PadStatus::Failed)
        throw std::runtime_error("Missing sample · " + session.padError(track, i));
  }
  const bool master = source.scope == kMasterScope;
  const bool input = source.tap != PrintTap::Post;
  Module::DryTap dry{source.scope, source.tap == PrintTap::Instrument};
  struct Reset {
    Module& module;
    ~Reset() { module.offlineInput(nullptr); }
  } reset{module};
  if (input) module.offlineInput(&dry);
  // One instrument by itself has nothing to share among processors.
  int instruments = 0;
  for (int i = 0; i < session.trackCount(); ++i) instruments += session.track(i).engine != EngineType::None;
  std::optional<Module::Offline> processors;
  if (instruments > 1) processors.emplace(module);
  std::array<float, 2 * kBlockSize> audio{}, stem{};
  ProgrammeMeter meter;
  out.stereo.reserve(static_cast<size_t>(plan.frames) * 2);
  module.process(audio.data(), kBlockSize);
  session.tick();
  session.play({source.preroll ? 0 : source.from, LoopMode::Once, 0, source.end, false, true});
  const int64_t first = (source.preroll ? plan.from : 0) + (master ? Limiter::kLookahead : 0);
  const int64_t end = first + plan.frames;
  for (int64_t f = 0; f < end; f += kBlockSize) {
    module.process(audio.data(), kBlockSize);
    if (f + static_cast<int64_t>(kBlockSize) <= first) continue;
    if (!master && !input) module.copyStem(source.scope, stem.data());
    const float* signal = master ? audio.data() : input ? dry.stereo.data() : stem.data();
    const auto start = static_cast<int>(std::max<int64_t>(0, first - f));
    const auto stop = static_cast<int>(std::min<int64_t>(kBlockSize, end - f));
    for (int i = start; i < stop; ++i) {
      float l = signal[2 * i], r = signal[2 * i + 1];
      if (!std::isfinite(l) || !std::isfinite(r)) throw std::runtime_error("Non-finite print audio");
      meter.push(l, r);
      out.stereo.push_back(l);
      out.stereo.push_back(r);
    }
  }
  meter.flushPeaks();
  out.peak = meter.samplePeak();
  out.loudness = meter.integrated();
  check(out.frames() == static_cast<size_t>(plan.frames), "Incomplete print");
  if (out.peak == 0)
    throw std::runtime_error(out.warning.empty() ? "Silent print · check notes, samples, mute and solo" : out.warning);
  return out;
}

PrintFile::PrintFile(const fs::path& project, const PrintSource& source, const ReferenceAudio& audio,
                     const std::atomic<bool>* cancel, std::string folder)
    : project_(project), folder_(std::move(folder)) {
  check(!project.empty() && source.scope >= 0 && source.scope < kScopeCount && !printTapKey(source.tap).empty(),
        "Choose a project and print source");
  check(audio.frames() > 0 && audio.frames() <= static_cast<size_t>(SampleLoader::kMaxSeconds * kSampleRate) &&
            audio.stereo.size() == 2 * audio.frames() && audio.from == source.from && audio.end == source.end,
        "Invalid print audio");
  projectFolder(project_, folder_);
  fs::create_directories(project_ / folder_);
  projectFolder(project_, folder_);
  name_ = scopeKey(source.scope) + "-" + printTapKey(source.tap) + "-" + std::to_string(source.from) + "-" +
          std::to_string(source.end);
  writer_ = std::make_unique<WaveWriter>(project_ / folder_ / (name_ + ".wav"), 32,
                                         static_cast<int64_t>(audio.frames()), WaveWriter::Name::SelectAfterWrite);
  for (size_t i = 0; i < audio.frames(); i += 32768) {
    if (cancel && cancel->load()) throw std::runtime_error("Print cancelled");
    writer_->append(audio.stereo.data() + 2 * i, std::min<size_t>(32768, audio.frames() - i));
  }
  writer_->finish();
}
PrintFile::~PrintFile() = default;
void PrintFile::commit() noexcept {
  writer_->commit();
}
std::string PrintFile::publish() {
  projectFolder(project_, folder_);
  for (int i = 1; i <= 10000; ++i) {
    auto path = folder_ + "/" + name_ + (i == 1 ? "" : "-" + std::to_string(i)) + ".wav";
    if (writer_->publishAs(project_ / path)) return path;
  }
  throw std::runtime_error("No free print filename");
}

json printEdit(const PrintPlan& p, const PrintSource& source, const PrintTarget& target, const std::string& file) {
  json edit = json::object();
  if (target.kind == PrintTo::File) return edit;
  check(!file.empty(), "Choose a print file");
  if (target.kind == PrintTo::Clip) {
    auto temp = Song::scratch();
    temp.clips.push_back(clipFor(p, source, target, file));
    auto clips = writeSong(temp).at("clips");
    edit["ops"] = json::array({{{"op", "clips"}, {"scope", "song"}, {"items", std::move(clips)}}});
    if (target.muteSource) edit["params"][scopeKey(source.scope) + ".mute"] = 1;
  } else {
    json samples = json::array({{{"pad", target.pad + 1}, {"file", file}}});
    edit["tracks"] = json::array(
        {{{"track", target.track + 1}, {"engine", engineKey(device(target))}, {"samples", std::move(samples)}}});
  }
  return edit;
}

void placePrint(Session& s, const PrintSource& source, const PrintTarget& target, const std::string& file) {
  auto p = planPrint(s, source, target);
  check(fs::is_regular_file(s.resolveSample(file)), "Print file is missing");
  if (target.kind == PrintTo::File) return;
  if (target.kind == PrintTo::Clip) {
    auto song = s.song();
    song.clips.push_back(clipFor(p, source, target, file));
    std::string error;
    if (!s.setSong(std::move(song), "Print · " + scopeKey(source.scope) + " → " + scopeKey(target.track), error))
      throw std::runtime_error(error);
    if (target.muteSource) s.setParam({static_cast<uint16_t>(source.scope), kMute}, 1.f);
  } else {
    if (s.track(target.track).engine != device(target)) s.setEngine(target.track, device(target));
    s.setPadSample(target.track, target.pad, file);
  }
}
}  // namespace ion
