// Session: resampling (HANDOFF §7.6, DECISIONS D-51 to D-53). Takes come back
// from the audio thread in tick(); here they're trimmed, written as WAV +
// sidecar, and sent to the library, a sampler track or drum pads.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <nlohmann/json.hpp>
#include <utility>

#include "audio/stream_take.h"
#include "audio/wave_writer.h"
#include "core/version.h"
#include "engine/drum/drum_engine.h"
#include "engine/sampler/sampler_engine.h"
#include "project/pass_files.h"
#include "project/session.h"
#include "studio/clip_edit.h"

namespace ion {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr int64_t kMinTakeFrames = 480;                   // 10 ms
constexpr double kFreeSeconds = 180;                      // "until stopped" runs out after 3 minutes
constexpr double kSlowestBpm = 20;                        // room for a synced take down to this tempo
constexpr int64_t kSliceFadeIn = 24, kSliceFadeOut = 96;  // 0.5 ms, 2 ms

std::string nowIso() {
  const std::time_t t = std::time(nullptr);
  char buf[32];
  std::tm local{};
  localtime_r(&t, &local);
  std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &local);
  return buf;
}

ParamRef mixer(int scope, int index) {
  return {static_cast<uint16_t>(scope), static_cast<uint16_t>(index)};
}

// "E.PIANO 1" → "e.piano-1": safe in a file name, readable in a list.
std::string slug(const std::string& s) {
  std::string out;
  for (char c : s) {
    const auto u = static_cast<unsigned char>(c);
    if (std::isalnum(u) || c == '.' || c == '_')
      out += static_cast<char>(std::tolower(u));
    else if (!out.empty() && out.back() != '-')
      out += '-';
  }
  while (!out.empty() && (out.back() == '-' || out.back() == '.')) out.pop_back();
  while (!out.empty() && (out.front() == '-' || out.front() == '.')) out.erase(out.begin());
  return out;
}

std::string tracksText(const std::bitset<kMaxTracks>& bits, const char* joiner) {
  std::string out;
  for (std::size_t t = 0; t < bits.size(); ++t)
    if (bits[t]) out += (out.empty() ? "" : joiner) + std::to_string(t + 1);
  return out;
}

void writeStereo(WaveWriter& file, const float* l, const float* r, int64_t frames, int64_t fadeIn = 0,
                 int64_t fadeOut = 0) {
  constexpr int64_t chunk = 4096;
  std::array<float, 2 * chunk> stereo;
  for (int64_t base = 0; base < frames; base += chunk) {
    const auto count = std::min(chunk, frames - base);
    for (int64_t i = 0; i < count; ++i) {
      const auto at = base + i;
      float g = 1;
      if (at < fadeIn) g = static_cast<float>(at) / static_cast<float>(fadeIn);
      if (frames - 1 - at < fadeOut) g = std::min(g, static_cast<float>(frames - 1 - at) / static_cast<float>(fadeOut));
      stereo[2 * i] = l[at] * g;
      stereo[2 * i + 1] = r[at] * g;
    }
    file.append(stereo.data(), static_cast<std::size_t>(count));
  }
  file.finish();
}

void ensureFolder(const fs::path& path) {
  fs::create_directories(path);
  if (!fs::is_directory(fs::symlink_status(path)))
    throw std::runtime_error("Choose a project without a linked " + path.filename().string() + " folder");
}

// Several sessions may finish takes of the same source simultaneously.
// The exclusive WAV publication is the reservation for its whole family.
fs::path publishTake(const fs::path& dir, const std::string& base, const Take& take, int64_t frames) {
  ensureFolder(dir);
  std::unique_ptr<WaveWriter> offline;
  if (!take.stream) {
    offline = std::make_unique<WaveWriter>(dir / (base + ".wav"), 32, frames, WaveWriter::Name::SelectAfterWrite);
    writeStereo(*offline, take.left.data(), take.right.data(), frames);
  }
  auto& writer = take.stream ? take.stream->finish(frames) : *offline;
  for (int k = 1; k <= 100000; ++k) {
    const auto stem = k == 1 ? base : base + "-" + std::to_string(k);
    if (fs::exists(fs::symlink_status(dir / (stem + ".json"))) || fs::exists(fs::symlink_status(dir / stem))) continue;
    const fs::path path = dir / (stem + ".wav");
    if (!writer.publishAs(path)) continue;
    writer.commit();
    return path;
  }
  throw std::runtime_error("too many recordings with the same name");
}

std::string barsText(int bars) {
  return std::to_string(bars) + (bars == 1 ? " bar" : " bars");
}

}  // namespace

fs::path Session::recordingsDir() const {
  return name_.empty() ? fs::path() : paths_.projectDir(name_) / "recordings";
}

Session::RecState Session::recState() const {
  if (take_) {
    switch (take_->state.load(std::memory_order_acquire)) {
      case Take::State::Armed:
        return RecState::Armed;
      case Take::State::Recording:
        return RecState::Recording;
      default:
        break;  // finished: tick() picks it up
    }
  }
  return review_ ? RecState::Review : RecState::Idle;
}

bool Session::canRecord(std::string& error) const {
  if (take_) {
    error = "already recording";
    return false;
  }
  if (review_) {
    error = "the last take is waiting: ⏎ puts its slices on pads, Esc keeps just the recording";
    return false;
  }
  if (name_.empty()) {
    error = "the project has no name";
    return false;
  }
  if (rec_.source == RecSource::Tracks) {
    if (rec_.tracks.none()) {
      error = "choose the tracks to record (⏎ on the tracks row)";
      return false;
    }
    bool any = false;
    for (int t = 0; t < trackCount(); ++t)
      any |= rec_.tracks[static_cast<std::size_t>(t)] && tracks_[static_cast<std::size_t>(t)].engine != EngineType::None;
    for (const auto& a : song().clips)
      if (rec_.tracks[static_cast<std::size_t>(a.track)]) any = true;
    for (const auto& p : song().patterns)
      for (const auto& a : p.clips)
        if (rec_.tracks[static_cast<std::size_t>(a.track)]) any = true;
    if (!any) {
      error = rec_.tracks.count() == 1 ? "track " + tracksText(rec_.tracks, "") + " is empty"
                                           : "tracks " + tracksText(rec_.tracks, " and ") + " are empty";
      return false;
    }
  }
  return true;
}

bool Session::armPunch(Punch range, std::string& error) {
  if (!canRecord(error)) return false;
  try {
    if (followsClock()) throw std::invalid_argument("Punch uses the internal transport · F10 switches off MIDI sync");
    if (samplesLoading() > 0) throw std::invalid_argument("Waiting for audio files to load");
    if (range.first < 0 || range.end <= range.first || range.end > song().totalRows() || range.track < 0 ||
        range.track >= kMaxTracks || range.leadBars < 0 || range.leadBars > 8)
      throw std::invalid_argument("Choose valid punch rows, track and lead-in");
    auto backing = song();
    if (range.replace) clearSongAudio(backing, range.track, range.first, range.end);
    auto plan = timeline(backing);
    // Check that the eventual insertion will fit, including any split edges.
    backing.clips.push_back({"punch.wav", range.track, double(range.first), double(range.end - range.first)});
    normalizeSong(backing);
    const auto start = std::max(0, range.first - range.leadBars * song().rowsPerBeat * song().beatsPerBar);
    const auto frames = plan->frameAt(range.end) - plan->frameAt(range.first);
    if (frames < kMinTakeFrames || frames > static_cast<int64_t>(SampleLoader::kMaxSeconds * kSampleRate))
      throw std::invalid_argument("Punch length must be 10 ms to 15 minutes");
    auto t = std::make_unique<Take>();
    t->source = rec_.source;
    t->tracks = rec_.source == RecSource::Tracks ? rec_.tracks : 0;
    t->tap = rec_.tap;
    t->synced = false;
    t->bars = 0;
    t->bpm = plan->rows[range.first].bpm;
    t->beatsPerBar = song().beatsPerBar;
    t->punch = range;
    t->punchSong = songVersion();
    t->leadFrames = plan->frameAt(range.first) - plan->frameAt(start);
    t->capacity = frames;
    ensureFolder(recordingsDir());
    t->stream = std::make_shared<StreamTake>(recordingsDir() / "punch.wav", frames);
    stopPreview();
    publishTimeline(std::move(plan));
    // A replacement has temporarily cleared the destination from monitoring.
    // Always restore the current arrangement after stop or cancellation.
    previewTimeline_ = false;
    timelineDirty_ = true;
    Command c;
    c.type = Command::Type::Record;
    c.play = {start, LoopMode::Once, start, range.end};
    c.take = t.get();
    take_ = std::move(t);
    send(c);
    return true;
  } catch (const std::exception& ex) {
    error = ex.what();
    return false;
  }
}

bool Session::armPasses(int first, int end, int track, int count, int lead, std::string& error) {
  if (!canRecord(error)) return false;
  try {
    if (first < 0 || end <= first || end > song().totalRows() || end - first > kMaxRows)
      throw std::invalid_argument("Select a range in one pattern");
    if (count < 1 || count > kMaxPasses || lead < 0 || lead > 2)
      throw std::invalid_argument("Choose 1–16 takes and 0–2 rehearsal loops");
    if (followsClock()) throw std::invalid_argument("Loop recording uses tracker time · F10 switches off MIDI sync");
    if (samplesLoading() > 0) throw std::invalid_argument("Waiting for audio files to load");
    auto plan = timeline(song());
    const auto grid = compGrid(*plan, first, track, end - first);
    const auto& r = plan->rows[first];
    const auto span = grid.at.back();
    if (span * count > int64_t{kMaxPassSeconds} * kSampleRate)
      throw std::invalid_argument("Over three minutes · choose fewer passes or a shorter range");
    auto t = std::make_unique<Take>();
    t->source = rec_.source;
    t->tracks = rec_.source == RecSource::Tracks ? rec_.tracks : 0;
    t->tap = rec_.tap;
    t->synced = false;
    t->bars = 0;
    t->bpm = r.bpm;
    t->beatsPerBar = song().beatsPerBar;
    t->passCount.store(count);
    t->leadCycles = lead;
    t->passFrames = span;
    t->capacity = span * count;
    t->left.assign(static_cast<size_t>(t->capacity), 0.f);
    t->right.assign(static_cast<size_t>(t->capacity), 0.f);
    armedPasses_ = {"", song().patterns[r.pattern].id, r.row, track, end - first, count, span};
    lastPasses_.reset();
    stopPreview();
    publishTimeline(std::move(plan));
    timelineDirty_ = previewTimeline_ = false;
    Command c;
    c.type = Command::Type::Record;
    c.play = {first, LoopMode::Range, first, end};
    c.play.cycles = lead + count;
    c.take = t.get();
    take_ = std::move(t);
    send(c);
    return true;
  } catch (const std::exception& ex) {
    error = ex.what();
    return false;
  }
}

bool Session::arm(std::string& error) {
  if (!canRecord(error)) return false;
  auto t = std::make_unique<Take>();
  t->source = rec_.source;
  t->tracks = rec_.source == RecSource::Tracks ? rec_.tracks : 0;
  t->tap = rec_.tap;
  t->synced = rec_.synced;
  t->bars = std::clamp(rec_.bars, 0, 16);
  t->beatsPerBar = song().beatsPerBar;
  t->bpm = song().bpm;
  // Room for the take, allocated (and zeroed) here so the audio thread never faults pages in.
  const double seconds = t->bars > 0 ? t->bars * t->beatsPerBar * 60.0 / kSlowestBpm : kFreeSeconds;
  t->capacity = static_cast<int64_t>(seconds * kSampleRate) + 8192;
  t->left.assign(static_cast<std::size_t>(t->capacity), 0.0f);
  t->right.assign(static_cast<std::size_t>(t->capacity), 0.0f);
  if (t->synced) {
    const int bars = t->bars > 0 ? t->bars : static_cast<int>(std::ceil(kFreeSeconds * 400 / (60 * t->beatsPerBar)));
    t->ticks.assign(static_cast<std::size_t>(bars * t->ticksPerBar() + 2), 0);
  }
  Command c;
  c.type = Command::Type::Record;
  c.take = t.get();
  take_ = std::move(t);
  send(c);
  return true;
}

void Session::stopTake() {
  if (!take_) return;
  Command c;
  c.type = Command::Type::StopRecord;
  send(c);
}

void Session::cancelTake() {
  if (!take_) return;
  Command c;
  c.type = Command::Type::CancelRecord;
  send(c);
}

std::string Session::soundSlug(int t) const {
  const TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  std::string s;
  if (tr.engine == EngineType::Fm && tr.hasVoice)
    s = syx::name(tr.voice);
  else if (tr.engine == EngineType::Drum)
    s = tr.kit;
  else if (tr.engine == EngineType::Sampler && !tr.pads[0].sample.empty())
    s = fs::path(tr.pads[0].sample).stem().string();
  s = slug(s);
  return s.empty() ? "track" + std::to_string(t + 1) : s;
}

void Session::finishTake(Take* done) {
  if (!take_ || take_.get() != done) return;  // not ours (can't happen): leave it alone
  const std::unique_ptr<Take> take = std::move(take_);
  if (std::exchange(takeAbandoned_, false)) return;
  if (take->state.load(std::memory_order_acquire) == Take::State::Cancelled) {
    message_ = "take cancelled";
    return;
  }

  // The length. A synced take is trimmed to whole bars as the clock measured
  // them over the whole take (a least-squares line through every tick), so a
  // loop is exactly as long as the bars it holds, whatever the jitter on any one tick.
  int64_t frames = take->frames.load(std::memory_order_acquire);
  int bars = 0;
  double tempo = 0;
  const bool passes = take->passFrames > 0;
  if (passes) {
    armedPasses_.count = std::min(take->passCount.load(), static_cast<int>(frames / take->passFrames));
    if (armedPasses_.count <= 0) {
      message_ = "Stopped before the first complete take · nothing kept";
      return;
    }
    frames = armedPasses_.count * take->passFrames;
    tempo = take->bpm;
  } else if (take->synced) {
    const int ticks = take->tickCount.load(std::memory_order_acquire);
    int b = std::min(take->targetBars.load(), (ticks - 1) / take->ticksPerBar());
    while (b > 0 && take->ticks[static_cast<std::size_t>(b * take->ticksPerBar())] > frames) --b;
    if (b <= 0) {
      message_ = "the clock stopped before a whole bar was recorded: nothing kept";
      return;
    }
    const int n = b * take->ticksPerBar() + 1;
    double mx = (n - 1) / 2.0, my = 0;
    for (int i = 0; i < n; ++i) my += static_cast<double>(take->ticks[static_cast<std::size_t>(i)]);
    my /= n;
    double sxy = 0, sxx = 0;
    for (int i = 0; i < n; ++i) {
      sxy += (i - mx) * (static_cast<double>(take->ticks[static_cast<std::size_t>(i)]) - my);
      sxx += (i - mx) * (i - mx);
    }
    // Tracker tempo changes are intentional. Use the exact last boundary.
    // The external clock gets a linear fit to average out USB timing jitter.
    const double perTick =
        take->trackerClock ? static_cast<double>(take->ticks[static_cast<std::size_t>(n - 1)]) / (n - 1) : sxy / sxx;
    frames = std::min(frames, static_cast<int64_t>(std::llround(perTick * (n - 1))));
    tempo = 60.0 * kSampleRate / (perTick * 24);
    bars = b;
  } else if (take->bars > 0 && !take->cutShort) {
    bars = take->bars;
    tempo = take->bpm;
  }
  if (!passes && frames < kMinTakeFrames) {
    message_ = "the take was too short to keep";
    return;
  }
  tempo = std::round(tempo * 100) / 100;

  // A name from what was recorded, its tempo and length: "e.piano-1_124bpm_4bar".
  std::string what = take->source == RecSource::Input    ? "input"
                     : take->source == RecSource::Master ? "mix"
                     : take->tracks.count() == 1         ? soundSlug(static_cast<int>(take->tracks._Find_first()))
                                                         : "tracks-" + tracksText(take->tracks, "-");
  char tail[48];
  if (take->stream)
    std::snprintf(tail, sizeof tail, "_punch_%d-%d", take->punch.first, take->punch.end);
  else if (passes)
    std::snprintf(tail, sizeof tail, "_%dtakes_%drows", armedPasses_.count, armedPasses_.rows);
  else if (bars > 0)
    std::snprintf(tail, sizeof tail, "_%gbpm_%dbar", std::round(tempo * 10) / 10, bars);
  else
    std::snprintf(tail, sizeof tail, "_%.1fs", static_cast<double>(frames) / kSampleRate);
  fs::path file;
  try {
    // Leave room for the timing suffix, a disambiguator and extension
    // even when the sampler source already had a 255-byte name.
    file = publishTake(recordingsDir(), what.substr(0, 180) + tail, *take, frames);
  } catch (const std::exception& ex) {
    message_ = std::string("recording not saved: ") + ex.what();
    return;
  }
  const auto stem = file.stem().string();
  std::string error;
  const std::string sources = take->source == RecSource::Input    ? "input"
                              : take->source == RecSource::Master ? "master"
                              : take->tracks.count() == 1     ? "track " + tracksText(take->tracks, "")
                                                                  : "tracks " + tracksText(take->tracks, " + ");
  json side;
  side["ion_recording"] = 1;
  side["tempo"] = tempo;
  side["bars"] = bars;
  side["beats_per_bar"] = take->beatsPerBar;
  side["clock"] = take->stream ? "tracker" : !take->synced ? "now" : take->trackerClock ? "tracker" : "midi";
  if (take->stream) {
    side["punch"] = {{"from", take->punch.first},        {"end", take->punch.end},
                     {"track", take->punch.track + 1},   {"lead_frames", take->leadFrames},
                     {"replace", take->punch.replace},   {"complete", frames == take->capacity},
                     {"disk_overrun", take->diskOverrun}};
  }
  side["sources"] = sources;
  if (take->source == RecSource::Input) side["input_gap_frames"] = take->inputGaps;
  side["recorded_at"] = nowIso();
  side["frames"] = frames;
  side["sample_rate"] = kSampleRate;
  side["synced"] = take->synced;
  if (take->synced) side["start_bar"] = take->startBar + 1;
  if (take->source == RecSource::Tracks) side["tap"] = take->tap == RecTap::Post ? "post-fx" : "pre-fx";
  side["saved_by"] = versionLine();
  // What made it, so a bounced track can be rebuilt: the source tracks (all of them for the master).
  json settings = json::array();
  for (int t = 0; t < trackCount(); ++t) {
    const bool src = take->source == RecSource::Master ? tracks_[static_cast<std::size_t>(t)].engine != EngineType::None
                                                       : take->tracks[static_cast<std::size_t>(t)];
    if (src) settings.push_back(trackJson(t));
  }
  side["settings"] = settings;
  const fs::path sidecar = sidecarPath(file);

  if (passes) {
    // The take stays in the project library until an explicit comp is
    // applied. Leave the song, mute states and instrument choices alone.
    armedPasses_.file = "recordings/" + stem + ".wav";
    side["passes"] = passMetadata(armedPasses_);
    side["sent_to"] = "takes";
    side["clock"] = "tracker";
    side["synced"] = true;
    side["lead_cycles"] = take->leadCycles;
    if (!writeNewFileAtomic(sidecar, side.dump(2) + "\n", error)) {
      message_ = "Recording kept in library · could not write take metadata: " + error;
      return;
    }
    lastPasses_ = armedPasses_;
    message_ = "Kept " + std::to_string(armedPasses_.count) + " complete " +
               (armedPasses_.count == 1 ? "take" : "takes") + " · R then t to edit";
    if (take->inputGaps) message_ += " · input lost " + std::to_string(take->inputGaps) + " frames";
    return;
  }
  if (take->stream) {
    const auto& p = take->punch;
    std::string why;
    if (take->diskOverrun)
      why = "Disk queue full";
    else if (take->cutShort || frames != take->capacity)
      why = "Punch stopped early";
    else if (take->inputGaps)
      why = "Input gaps · " + std::to_string(take->inputGaps) + " frames";
    else if (take->punchSong != songVersion())
      why = "Song changed while recording";
    if (why.empty()) {
      auto next = song();
      try {
        if (p.replace) clearSongAudio(next, p.track, p.first, p.end);
        next.clips.push_back(
            {"recordings/" + file.filename().string(), p.track, double(p.first), double(p.end - p.first)});
        if (!setSong(std::move(next), "Punch recording", error))
          why = error;
        else {
          message_ = "Recorded song rows " + std::to_string(p.first) + "–" + std::to_string(p.end) + " on track " +
                     std::to_string(p.track + 1) + " · D edits · Ctrl+Z undoes";
          side["sent_to"] = "song clip · track " + std::to_string(p.track + 1);
        }
      } catch (const std::exception& ex) {
        why = ex.what();
      }
    }
    if (!why.empty()) {
      message_ = why + " · previous clips intact · kept in recordings";
      side["sent_to"] = "library";
    }
    if (!writeNewFileAtomic(sidecar, side.dump(2) + "\n", error)) message_ += " · metadata error: " + error;
    return;
  }
  editLabel("take " + stem);

  const RecSetup::Dest dest = rec_.dest;
  const int dt = std::clamp(rec_.destTrack, 0, trackCount() - 1);
  // Mute what was recorded, except a track that's about to play the recording.
  if (rec_.muteSources && take->source == RecSource::Tracks)
    for (int t = 0; t < trackCount(); ++t) {
      if (!take->tracks[static_cast<std::size_t>(t)] || (dest != RecSetup::Dest::Library && t == dt)) continue;
      const ParamRef m = mixer(t, kMute);
      if (param(m) < 0.5f) setParam(m, 1);
    }

  const std::string stored = "recordings/" + stem + ".wav";
  std::string sentTo = "library";
  char secs[24];
  std::snprintf(secs, sizeof secs, "%.1f s", static_cast<double>(frames) / kSampleRate);
  const std::string len = bars > 0 ? barsText(bars) : std::string(secs);
  if (dest == RecSetup::Dest::Clip || dest == RecSetup::Dest::SongClip) {
    auto next = song();
    const bool whole = dest == RecSetup::Dest::SongClip;
    const int index = next.index(rec_.clipPattern);
    const int row = whole ? rec_.clipAbsolute : rec_.clipRow;
    const int rows = whole ? next.totalRows() : index >= 0 ? next.patterns[index].rows : 0;
    if (row >= 0 && row < rows) {
      auto& clips = whole ? next.clips : next.patterns[index].clips;
      clips.push_back({stored, dt, static_cast<double>(row), static_cast<double>(rows - row)});
      if (setSong(std::move(next), "Recorded clip", error)) {
        sentTo = std::string(whole ? "song clip" : "clip") + " · track " + std::to_string(dt + 1);
        message_ = "Recorded " + stem + " → " + (whole ? "song" : rec_.clipPattern) + " row " + std::to_string(row) +
                   (whole ? " · D song clips" : " · D pattern clips");
      } else
        message_ = "Kept recording, couldn't place clip: " + error;
    } else
      message_ = "Timeline changed · recording kept in library";
  } else if (dest == RecSetup::Dest::Sampler) {
    sendToSampler(dt, stored);
    sentTo = "sampler · track " + std::to_string(dt + 1);
    message_ = "recorded " + stem + " (" + len + ") → sampler on track " + std::to_string(dt + 1) + ", looped, root C3";
  } else if (dest == RecSetup::Dest::Drum) {
    SliceReview r;
    r.file = file;
    r.sample = makeSample(take->left.data(), take->right.data(), frames, file);
    r.tempo = tempo;
    r.bars = bars;
    r.track = dt;
    r.firstPad = std::clamp(rec_.firstPad, 0, DrumEngine::kPads - 1);
    std::vector<float> mono(static_cast<std::size_t>(frames));
    for (int64_t i = 0; i < frames; ++i)
      mono[static_cast<std::size_t>(i)] =
          0.5f * (take->left[static_cast<std::size_t>(i)] + take->right[static_cast<std::size_t>(i)]);
    switch (rec_.slice) {
      case SliceMode::Equal:
        r.slices = equalSlices(frames, std::min(rec_.sliceCount, r.maxSlices()));
        break;
      // Beats are a grid only when the take started on a downbeat; a take started by hand finds its own.
      case SliceMode::Chords:
        r.slices = chordSlices(mono, take->synced && tempo > 0 ? 60.0 * kSampleRate / tempo : 0, r.maxSlices());
        break;
      case SliceMode::Transients:
        r.slices = transientSlices(mono, r.maxSlices());
        break;
    }
    const int n = static_cast<int>(r.slices.size());
    review_ = std::move(r);
    sentTo = "library (slicing)";
    message_ = "recorded " + stem + " (" + len + "): " + std::to_string(n) + (n == 1 ? " slice" : " slices") +
               " · check them, then ⏎ puts them on pads";
  } else {
    message_ = "recorded " + stem + " (" + len + ") into the project's recordings";
  }
  if (take->inputGaps) message_ += " · input dropped " + std::to_string(take->inputGaps) + " frames";
  side["sent_to"] = sentTo;
  auto metadata = side.dump(2) + "\n";
  if (!writeNewFileAtomic(sidecar, metadata, error))
    message_ = "recording saved, but not its sidecar: " + error;
  else if (review_)
    review_->sidecar = std::move(metadata);
  markDirty();
}

void Session::sendToSampler(int t, const std::string& stored) {
  if (tracks_[static_cast<std::size_t>(t)].engine != EngineType::Sampler) setEngine(t, EngineType::Sampler);
  setPadSample(t, 0, stored);
  // Plays as recorded from C3, looping the whole take (D-53).
  auto set = [&](int p, float v) { setIfDifferent(engineParamRef(t, p), v); };
  set(SamplerEngine::kMode, 0);
  set(SamplerEngine::kRoot, 60);
  set(SamplerEngine::kStart, 0);
  set(SamplerEngine::kLoop, SamplerEngine::kLoopForward);
  set(SamplerEngine::kLoopStart, 0);
  set(SamplerEngine::kLoopEnd, 1);
  set(SamplerEngine::kCrossfade, 0);
}

// ---- slice review ------------------------------------------------------------------------

void Session::moveSlice(int i, int64_t delta) {
  if (!review_ || i <= 0 || i >= static_cast<int>(review_->slices.size())) return;
  auto& s = review_->slices;
  const auto k = static_cast<std::size_t>(i);
  const int64_t lo = s[k - 1] + kMinTakeFrames;
  const int64_t hi = (k + 1 < s.size() ? s[k + 1] : review_->sample->frames) - kMinTakeFrames;
  if (lo > hi) return;
  s[k] = std::clamp(s[k] + delta, lo, hi);
}

int Session::addSlice(int64_t at) {
  if (!review_ || static_cast<int>(review_->slices.size()) >= review_->maxSlices()) return -1;
  auto& s = review_->slices;
  at = std::clamp<int64_t>(at, kMinTakeFrames, review_->sample->frames - kMinTakeFrames);
  for (int64_t x : s)
    if (std::llabs(x - at) < kMinTakeFrames) return -1;
  s.insert(std::upper_bound(s.begin(), s.end(), at), at);
  return static_cast<int>(std::find(s.begin(), s.end(), at) - s.begin());
}

void Session::removeSlice(int i) {
  if (!review_ || i <= 0 || i >= static_cast<int>(review_->slices.size())) return;
  review_->slices.erase(review_->slices.begin() + i);
}

void Session::playSlice(int i) {
  if (!review_ || i < 0 || i >= static_cast<int>(review_->slices.size())) return;
  const Sample& whole = *review_->sample;
  const auto k = static_cast<std::size_t>(i);
  const int64_t from = review_->slices[k];
  const int64_t to = k + 1 < review_->slices.size() ? review_->slices[k + 1] : whole.frames;
  SampleLoader::Ptr part = makeSample(whole.channel(0) + from, whole.channel(1) + from, to - from, whole.path);
  pin(part);
  Command c;
  c.type = Command::Type::Preview;
  c.sample = part.get();
  c.value = 1.0f;  // as it will play from the pad
  send(c);
}

void Session::keepRecording() {
  if (!review_) return;
  message_ = "kept " + review_->file.filename().string() + " in the project's recordings";
  review_.reset();
}

bool Session::commitSlices(std::string& error) {
  if (!review_) {
    error = "no slices waiting";
    return false;
  }
  const SliceReview& r = *review_;
  const int t = r.track;
  const int n = std::min(static_cast<int>(r.slices.size()), r.maxSlices());
  const Sample& whole = *r.sample;

  // Each slice as its own file, beside the recording: recordings/<take>/slice 01.wav …
  const fs::path folder = r.file.parent_path() / r.file.stem();
  std::vector<std::string> stored;
  try {
    ensureFolder(r.file.parent_path());
    ensureFolder(folder);
    std::vector<std::unique_ptr<WaveWriter>> writers;
    for (int i = 0; i < n; ++i) {
      const int64_t from = r.slices[static_cast<std::size_t>(i)];
      const int64_t to =
          i + 1 < static_cast<int>(r.slices.size()) ? r.slices[static_cast<std::size_t>(i + 1)] : whole.frames;
      char name[32];
      std::snprintf(name, sizeof name, "slice %02d.wav", i + 1);
      auto& writer = writers.emplace_back(std::make_unique<WaveWriter>(folder / name, 32, to - from));
      writeStereo(*writer, whole.channel(0) + from, whole.channel(1) + from, to - from, from > 0 ? kSliceFadeIn : 0,
                  kSliceFadeOut);
      stored.push_back("recordings/" + r.file.stem().string() + "/" + name);
    }
    std::vector<std::string> published;
    for (auto& writer : writers) writer->publish(published);
    for (auto& writer : writers) writer->commit();
  } catch (const std::exception& ex) {
    error = ex.what();
    return false;
  }
  editLabel("slices → Track " + std::to_string(t + 1) + " pads " + std::to_string(r.firstPad + 1) + "–" +
            std::to_string(r.firstPad + n));
  if (tracks_[static_cast<std::size_t>(t)].engine != EngineType::Drum) setEngine(t, EngineType::Drum);
  // A choke group no other pad on the track uses, so the slices cut each other off and nothing else.
  std::array<bool, 5> used{};
  for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
    if (pad >= r.firstPad && pad < r.firstPad + n) continue;
    if (tracks_[static_cast<std::size_t>(t)].pads[static_cast<std::size_t>(pad)].sample.empty()) continue;
    used[static_cast<std::size_t>(std::clamp(
        static_cast<int>(param(engineParamRef(t, DrumEngine::param(pad, DrumEngine::kChoke)))), 0, 4))] = true;
  }
  int group = 1;
  while (group < 4 && used[static_cast<std::size_t>(group)]) ++group;

  const auto table = DrumEngine::padParamTable();
  for (int i = 0; i < n; ++i) {
    const int pad = r.firstPad + i;
    setPadSample(t, pad, stored[static_cast<std::size_t>(i)]);
    // The pad starts fresh (its note stays), one-shot, in the group.
    for (int p = 0; p < DrumEngine::kPadParamCount; ++p)
      if (p != DrumEngine::kNote)
        setIfDifferent(engineParamRef(t, DrumEngine::param(pad, p)), table[static_cast<std::size_t>(p)].def);
    setIfDifferent(engineParamRef(t, DrumEngine::param(pad, DrumEngine::kMode)), DrumEngine::kOneShot);
    setIfDifferent(engineParamRef(t, DrumEngine::param(pad, DrumEngine::kChoke)), static_cast<float>(group));
  }

  // The sidecar says where it went, and where the cuts were.
  char where[96];
  std::snprintf(where, sizeof where, "drum · track %d · pads %d–%d", t + 1, r.firstPad + 1, r.firstPad + n);
  std::string text;
  const fs::path sidecar = sidecarPath(r.file);
  bool recorded = false;
  std::error_code ec;
  if (!r.sidecar.empty() && fs::is_regular_file(fs::symlink_status(sidecar, ec)) &&
      fs::file_size(sidecar, ec) == r.sidecar.size() && readFile(sidecar, text) && text == r.sidecar) {
    json side = json::parse(text, nullptr, false);
    if (side.is_object()) {
      side["sent_to"] = where;
      side["slices"] = std::vector<int64_t>(r.slices.begin(), r.slices.begin() + n);
      std::string ignored;
      recorded = writeFileAtomic(sidecar, side.dump(2) + "\n", ignored);
    }
  }
  char msg[160];
  std::snprintf(msg, sizeof msg, "%d %s → pads %d–%d of track %d, choke group %c", n, n == 1 ? "slice" : "slices",
                r.firstPad + 1, r.firstPad + n, t + 1, static_cast<char>('A' + group - 1));
  message_ = msg;
  if (!recorded) message_ += " · recording metadata could not be updated";
  review_.reset();
  markDirty();
  return true;
}

// ---- the list -------------------------------------------------------------------------------

std::vector<Session::RecordingEntry> Session::recordings(int max) const {
  std::vector<std::pair<fs::file_time_type, fs::path>> found;
  std::error_code ec;
  const fs::path dir = recordingsDir();
  if (dir.empty()) return {};
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (e.is_regular_file(ec) && isAudioFile(e.path())) found.emplace_back(e.last_write_time(ec), e.path());
  std::sort(found.begin(), found.end(),
            [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second > b.second; });
  std::vector<RecordingEntry> out;
  for (const auto& [time, path] : found) {
    if (static_cast<int>(out.size()) >= max) break;
    RecordingEntry r;
    r.path = path;
    r.info = readRecordingInfo(path);
    r.seconds = probeAudioFile(path).seconds;
    out.push_back(std::move(r));
  }
  return out;
}

}  // namespace ion
