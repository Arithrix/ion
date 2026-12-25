#include "studio/query.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "project/session.h"
#include "studio/control_position.h"
#include "studio/controls.h"
#include "studio/overview.h"

namespace ion {
namespace {
using json = nlohmann::json;
using Kind = TimelineQuery::Kind;
void require(bool ok, const std::string& error) {
  if (!ok) throw std::invalid_argument(error);
}

const char* cause(ReleaseCause reason) {
  switch (reason) {
    case ReleaseCause::Gate:
      return "gate";
    case ReleaseCause::Cut:
      return "cut";
    case ReleaseCause::Retrigger:
      return "retrigger";
    case ReleaseCause::End:
      return "end";
  }
  return "gate";
}

json location(const Song& song, const Timeline& t, int64_t frame) {
  const auto& row = t.rows[t.rowIndex(frame)];
  const auto absolute = t.rowAt(frame);
  return {{"frame", frame},
          {"row", absolute},
          {"seconds", static_cast<double>(frame) / kSampleRate},
          {"order", row.order},
          {"repeat", row.repeat},
          {"pattern", song.patterns[row.pattern].id},
          {"local_row", absolute - row.first}};
}

void extent(json& item, const Timeline& t, int64_t end, int64_t from) {
  item["end_frame"] = end;
  item["end_row"] = t.rowAt(end);
  item["duration_frames"] = end - item.at("frame").get<int64_t>();
  item["carry_in"] = item.at("frame").get<int64_t>() < from;
}

json sectionItem(const Song& song, const Timeline& t, const PlaybackRow& row, int64_t from) {
  auto item = location(song, t, row.frame);
  const auto& order = song.order[row.order];
  item["kind"] = "section";
  item["label"] = order.label;
  item["name"] = song.patterns[row.pattern].name;
  item["transpose"] = order.transpose;
  item["bpm"] = row.bpm;
  extent(item, t, t.rows[row.end].frame, from);
  return item;
}

json noteItem(const Song& song, const Timeline& t, const Trigger& e, int64_t from) {
  auto item = location(song, t, e.frame);
  const auto& row = t.rows[t.rowIndex(e.frame)];
  const auto& source = song.patterns[row.pattern].notes.at(static_cast<size_t>(e.source));
  item["track"] = e.track + 1;
  item["index"] = e.source;
  item["cell"] = source.row;
  item["match"] = {{"note", source.note}, {"row", source.row}, {"track", source.track + 1}, {"delay", source.delay}};
  if (e.note < 0) {
    item["kind"] = "cut";
    return item;
  }
  item["kind"] = "note";
  item["note"] = e.note;
  item["pitch"] = noteName(e.note);
  item["source_note"] = source.note;
  item["gate"] = source.gate;
  item["chance"] = source.chance;
  item["velocity"] = e.velocity;
  item["hit"] = e.hit;
  item["ratchet"] = source.ratchet;
  item["release"] = cause(e.release);
  extent(item, t, e.until, from);
  return item;
}

json clipItem(const Song& song, const Timeline& t, const AudioRegion& c, int64_t from) {
  auto item = location(song, t, c.start);
  const auto& row = t.rows[t.rowIndex(c.start)];
  const auto& source = (c.songClip ? song.clips : song.patterns[row.pattern].clips).at(static_cast<size_t>(c.index));
  item["scope"] = c.songClip ? "song" : "pattern";
  item["kind"] = "clip";
  item["track"] = c.track + 1;
  item["index"] = c.index;
  item["file"] = source.file;
  item["mode"] = source.mode == ClipMode::Stretch ? "stretch" : c.fit ? "fit" : c.loop ? "loop" : "once";
  item["reverse"] = c.reverse;
  item["speed"] = c.speed;
  const auto f = static_cast<double>(std::max(from, c.start));
  item["source_seconds"] = (static_cast<double>(c.first) + c.position(f)) / kSampleRate;
  item["linear_gain"] = c.level(f);
  extent(item, t, c.end, from);
  return item;
}

json state(const Session& s, const Timeline& t, const TimelineQuery& q, int64_t frame) {
  const auto& song = s.song();
  const auto& here = t.rows[t.rowIndex(frame)];
  ControlPosition v{s, t, here, t.rowAt(frame)};
  auto at = location(song, t, frame);
  at["bpm"] = here.bpm;
  const auto beat = t.tickAt(frame) / 24.;
  at["bar"] = static_cast<int>(beat / song.beatsPerBar);
  at["beat"] = std::fmod(beat, song.beatsPerBar);
  at["section_from"] = here.first;
  at["section_end"] = here.end;
  at["transpose"] = song.order[here.order].transpose;
  json controls = json::object();
  auto field = [&](ParamRef ref) { v.get(ref, &controls[s.paramKey(ref)]); };
  for (const auto& key : q.params) {
    auto ref = findControl(s, key);
    require(ref.has_value(), "Unknown parameter: " + key);
    field(*ref);
  }
  for (const auto* lanes : {&t.lanes, &t.local[here.pattern]}) {
    for (const auto& lane : *lanes)
      if (q.track < 0 || lane.ref.scope == q.track || lane.ref.scope >= kMaxTracks) field(lane.ref);
  }
  GroupRouting routing;
  GroupRouting::Controls values{};
  v.route(routing, values);
  auto groups = json::array();
  for (int g = 0; g < kGroupCount; ++g) {
    int scope = kFirstGroup + g;
    groups.push_back({{"name", song.groupNames[g]},
                      {"scope", scopeKey(scope)},
                      {"mute", v.on(scope, kMute)},
                      {"solo", v.on(scope, kSolo)},
                      {"in_mix", routing.audible(g)}});
  }
  std::array<std::vector<int>, kMaxTracks> pitches;
  json clips = json::array(), notes = json::array(), tracks = json::array();
  for (const auto& e : t.events) {
    if (e.frame > frame) break;
    if (!e.velocity || e.until <= frame || (q.track >= 0 && e.track != q.track)) continue;
    notes.push_back(noteItem(song, t, e, frame));
    pitches[e.track].push_back(e.note);
  }
  for (const auto& c : t.regions) {
    if (c.start > frame) break;
    if (c.end > frame && (q.track < 0 || c.track == q.track)) clips.push_back(clipItem(song, t, c, frame));
  }
  for (int tr = 0; tr < song.trackCount(); ++tr) {
    if (q.track >= 0 && q.track != tr) continue;
    const auto& strip = s.track(tr);
    auto& held = pitches[tr];
    std::sort(held.begin(), held.end());
    json names = json::array();
    if (held.size() >= 2 && strip.engine != EngineType::Drum) {
      for (auto& m : identifyChord(held)) {
        names.push_back(m.name);
        if (names.size() >= 5) break;
      }
    }
    const auto& route = routing.track(tr);
    const bool muted = v.on(tr, kMute);
    const bool soloed = v.on(tr, kSolo);
    tracks.push_back({{"track", tr + 1},
                      {"name", song.names[tr]},
                      {"engine", engineKey(strip.engine)},
                      {"channel", strip.channel + 1},
                      {"mute", muted},
                      {"solo", soloed},
                      {"in_mix", route.sends},
                      {"output", route.to ? scopeKey(kFirstGroup + route.to - 1) : "master"},
                      {"before_group", route.audible},
                      {"chase_held", chaseEnabled(t.chase, strip.engine == EngineType::Drum)},
                      {"keys", held},
                      {"chord_matches", names}});
    const auto& out = song.midiOut.tracks[tr];
    if (out.channel) {
      auto sent = json::array(), knobs = json::array();
      int skipped = 0;
      if (route.sends)
        for (int pitch : held) {
          int to = pitch + out.transpose;
          if (to < 0 || to > 127)
            ++skipped;
          else
            sent.push_back(to);
        }
      for (int k = 0; k < kMidiOutSlots; k++) {
        if (out.cc[k])
          knobs.push_back({{"slot", k + 1}, {"cc", out.cc[k]}, {"value", std::lround(v.get(midiOutputRef(tr, k)))}});
      }
      tracks.back()["midi_out"] = {{"channel", out.channel},
                                   {"keys", std::move(sent)},
                                   {"skipped", skipped},
                                   {"cc", std::move(knobs)},
                                   {"expression", !out.notesOnly}};
    }
  }
  json cues = json::array();
  for (const auto& cue : song.cues)
    if (cueAt(cue, t.rowIndex(frame)) && (q.track < 0 || cue.track < 0 || cue.track == q.track))
      cues.push_back({{"id", cue.id},
                      {"title", cue.title},
                      {"row", cue.row},
                      {"end", cue.end},
                      {"track", cue.track + 1},
                      {"status", cue.status}});
  return {{"position", std::move(at)},      {"cues", std::move(cues)},   {"groups", std::move(groups)},
          {"tracks", std::move(tracks)},    {"notes", std::move(notes)}, {"clips", std::move(clips)},
          {"controls", std::move(controls)}};
}

// A merge of three already-sorted streams. Build JSON only for the
// requested page, even when the expanded arrangement has a million notes.
json page(const Session& session, const Timeline& t, const TimelineQuery& q, int64_t first, int64_t end) {
  const auto& song = session.song();
  const auto include = [&](Kind k) { return q.kind == Kind::All || q.kind == k; };
  auto matches = [&](int track) { return q.track < 0 || q.track == track; };
  int section = include(Kind::Section) ? 0 : t.count();
  std::size_t event = include(Kind::Note) || include(Kind::Cut) ? 0 : t.events.size();
  std::size_t region = include(Kind::Clip) ? 0 : t.regions.size();
  int total = 0;
  json items = json::array();
  auto emit = [&](auto item) {
    if (total >= q.offset && total - q.offset < q.limit) items.push_back(item());
    ++total;
  };
  for (;;) {
    auto a = section < t.count() ? t.rows[section].frame : end;
    auto b = event < t.events.size() ? t.events[event].frame : end;
    auto c = region < t.regions.size() ? t.regions[region].start : end;
    auto earliest = std::min({a, b, c});
    if (earliest >= end) break;
    if (earliest == a) {
      const auto& row = t.rows[section];
      if (t.rows[row.end].frame > first) emit([&] { return sectionItem(song, t, row, first); });
      section = row.end;
    } else if (earliest == b) {
      const auto& e = t.events[event++];
      if (!matches(e.track)) continue;
      const bool cut = e.note < 0 && include(Kind::Cut) && e.frame >= first;
      const bool note = e.velocity && include(Kind::Note) && (e.frame >= first || e.until > first);
      if (cut || note) emit([&] { return noteItem(song, t, e, first); });
    } else {
      const auto& clip = t.regions[region++];
      if (matches(clip.track) && clip.end > first) emit([&] { return clipItem(song, t, clip, first); });
    }
  }
  const int returned = static_cast<int>(items.size());
  return {{"from", t.rowAt(first)},
          {"end", t.rowAt(end)},
          {"first_frame", first},
          {"end_frame", end},
          {"offset", q.offset},
          {"limit", q.limit},
          {"total", total},
          {"returned", returned},
          {"next_offset", q.offset + returned < total ? json(q.offset + returned) : json(nullptr)},
          {"events", std::move(items)}};
}
json summarize(const Song& song, const Timeline& t, const TimelineQuery& q) {
  require(q.overview >= 1 && q.overview <= 256, "Choose 1..256 columns");
  require(!q.at && q.kind == Kind::All && q.offset == 0 && q.limit == 128 && q.params.empty(),
          "Overview accepts track and row range only");
  const double stop = q.end.value_or(t.count());
  require(q.from >= 0 && q.from < stop && stop <= t.count() && q.from == std::floor(q.from) && stop == std::floor(stop),
          "Choose a valid interval of whole rows for the overview");
  const auto map = playbackOverview(song, t, static_cast<int>(q.from), static_cast<int>(stop), q.overview);
  json edges = json::array(), frames = json::array(), entries = json::array(), markers = json::array(),
       tasks = json::array(), bus = json::array();
  for (const auto& x : map.columns) {
    edges.push_back(x.row);
    frames.push_back(x.frame);
    entries.push_back(x.sections);
    markers.push_back(x.cues);
    tasks.push_back(x.tasks);
    bus.push_back(x.busPoints);
  }
  edges.push_back(map.end);
  frames.push_back(map.columns.back().stop);
  json tracks = json::array();
  for (int i = 0; i < song.trackCount(); ++i) {
    if (q.track >= 0 && i != q.track) continue;
    json counts = json::array();
    std::string notes, audio, points;
    int hits = 0, cuts = 0;
    for (const auto& x : map.columns) {
      const auto& lane = x.tracks[i];
      hits += lane.attacks;
      cuts += lane.cuts;
      counts.push_back(lane.attacks);
      notes += lane.attacks ? '*' : lane.cuts ? 'x' : lane.held ? '-' : '.';
      auto scope = [](int p, int s) { return p && s ? '+' : p ? 'p' : s ? 's' : '.'; };
      audio += scope(lane.patternClips, lane.songClips);
      points += scope(lane.patternPoints, lane.songPoints);
    }
    tracks.push_back({{"track", i + 1},
                      {"name", song.names[i]},
                      {"attacks", hits},
                      {"cuts", cuts},
                      {"density", counts},
                      {"notes", notes},
                      {"clips", audio},
                      {"automation", points}});
  }
  return {{"from", map.first},
          {"end", map.end},
          {"columns", map.columns.size()},
          {"row_edges", edges},
          {"frame_edges", frames},
          {"section_starts", entries},
          {"cue_starts", markers},
          {"open_tasks", tasks},
          {"bus_points", bus},
          {"tracks", tracks},
          {"legend",
           {{"notes", "* onset, x cut, - held at column start, . empty"},
            {"density", "scheduled note attacks before mix and mute, including ratchets"},
            {"clips", "p pattern, s song, + both, . empty"},
            {"automation", "enabled points, p pattern, s song, + both, . empty"}}}};
}
}  // namespace
json queryTimeline(const Session& s, const TimelineQuery& q) {
  auto t = s.timeline(s.song());
  if (q.track != -1) requireTrack(q.track, s.trackCount());
  require(q.params.size() <= 128, "Query at most 128 controls");
  json report;
  if (q.overview)
    report = summarize(s.song(), *t, q);
  else if (q.at) {
    require(*q.at >= 0 && *q.at < t->count(), "Position outside song");
    require(!q.end && q.from == 0 && q.kind == Kind::All && q.offset == 0 && q.limit == 128,
            "Point query does not accept range options");
    auto frame = std::min(t->duration() - 1, t->frameAt(*q.at));
    report = state(s, *t, q, frame);
  } else {
    require(q.params.empty(), "--param requires --at");
    auto end = q.end.value_or(t->count());
    require(q.from >= 0 && q.from < end && end <= t->count(), "Query range outside song");
    require(q.offset >= 0 && q.offset <= 2000000 && q.limit >= 1 && q.limit <= 2048,
            "Choose offset 0..2000000 and limit 1..2048");
    auto startFrame = t->frameAt(q.from), endFrame = t->frameAt(end);
    require(startFrame < endFrame, "Range covers less than one frame");
    report = page(s, *t, q, startFrame, endFrame);
  }
  report["project"] = s.name();
  report["revision"] = s.revision();
  report["recovery"] = s.hasRecovery(s.name());
  report["rows"] = t->count();
  report["rows_per_beat"] = t->rowsPerBeat;
  report["beats_per_bar"] = t->beatsPerBar;
  report["note_chase"] = chaseName(t->chase);
  report["sample_rate"] = kSampleRate;
  report["warnings"] = t->warnings;
  report["written"] = false;
  return report;
}
}  // namespace ion
