#include <algorithm>
#include <set>

#include "project/session.h"
#include "core/text.h"
#include "studio/controls.h"

namespace ion {
// An outgoing device can share parameter names with the new one. Keep the
// user's points available for inspection, retargeting or undo, but disarm
// both levels of automation before substituting another processor.
void Session::bypassDeviceAutomation(const std::string& prefix) {
  std::shared_ptr<Song> changed;
  int count = 0;
  auto bypass = [&](const std::vector<Lane>& list, int pattern) {
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (!list[i].enabled || !list[i].target.starts_with(prefix)) continue;
      if (!changed) changed = std::make_shared<Song>(*song_);
      auto& dest = pattern < 0 ? changed->lanes : changed->patterns[static_cast<std::size_t>(pattern)].lanes;
      dest[i].enabled = false;
      ++count;
    }
  };
  bypass(song_->lanes, -1);
  for (std::size_t p = 0; p < song_->patterns.size(); ++p) bypass(song_->patterns[p].lanes, static_cast<int>(p));
  if (changed) {
    song_ = std::move(changed);
    message_ = "Bypassed " + std::to_string(count) + " automation lane" + (count == 1 ? "" : "s") +
               " for the previous device · U reviews";
  }
}

// Dropping a marker during playback must not rebuild the audio plan.
bool Session::setCues(std::vector<Cue> cues, const std::string& label, std::string& error) {
  try {
    normalizeCues(cues, song_->totalRows());
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
  if (song_->cues == cues) return true;
  auto next = std::make_shared<Song>(*song_);
  next->cues = std::move(cues);
  editLabel(label);
  song_ = std::move(next);
  markDirty();
  return true;
}

bool Session::setSong(Song next, const std::string& label, std::string& error) {
  try {
    auto name = [](const Clip& c) {
      if (!validUtf8(c.file)) throw std::invalid_argument("An audio file's name isn't valid UTF-8. Rename it to use it");
    };
    for (const auto& c : next.clips) name(c);
    for (const auto& p : next.patterns)
      for (const auto& c : p.clips) name(c);
    normalizeSong(next);
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
  if (*song_ == next) return true;
  // Pads, drafts, markers and display names can change frequently over a
  // running song. Keep the current plan and its held voices in that case.
  const auto& old = *song_;
  const bool rebuild = old.bpm != next.bpm || old.rowsPerBeat != next.rowsPerBeat ||
                       old.beatsPerBar != next.beatsPerBar || old.swing != next.swing || old.seed != next.seed ||
                       old.chase != next.chase || old.order != next.order || old.patterns != next.patterns ||
                       old.lanes != next.lanes || old.clips != next.clips || old.midiOut != next.midiOut;
  editLabel(label);
  song_ = std::make_shared<Song>(std::move(next));
  syncTracks();
  syncMidiOutput();
  markDirty();
  if (rebuild) {
    timelineDirty_ = true;
    syncClips();
  }
  return true;
}

void Session::syncTracks() {
  const int count = trackCount();
  for (int t = count; t < sentTracks_; ++t) blankTrack(t);
  if (count == sentTracks_) return;
  Command c;
  c.type = Command::Type::SetTracks;
  c.slot = count;
  send(c);
  sentTracks_ = count;
}

void Session::syncMidiOutput() {
  if (sentMidiRouting_ == song_->midiOut) return;
  Command c;
  c.type = Command::Type::MidiRouting;
  c.midiRouting = new MidiRouting(song_->midiOut);
  send(c);
  sentMidiRouting_ = song_->midiOut;
}

void Session::syncClips() {
  std::set<std::string> want;
  for (const auto& c : song_->clips) want.insert(c.file);
  for (int t = 0; t < trackCount(); ++t)
    if (const auto& file = tracks_[static_cast<std::size_t>(t)].frozen.file; !file.empty()) want.insert(file);
  for (const auto& p : song_->patterns)
    for (const auto& c : p.clips) want.insert(c.file);
  std::erase_if(clips_, [&](const auto& pair) { return !want.contains(pair.first); });
  for (const auto& file : want) {
    if (clips_.contains(file)) continue;
    if (documentOnly_) continue;
    auto& c = clips_[file];
    c.tag = nextTag_++;
    c.loading = true;
    loader_->request(resolveSample(file), c.tag);
  }
  syncCopies();
}

void Session::syncCopies() {
  if (documentOnly_) return;
  ++copyUse_;
  const auto want = [&](const Clip& c, double bpm) {
    if (c.mode != ClipMode::Stretch) return;
    const auto source = clipSample(c.file);
    if (!source) return;  // comes back here once it has loaded
    const auto copy = stretchCopy(c, bpm, *source);
    if (!copy || !canStretch()) return;
    auto& made = copies_[copy->name];
    made.used = copyUse_;
    if (made.progress) return;
    made.progress = std::make_shared<StretchProgress>();
    if (!stretcher_) stretcher_ = std::make_unique<Stretcher>(paths_.dataDir / "stretched");
    stretcher_->request(*copy, source, made.progress);
  };
  const auto& song = *song_;
  std::vector<bool> ordered(song.patterns.size());
  int row = 0;
  std::vector<std::pair<int, double>> tempos;  // from which row
  for (const auto& entry : song.order) {
    const int p = song.index(entry.pattern);
    if (p < 0) continue;
    const double bpm = entry.bpm > 0 ? entry.bpm : song.bpm;
    ordered[static_cast<std::size_t>(p)] = true;
    for (const auto& c : song.patterns[static_cast<std::size_t>(p)].clips) want(c, bpm);
    tempos.emplace_back(row, bpm);
    row += song.patterns[static_cast<std::size_t>(p)].rows * entry.repeat;
  }
  for (std::size_t p = 0; p < song.patterns.size(); ++p)
    if (!ordered[p])
      for (const auto& c : song.patterns[p].clips) want(c, song.bpm);
  for (const auto& c : song.clips) {
    double bpm = song.bpm;
    for (const auto& [from, tempo] : tempos)
      if (from <= c.row) bpm = tempo;
    want(c, bpm);
  }
  // Drop what's no longer needed, keeping a few finished ones for undo and a tempo tried twice.
  constexpr std::size_t kSpare = 24;
  std::vector<std::pair<uint64_t, std::string>> spare;
  std::erase_if(copies_, [&](auto& entry) {
    auto& c = entry.second;
    if (c.used == copyUse_) return false;
    if (c.sample) {
      spare.emplace_back(c.used, entry.first);
      return false;
    }
    c.progress->cancel = true;
    return true;
  });
  std::sort(spare.begin(), spare.end());
  for (std::size_t i = 0; i + kSpare < spare.size(); ++i) copies_.erase(spare[i].second);
}

SampleLoader::Ptr Session::clipSample(const std::string& file) const {
  auto it = clips_.find(file);
  if (it != clips_.end()) return it->second.sample;
  const auto copy = copies_.find(file);
  return copy != copies_.end() ? copy->second.sample : nullptr;
}

std::string Session::clipError(const std::string& file) const {
  auto it = clips_.find(file);
  return it != clips_.end() ? it->second.error : "";
}

std::unique_ptr<Timeline> Session::timeline(const Song& song) const {
  return compileTimeline(
      song,
      [&](const std::string& key) -> std::optional<std::pair<ParamRef, const ParamInfo*>> {
        if (auto ref = findControl(*this, key)) return std::pair{*ref, paramInfo(*ref)};
        return std::nullopt;
      },
      [&](const std::string& path) { return clipSample(path); }, frozenTracks(song));
}
void Session::publishTimeline(std::unique_ptr<Timeline> result) {
  if (!result->warnings.empty()) message_ = result->warnings.front();
  playingFrozen_ = result->frozen;
  Command c;
  c.type = Command::Type::SetTimeline;
  c.timeline = result.release();
  send(c);
}
void Session::refreshTimeline() {
  // Keep a pass grid stable through a take, including lead and drain. Pending
  // song edits become audible on the next transport start.
  if (take_ && (take_->passFrames > 0 || take_->stream)) return;
  checkFrozen();
  if (!timelineDirty_ || previewTimeline_ || (!followClock_ && !module_.transport().playing.load())) return;
  publishTimeline(timeline(*song_));
  timelineDirty_ = false;
}
void Session::followClock(bool enable) {
  if (followClock_ == enable) return;
  if (enable && (timelineDirty_ || previewTimeline_)) {
    publishTimeline(timeline(*song_));
    timelineDirty_ = previewTimeline_ = false;
  }
  followClock_ = enable;
  Command c;
  c.type = Command::Type::FollowClock;
  c.value = enable ? 1.f : 0.f;
  send(c);
}
void Session::play(PlayRequest request) {
  followClock(false);
  if (timelineDirty_ || previewTimeline_) {
    publishTimeline(timeline(*song_));
    timelineDirty_ = previewTimeline_ = false;
  }
  Command c;
  c.type = Command::Type::Play;
  c.play = request;
  send(c);
}
void Session::stopSongPreview() {
  // Check what has been queued, including previews the audio thread has not yet
  // started. A subsequent F5/F6/F7 command clears this flag before it plays.
  if (previewTimeline_) stop();
}
void Session::previewSong(const Song& preview, PlayRequest request, int backingStrip) {
  auto plan = timeline(backingStrip < 0 ? preview : *song_);
  if (backingStrip >= 0) {
    plan->overlayDraft(preview, request.row, backingStrip);
    request.from = request.row;
    request.end = request.row + preview.totalRows();
    if (request.mode != LoopMode::Once) request.mode = LoopMode::Range;
  }
  previewPlan(std::move(plan), request);
}
void Session::previewPlan(std::unique_ptr<Timeline> plan, PlayRequest request) {
  if (!plan || plan->count() <= 0) return;
  followClock(false);
  stop();
  publishTimeline(std::move(plan));
  previewTimeline_ = true;
  Command c;
  c.type = Command::Type::Play;
  c.play = request;
  c.play.preview = true;
  send(c);
}
void Session::resetMeter() {
  Command c;
  c.type = Command::Type::ResetMeter;
  send(c);
}
void Session::stop() {
  Command c;
  c.type = Command::Type::Stop;
  send(c);
}
void Session::trackMidi(int t, const MidiMessage& msg) {
  if (t < 0 || t >= kMaxTracks) return;
  Command c;
  c.type = Command::Type::TrackMidi;
  c.track = static_cast<uint16_t>(t);
  c.midi = msg;
  send(c);
}
void Session::setChordPads(uint32_t token, int t, const ChordPads& pads) {
  if (t < 0 || t >= kMaxTracks || !token || token != captureToken_) return;
  Command c;
  c.type = Command::Type::SetChordPads;
  c.token = token;
  c.track = static_cast<uint16_t>(t);
  c.slot = track(t).channel;
  std::construct_at(&c.pads, pads);
  send(c);
}
uint32_t Session::captureInput(bool enabled, int consumeChannel, AutomationSink sink) {
  Command c;
  c.type = Command::Type::Capture;
  if (++captureToken_ == 0) ++captureToken_;
  c.token = enabled ? captureToken_ : 0;
  c.slot = consumeChannel;
  c.automation = sink;
  send(c);
  return c.token;
}
}  // namespace ion
