#include "app/brief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/arrange.h"
#include "studio/chart.h"
#include "studio/polyphony.h"
#include "studio/sounds.h"
#include "studio/steps_json.h"

namespace ion {
namespace {
using json = nlohmann::json;
void require(bool ok, const std::string& issue) {
  if (!ok) throw std::invalid_argument(issue);
}

struct Span {
  int start, end;   // absolute song rows
  int first, stop;  // source pattern rows
  int track;        // -1 = all
  bool includes(int t) const { return track == -1 || track == t; }
};

const Cue* task(const Song& song, const json& options) {
  if (!options.contains("cue")) return nullptr;
  const auto id = options.at("cue").get<std::string>();
  auto it = std::find_if(song.cues.begin(), song.cues.end(), [&](const Cue& c) { return c.id == id; });
  require(it != song.cues.end(), "Unknown cue · read cues first");
  return &*it;
}

json cueDetails(const Cue& c) {
  json out = {{"id", c.id},       {"title", c.title},     {"status", c.status},
              {"owner", c.owner}, {"track", c.track + 1}, {"row", c.row},
              {"end", c.end},     {"detail", c.detail},   {"replies", json::array()}};
  for (const auto& reply : c.replies) out["replies"].push_back({{"by", reply.by}, {"text", reply.text}});
  return out;
}

json strips(const Session& s, const Pattern& p, const Span& span) {
  const auto& song = s.song();
  std::array<int, kMaxTracks> count{};
  for (const auto& n : p.notes)
    if (n.row >= span.first && n.row < span.stop && n.note >= 0) ++count[n.track];
  auto tracks = json::array();
  for (int i = 0; i < s.trackCount(); ++i) {
    const auto& inst = s.track(i);
    auto param = [&](MixerParam key) { return s.param({static_cast<uint8_t>(i), key}); };
    const auto route = static_cast<int>(param(kOutput));
    const auto& hardware = song.midiOut.tracks[i];
    json strip = {{"track", i + 1}, {"name", song.names[i]}, {"engine", engineKey(inst.engine)}, {"notes", count[i]}};
    if (route) strip["output"] = scopeKey(kFirstGroup + route - 1);
    if (param(kMute) > .5f) strip["mute"] = true;
    if (param(kSolo) > .5f) strip["solo"] = true;
    if (const auto frozen = s.freezeState(i); frozen != Session::Freeze::Off) strip["frozen"] = frozen == Session::Freeze::On;
    if (hardware.channel) strip["midi_out"] = {{"channel", hardware.channel}, {"transpose", hardware.transpose}};
    if (span.includes(i)) {
      strip["fader"] = param(kFader);
      if (param(kPan)) strip["pan"] = param(kPan);
      if (const auto voice = polyphony(s, i); voice.current) strip["voices"] = voice.current;
      for (const auto& sound : factorySounds())
        if (sameSound(s, i, sound)) {
          strip["factory_sound"] = sound.id;
          break;
        }
      if (inst.engine == EngineType::Drum) {
        auto& pads = strip["pads"] = json::array();
        for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
          // Report assigned keys even if their audio is still loading or offline.
          // inspect/doctor can wait for the decoder when availability matters.
          if (inst.pads[pad].sample.empty()) continue;
          const auto key = engineParamRef(i, DrumEngine::param(pad, DrumEngine::kNote));
          pads.push_back(
              {{"pad", pad + 1}, {"key", static_cast<int>(std::lround(s.param(key)))}, {"name", s.padName(i, pad)}});
        }
      }
    }
    tracks.push_back(std::move(strip));
  }
  return tracks;
}

json clipList(const Song& song, const Pattern& p, const Span& span) {
  auto items = json::array();
  int total = 0;
  auto add = [&](const std::vector<Clip>& clips, bool local) {
    const int from = local ? span.first : span.start, end = local ? span.stop : span.end;
    for (size_t i = 0; i < clips.size(); ++i) {
      const auto& cl = clips[i];
      if (!span.includes(cl.track) || cl.row >= end || cl.row + cl.length <= from) continue;
      if (++total > 12) continue;
      const auto slash = cl.file.find_last_of("/\\");
      auto name = cl.file.substr(slash == std::string::npos ? 0 : slash + 1);
      items.push_back({{"scope", local ? "pattern" : "song"},
                       {"index", i},
                       {"track", cl.track + 1},
                       {"row", cl.row},
                       {"length", cl.length},
                       {"name", name.size() <= 128 ? name : "(long file name)"}});
    }
  };
  add(p.clips, true);
  add(song.clips, false);
  return {{"total", total}, {"items", std::move(items)}};
}

json laneList(const Song& song, const Pattern& p, const Span& span) {
  int total = 0;
  auto items = json::array();
  const std::string prefix = span.track < 0 ? "" : scopeKey(span.track) + ".";
  auto add = [&](const std::vector<Lane>& lanes, bool local) {
    const int from = local ? span.first : span.start, end = local ? span.stop : span.end;
    for (size_t i = 0; i < lanes.size(); ++i) {
      const auto& lane = lanes[i];
      if (!prefix.empty() && lane.target.starts_with("track") && !lane.target.starts_with(prefix)) continue;
      if (++total > 16) continue;
      const auto& points = lane.points;
      auto at = [&](int r) {
        return std::lower_bound(points.begin(), points.end(), r,
                                [](const Point& point, int row) { return point.row < row; });
      };
      json item = {{"scope", local ? "pattern" : "song"},
                   {"index", i},
                   {"target", lane.target},
                   {"enabled", lane.enabled},
                   {"points", points.size()},
                   {"in_range", at(end) - at(from)}};
      if (lane.enabled && !points.empty() && points.front().row <= from)
        item["lane_at_start"] = laneValue(points, from, 0);
      items.push_back(std::move(item));
    }
  };
  add(p.lanes, true);
  add(song.lanes, false);
  return {{"total", total}, {"items", std::move(items)}};
}
}  // namespace

json briefReport(const Session& session, const json& options) {
  const auto& song = session.song();
  const Cue* cue = task(song, options);
  const int total = song.totalRows();
  const int start = options.value("at", cue && cue->row >= 0 ? cue->row : 0);
  const int track = options.value("track", cue ? cue->track + 1 : 0) - 1;
  const int rows = options.value("rows", std::min(64, song.rowsPerBeat * song.beatsPerBar));
  require(start >= 0 && start < total, "Choose an absolute row in the arrangement");
  if (options.contains("track")) requireTrack(track, song.trackCount());
  require(rows >= 1 && rows <= 64, "Choose a page size of 1..64 rows");
  if (cue && cue->row >= 0) {
    require(start >= cue->row && (!cue->end || start < cue->end), "Start inside the cue or omit --cue");
  }
  const auto loc = locateCue(song, start);
  const auto& order = song.order[loc.order];
  const auto& pattern = song.patterns.at(song.index(order.pattern));
  const int limit = cue && cue->end ? cue->end : total;
  int length = std::min({rows, limit - start, pattern.rows - loc.local});
  const int trackNumber = track + 1;
  json opts = {{"order", loc.order}, {"from", loc.local}, {"midi", options.value("midi", false)}};
  if (track >= 0) opts["track"] = trackNumber;
  json steps;
  // Very dense stacks or long decimal modifiers can dominate the response.
  // Reduce only the page size. Never truncate a token or split a cell.
  while (true) {
    opts["end"] = loc.local + length;
    steps = stepReport(song, opts, [&](int t, int key) { return padKeyName(session, t, key); });
    if (length <= 1 || steps.at("ops").dump().size() <= 8192) break;
    length = (length + 1) / 2;
  }
  const Span span{start, start + length, loc.local, loc.local + length, track};
  const int uses = steps.at("uses").get<int>();
  const bool linked = options.value("linked", false);
  json prepare = json::array(), lines = std::move(steps.at("ops"));
  std::string destination = pattern.id;
  int orderIndex = loc.order;
  std::string strategy = "unique";
  json blocked = nullptr;
  if (uses > 1 && linked)
    strategy = "linked";
  else if (uses > 1) {
    try {
      // The same isolation routine is used by the tracker and the agent.
      // Its ID and order are valid only against this exact revision/preview.
      auto next = song;
      orderIndex = isolateRepeat(next, loc.order, loc.repeat);
      destination = next.order.at(orderIndex).pattern;
      for (auto& op : lines) op["pattern"] = destination;
      prepare.push_back({{"op", "order"}, {"action", "isolate"}, {"index", loc.order}, {"occurrence", loc.repeat}});
      strategy = "isolate";
    } catch (const std::invalid_argument& error) {
      strategy = "blocked";
      blocked = error.what();
      lines.clear();
      destination.clear();
    }
  }

  bool refs = false;
  const auto line = chartLine(song.harmony, refs);
  json draft = {{"key", pitchClass(song.harmony.key)},
                {"scale", song.harmony.scale},
                {"key_chosen", !(song.harmony == Harmony{})},
                {"slots", song.harmony.draft.size()},
                {"smooth", song.harmony.smooth},
                {"references", refs},
                {"line", line.size() <= 1024 ? json(line) : json(nullptr)}};
  int open = 0;
  auto tasks = json::array();
  for (const auto& c : song.cues) {
    if (c.status != "open") continue;
    if (++open > 6) continue;
    tasks.push_back({{"id", c.id}, {"title", c.title}, {"owner", c.owner}, {"row", c.row}, {"track", c.track + 1}});
  }
  json window = {{"from", span.start},       {"end", span.end},
                 {"local_from", span.first}, {"local_end", span.stop},
                 {"track", trackNumber},     {"next_at", span.end < limit ? json(span.end) : json(nullptr)}};
  json section = {{"order", loc.order},
                  {"label", order.label},
                  {"occurrence", loc.repeat},
                  {"repeat", order.repeat},
                  {"pattern", pattern.id},
                  {"name", pattern.name},
                  {"uses", uses},
                  {"rows", pattern.rows},
                  {"start", span.start - span.first},
                  {"transpose", order.transpose},
                  {"bpm", order.bpm ? order.bpm : song.bpm}};
  json target = {{"strategy", strategy},
                 {"pattern", blocked.is_null() ? json(destination) : json(nullptr)},
                 {"order", blocked.is_null() ? json(orderIndex) : json(nullptr)},
                 {"blocked", std::move(blocked)},
                 {"prepare", std::move(prepare)},
                 {"lines", std::move(lines)}};
  return {{"project", session.name()},
          {"written", false},
          {"rows", total},
          {"orders", song.order.size()},
          {"rows_per_beat", song.rowsPerBeat},
          {"beats_per_bar", song.beatsPerBar},
          {"swing", song.swing},
          {"middle_c", "C3 = 60"},
          {"pitches", "stored before order transpose"},
          {"section", std::move(section)},
          {"window", std::move(window)},
          {"target", std::move(target)},
          {"cue", cue ? cueDetails(*cue) : json(nullptr)},
          {"open", open},
          {"tasks", std::move(tasks)},
          {"draft", std::move(draft)},
          {"tracks", strips(session, pattern, span)},
          {"clips", clipList(song, pattern, span)},
          {"lanes", laneList(song, pattern, span)}};
}
}  // namespace ion
