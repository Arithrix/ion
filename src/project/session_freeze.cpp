// Freezing: a track plays a recording of its instrument and clips instead of
// making the sound again, which leaves the processor free for other tracks.
// The recording is taken before the track's effects, fader and sends, so all of
// those stay live. It's used only while the track would still sound the same;
// after a change to its notes, instrument, tempo or arrangement the track plays
// live again by itself, and undoing the change brings the recording back.

#include <algorithm>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "project/session.h"
#include "studio/controls.h"

namespace ion {
namespace {
using nlohmann::json;

template <class Range>
auto onTrack(const Range& all, int track) {
  auto kept = all;
  std::erase_if(kept, [track](const auto& item) { return item.track != track; });
  for (auto& item : kept) item.track = 0;
  return kept;
}
}  // namespace

std::string Session::frozenKey(int track, const Song& song) const {
  // The music, written as a song with one track, so moving a track keeps its recording.
  Song part;
  part.names.assign(1, "");
  part.bpm = song.bpm;
  part.rowsPerBeat = song.rowsPerBeat;
  part.beatsPerBar = song.beatsPerBar;
  part.swing = song.swing;
  part.seed = song.seed;
  part.order = song.order;
  for (auto& entry : part.order) entry.label.clear();
  part.clips = onTrack(song.clips, track);
  const auto prefix = scopeKey(track) + ".";
  auto lanes = [&](const std::vector<Lane>& all) {
    std::vector<Lane> kept;
    for (const auto& lane : all) {
      if (!lane.target.starts_with(prefix)) continue;
      const auto ref = findControl(*this, lane.target);
      if (!ref || ref->index < kEngineParamBase) continue;  // the mixer and effects stay live
      kept.push_back(lane);
      kept.back().target = "track1." + lane.target.substr(prefix.size());
    }
    return kept;
  };
  part.lanes = lanes(song.lanes);
  part.patterns.clear();
  for (const auto& p : song.patterns) {
    Pattern own;
    own.id = p.id;
    own.rows = p.rows;
    own.notes = onTrack(p.notes, track);
    own.clips = onTrack(p.clips, track);
    own.lanes = lanes(p.lanes);
    part.patterns.push_back(std::move(own));
  }
  json sound = trackJson(track);
  for (const char* live : {"track", "channel", "mixer", "inserts", "frozen"}) sound.erase(live);
  const auto text = "1\n" + writeSong(part).dump(-1, ' ', false, json::error_handler_t::replace) + "\n" +
                    sound.dump(-1, ' ', false, json::error_handler_t::replace) +
                    (song.midiOut.tracks[static_cast<std::size_t>(track)].channel ? "\nmidi" : "");
  uint64_t hash = 14695981039346656037ull;
  for (const unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
  char out[17];
  std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(hash));
  return out;
}

Session::Freeze Session::freezeState(int track) const {
  const auto& frozen = tracks_[static_cast<std::size_t>(track)].frozen;
  if (frozen.file.empty()) return Freeze::Off;
  if (frozen.key != frozenKeyNow(track)) return Freeze::Changed;
  if (const auto it = clips_.find(frozen.file); it != clips_.end() && !it->second.sample && !it->second.loading) return Freeze::Missing;
  return Freeze::On;
}

void Session::setFrozen(int track, FrozenAudio audio) {
  requireTrack(track, trackCount());
  auto& own = tracks_[static_cast<std::size_t>(track)].frozen;
  if (own == audio) return;
  editLabel((audio.file.empty() ? "Unfreeze track " : "Freeze track ") + std::to_string(track + 1));
  own = std::move(audio);
  markDirty();
  timelineDirty_ = true;
  syncClips();
}

std::string Session::freezeProblem(int track) const {
  requireTrack(track, trackCount());
  const auto& song = *song_;
  if (song.midiOut.tracks[static_cast<std::size_t>(track)].channel) return "Its notes go out over MIDI, so there is nothing to freeze";
  auto has = [&](const auto& items) { return std::any_of(items.begin(), items.end(), [&](const auto& i) { return i.track == track; }); };
  if (!has(song.clips) && std::none_of(song.patterns.begin(), song.patterns.end(), [&](const Pattern& p) { return has(p.notes) || has(p.clips); }))
    return "It has no notes or clips to freeze";
  // Envelopes, velocity and the like follow notes, and a frozen track plays none.
  for (int r = 0; r < kModRoutes; ++r) {
    const auto target = modTarget(track, r);
    if (!target || target->index >= kEngineParamBase) continue;
    const int source = static_cast<int>(param(routeRef(track, r, kRouteSource)));
    if (source == kSrcNone || param(routeRef(track, r, kRouteDepth)) == 0) continue;
    if ((source == kSrcLfo1 || source == kSrcLfo2) &&
        static_cast<int>(param(lfoRef(track, source - kSrcLfo1, kLfoRestart))) != kRestartNote)
      continue;
    return "Its notes move " + paramLabel(*target) + " through modulation, which has to stay live";
  }
  return {};
}

std::vector<FrozenTrack> Session::frozenTracks(const Song& song) const {
  std::vector<FrozenTrack> out;
  if (!playFrozen_) return out;
  for (int t = 0; t < std::min(song.trackCount(), trackCount()); ++t) {
    const auto& frozen = tracks_[static_cast<std::size_t>(t)].frozen;
    if (frozen.file.empty() || !clipSample(frozen.file)) continue;
    if (frozen.key == (&song == song_.get() ? frozenKeyNow(t) : frozenKey(t, song))) out.push_back({t, frozen.file});
  }
  return out;
}

// The key for the song as it is, worked out again only when something changed.
const std::string& Session::frozenKeyNow(int track) const {
  auto& known = freezeKeys_[track];
  const auto& state = tracks_[static_cast<std::size_t>(track)];
  const auto from = values_.begin() + static_cast<std::ptrdiff_t>(ParamStore::index({static_cast<uint16_t>(track), kEngineParamBase}));
  const auto count = kMaxEngineParams + kModParamCount;
  if (known.key.empty() || known.song != song_ || !std::equal(known.values.begin(), known.values.end(), from) || known.state != state)
    known = {song_, state, {from, from + count}, frozenKey(track, *song_)};
  return known.key;
}

// A knob, a voice or a pad isn't part of the song, so nothing else would
// notice that a frozen track no longer sounds like its recording, or does again.
void Session::checkFrozen() {
  if (timelineDirty_ || previewTimeline_) return;
  for (int t = 0; t < trackCount(); ++t) {
    const auto& frozen = tracks_[static_cast<std::size_t>(t)].frozen;
    const bool plays = std::find(playingFrozen_.begin(), playingFrozen_.end(), t) != playingFrozen_.end();
    if (frozen.file.empty() && !plays) continue;
    const bool should = playFrozen_ && !frozen.file.empty() && clipSample(frozen.file) && frozen.key == frozenKeyNow(t);
    if (should == plays) continue;
    timelineDirty_ = true;
    return;
  }
}
}  // namespace ion
