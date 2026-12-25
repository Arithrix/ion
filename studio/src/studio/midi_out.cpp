#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>

#include "core/staged_file.h"
#include "project/session.h"
#include "studio/expression.h"
#include "studio/midi_file.h"

namespace ion {
namespace {
void require(bool ok, const char* error) {
  if (!ok) throw std::invalid_argument(error);
}
struct Range {
  int from, end, track;
  double first;
  uint64_t length;
  static constexpr int scale = 40;  // 24 MIDI clocks per beat times 40 = 960 PPQ
  uint64_t at(double tick) const {
    return static_cast<uint64_t>(std::clamp(std::llround((tick - first) * scale), 0LL, static_cast<long long>(length)));
  }
  bool includes(int t) const { return track < 0 || track == t; }
  int fileTrack(int t) const { return track < 0 ? t + 1 : 1; }
};

void addNotes(const Session& s, const Timeline& timeline, const Range& range, smf::Sequence& out, MidiReport& report) {
  // Match the live sequencer's release ownership, retrigger, cut and seek
  // rules. In particular an old note-off cannot end a newer note.
  struct Key {
    int64_t onset = -1;
    uint64_t tick = 0;
  };
  std::array<std::array<Key, 128>, kTrackCount> keys{};
  std::array<int, kTrackCount> notes{};
  auto release = [&](int t, int note, uint64_t tick) {
    Key& key = keys[t][note];
    if (key.onset < 0) return;
    out.events.push_back(
        {tick, range.fileTrack(t), {static_cast<uint8_t>(0x80 | s.track(t).channel), static_cast<uint8_t>(note), 0}});
    if (tick == key.tick) report.warn("Some events share one MIDI tick at 960 PPQ");
    key = {};
  };
  auto releaseTrack = [&](int t, uint64_t tick) {
    for (int note = 0; note < 128; ++note) release(t, note, tick);
  };
  const auto firstFrame = timeline.rows[range.from].frame;
  const auto endFrame = timeline.rows[range.end].frame;
  auto emit = [&](const Trigger& e, uint64_t tick) {
    if (!range.includes(e.track)) return;
    if (e.note < 0) {
      releaseTrack(e.track, tick);
      return;
    }
    Key& key = keys[e.track][e.note];
    if (e.velocity) {
      release(e.track, e.note, tick);
      out.events.push_back({tick,
                            range.fileTrack(e.track),
                            {static_cast<uint8_t>(0x90 | s.track(e.track).channel), static_cast<uint8_t>(e.note),
                             static_cast<uint8_t>(e.velocity)}});
      key = {e.frame, tick};
      ++notes[e.track];
      ++report.notes;
    } else if (key.onset == e.onset)
      release(e.track, e.note, tick);
  };
  Timeline::HeldAttacks prior;
  auto count = timeline.heldBefore(firstFrame, prior);
  for (std::size_t i = 0; i < count; ++i) {
    const auto& e = timeline.events[prior[i]];
    if (chaseEnabled(timeline.chase, s.track(e.track).engine == EngineType::Drum)) emit(e, 0);
  }
  for (auto i = timeline.eventIndex(firstFrame); i < timeline.events.size(); ++i) {
    const auto& e = timeline.events[i];
    if (e.frame >= endFrame) break;
    emit(e, range.at(timeline.tickAt(e.frame)));
  }
  std::set<int> assigned;
  for (int t = 0; t < kTrackCount; ++t)
    if (notes[t]) {
      releaseTrack(t, range.length);
      const int ch = s.track(t).channel;
      if (!assigned.insert(ch).second) report.warn("More than one strip uses the same MIDI channel");
      report.routes.push_back({ch, t, notes[t]});
    }
}

const PlaybackLane* findLane(const std::vector<PlaybackLane>& lanes, ParamRef ref) {
  for (const auto& l : lanes)
    if (l.ref == ref) return &l;
  return nullptr;
}

// Sample at every breakpoint as well as a regular pulse grid. A hold
// remains sparse while linear and smooth segments reach an external synth
// as a stream of small changes. The local lane can override the song lane.
template <class Send>
void sampleControl(const Timeline& time, const Range& range, ParamRef target, float base, Send send) {
  const auto* global = findLane(time.lanes, target);
  bool wasLocal = false;
  std::vector<double> samples;
  const PlaybackLane* local = nullptr;
  for (int row = range.from; row < range.end; ++row) {
    const auto& r = time.rows[row];
    if (row == range.from || row == r.first) local = findLane(time.local[r.pattern], target);
    if (!global && !local && !wasLocal) {
      if (row == range.from && target.isExpression() && base != 0) send(0, base);
      continue;
    }
    wasLocal = local != nullptr;
    const double tick = r.tick;
    const double span = time.rows[row + 1].tick - tick;
    samples.clear();
    samples.push_back(0);
    const double rate = target.isExpression() ? 2. : 1.;
    for (double n = std::floor(tick * rate) + 1; n < (tick + span) * rate; ++n)
      samples.push_back((n / rate - tick) / span);
    auto points = [&](const PlaybackLane* lane, int start) {
      if (!lane) return;
      auto it = std::lower_bound(lane->points.begin(), lane->points.end(), start,
                                 [](const Point& p, double at) { return p.row < at; });
      for (; it != lane->points.end() && it->row < start + 1; ++it) samples.push_back(it->row - start);
    };
    points(global, row);
    points(local, r.row);
    std::sort(samples.begin(), samples.end());
    for (const auto frac : samples) {
      float value = global ? laneValue(global->points, row + frac, base) : base;
      if (local) value = laneValue(local->points, r.row + frac, value);
      send(range.at(tick + span * frac), value);
    }
  }
}

void addControls(const Session& s, const Timeline& time, const Range& range, smf::Sequence& out, MidiReport& report,
                 const MidiOutOptions& options) {
  std::set<int> addressed;
  std::set<std::size_t> covered;
  std::set<std::size_t> targets;
  auto include = [&](const PlaybackLane& lane) {
    if (range.includes(lane.ref.scope)) targets.insert(ParamStore::index(lane.ref));
  };
  for (const auto& l : time.lanes) include(l);
  for (int i = range.from; i < range.end; i = time.rows[i].end)
    for (const auto& l : time.local[time.rows[i].pattern]) include(l);
  auto emit = [&](uint64_t tick, int track, MidiMessage msg) {
    require(++report.controls <= 1000000, "Too many MIDI controller events");
    if (msg.type() == 0xe0) ++report.bends;
    if (msg.type() == 0xd0) ++report.pressure;
    out.events.push_back({tick, range.fileTrack(track), msg});
  };

  if (options.controllers)
    for (const auto& entry : s.ccMappings()) {
      const auto& map = entry.mapping;
      if (!targets.contains(ParamStore::index(map.target))) continue;
      const auto* info = s.paramInfo(map.target);
      if (!info) continue;
      const int t = map.target.scope < kTrackCount ? map.target.scope : 0;
      const int channel = map.channel == kAnyChannel ? s.track(t).channel : map.channel;
      if (map.cc >= 120) {
        report.warn("Skipped channel mode CC assignments");
        continue;
      }
      if (info->curve != Curve::Toggle && map.lo == map.hi) {
        report.warn("Skipped zero-width CC range");
        continue;
      }
      if (!addressed.insert(128 * channel + map.cc).second) {
        report.warn("Skipped duplicate output CC address");
        continue;
      }
      covered.insert(ParamStore::index(map.target));
      int previous = -1;
      sampleControl(time, range, map.target, s.param(map.target), [&](uint64_t tick, float value) {
        const auto amount = info->curve == Curve::Toggle ? (value >= .5f ? 1.f : 0.f)
                                                         : (toNormalized(*info, value) - map.lo) / (map.hi - map.lo);
        const int cc = static_cast<int>(std::lround(std::clamp(amount, 0.f, 1.f) * 127.f));
        if (cc == previous) return;
        previous = cc;
        emit(tick, t, {static_cast<uint8_t>(0xb0 | channel), map.cc, static_cast<uint8_t>(cc)});
      });
    }

  std::set<int> channels;
  for (int t = 0; t < kTrackCount; ++t) {
    if (!range.includes(t)) continue;
    const auto channel = s.track(t).channel;
    for (int p = 0; p < kExpressionCount; ++p) {
      const auto ref = expressionRef(t, p);
      const auto id = static_cast<std::size_t>(ParamStore::index(ref));
      const auto base = s.param(ref);
      if (!targets.contains(id) && base == 0) continue;
      targets.erase(id);
      covered.erase(id);
      if (!options.expression) {
        report.warn("Skipped MIDI expression");
        continue;
      }
      if (p == kMidiWheel && addressed.contains(128 * channel + 1)) {
        report.warn("Mapped CC1 takes priority over the mod wheel lane");
        continue;
      }
      if (!channels.insert(channel * kExpressionCount + p).second) {
        report.warn("Skipped duplicate channel expression. Export one strip or assign distinct MIDI channels");
        continue;
      }
      int previous = -65536;
      sampleControl(time, range, ref, base, [&](uint64_t tick, float value) {
        const auto n = static_cast<int>(std::lround(value));
        if (n == previous) return;
        previous = n;
        emit(tick, t, expressionMessage(p, channel, value));
      });
      // A range can finish during a bend. Leave the receiving instrument
      // neutral including when the exported track ends before the song.
      if (previous != -65536 && previous != 0) emit(range.length, t, expressionMessage(p, channel, 0));
    }
  }
  if (covered != targets)
    report.warn(options.controllers ? "Skipped automation without an exportable CC assignment"
                                    : "MIDI omits other automation unless mapped CC export is enabled");
}

// Publish only a closed, complete file. A racing writer or another open
// project cannot overwrite an existing export.
void publish(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
  require(path.has_filename(), "Missing MIDI output name");
  StagedFile file(path);
  file.write(bytes.data(), bytes.size());
  file.finish();
  require(file.publish(path), "MIDI output already exists");
  file.commit();
}
}  // namespace

smf::Sequence exportMidi(const Session& s, const MidiOutOptions& options, MidiReport& report) {
  const auto& song = s.song();
  auto time = s.timeline(song);
  const int end = options.end ? options.end : time->count();
  require(options.from >= 0 && options.from < end && end <= time->count(), "Invalid MIDI row range");
  require(options.track >= -1 && options.track < kTrackCount, "Invalid MIDI track");
  const auto first = time->rows[options.from].tick;
  Range range{options.from, end, options.track, first,
              static_cast<uint64_t>(std::llround((time->rows[end].tick - first) * Range::scale))};
  report = {};
  report.firstOrder = time->rows[options.from].order;
  report.rows = end - options.from;
  for (const auto& w : time->warnings)
    if (!w.starts_with("Unavailable clip:")) report.warn(w);
  smf::Sequence out;
  out.length = range.length;
  out.tracks = {"Ion Studio"};
  for (const auto& clip : song.clips)
    if (range.includes(clip.track) && clip.row < range.end && clip.row + clip.length > range.from)
      report.warn("Audio clips are omitted from MIDI");
  out.meters.push_back({0, song.beatsPerBar, 4});
  for (int t = 0; t < kTrackCount; ++t)
    if (range.includes(t))
      out.tracks.push_back(song.names[t].empty() ? "Track " + std::to_string(t + 1) : song.names[t]);
  for (int i = range.from; i < range.end; i = time->rows[i].end) {
    const auto& row = time->rows[i];
    const auto& entry = song.order[row.order];
    const auto& pat = song.patterns[row.pattern];
    const auto tick = range.at(row.tick);
    const auto micros = static_cast<uint32_t>(std::llround(60e6 / row.bpm));
    if (out.tempos.empty() || out.tempos.back().micros != micros) out.tempos.push_back({tick, micros});
    out.markers.push_back({tick, entry.label.empty() ? pat.name : entry.label});
    for (const auto& clip : pat.clips)
      if (range.includes(clip.track)) report.warn("Audio clips are omitted from MIDI");
    ++report.patterns;
  }
  // Only explicit marker titles leave the project. Keep the conversation,
  // assignments and task titles private, even on a one-track export.
  for (const auto& cue : song.cues)
    if (cue.status == "marker" && cue.row >= range.from && cue.row < range.end &&
        (cue.track < 0 || range.includes(cue.track)))
      out.cuePoints.push_back({range.at(time->rows[cue.row].tick), cue.title});
  addControls(s, *time, range, out, report, options);
  addNotes(s, *time, range, out, report);
  std::stable_sort(out.events.begin(), out.events.end(),
                   [](const smf::TickEvent& a, const smf::TickEvent& b) { return a.tick < b.tick; });
  return out;
}

MidiReport exportMidiFile(const Session& session, const std::filesystem::path& path, const MidiOutOptions& options) {
  MidiReport report;
  const auto seq = exportMidi(session, options, report);
  publish(path, smf::writeSequence(seq));
  return report;
}
}  // namespace ion
