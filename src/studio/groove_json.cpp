#include "studio/groove_json.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>

#include "studio/groove.h"

namespace ion {
namespace {
using json = nlohmann::json;
void expect(bool pass, const std::string& message) {
  if (!pass) throw std::invalid_argument("Groove · " + message);
}
void keys(const json& o, std::initializer_list<std::string_view> allowed) {
  expect(o.is_object(), "Expected an object");
  for (auto i = o.begin(); i != o.end(); ++i)
    expect(std::find(allowed.begin(), allowed.end(), i.key()) != allowed.end(), "Unknown field " + i.key());
}
double value(const json& obj, const std::string& key, double min, double max, double fallback, bool whole = false) {
  if (!obj.contains(key)) return fallback;
  const auto& v = obj.at(key);
  expect((whole ? v.is_number_integer() : v.is_number()) && v >= min && v <= max,
         key + " must be " + (whole ? "an integer" : "a number") + " in " + json(min).dump() + "–" + json(max).dump());
  return v.get<double>();
}
int integer(const json& obj, const std::string& key, int min, int max, int fallback) {
  return static_cast<int>(value(obj, key, min, max, fallback, true));
}
int patternIndex(const Song& song, const json& obj, int fallback = -1) {
  if (!obj.contains("pattern") && fallback >= 0) return fallback;
  const auto id = obj.at("pattern").get<std::string>();
  int i = song.index(id);
  expect(i >= 0, "Unknown pattern " + id);
  return i;
}
GrooveRange rangeOf(const Pattern& p, const json& obj) {
  GrooveRange r;
  expect(obj.contains("track"), "Choose a track");
  r.track = integer(obj, "track", 1, kTrackCount, 1) - 1;
  r.lastTrack = integer(obj, "last_track", r.track + 1, kTrackCount, r.track + 1) - 1;
  r.from = integer(obj, "from", 0, p.rows - 1, 0);
  r.end = integer(obj, "end", r.from + 1, p.rows, p.rows);
  if (obj.contains("pitches")) {
    const auto& list = obj.at("pitches");
    expect(list.is_array() && !list.empty() && list.size() <= 128, "Use 1–128 keys");
    for (const auto& k : list) {
      expect(k.is_number_integer() && k >= 0 && k <= 127, "Use MIDI keys 0–127");
      r.pitches.push_back(k.get<int>());
    }
  }
  return r;
}
Groove settings(const Song& song, const json& op) {
  Groove g;
  g.divisions = integer(op, "divisions", 1, 24, song.rowsPerBeat);
  g.group = value(op, "group", 0, 50, g.group);
  return g;
}
std::vector<GrooveStep> learn(const Song& song, int i, const json& source, const Groove& g) {
  const auto& p = song.patterns.at(i);
  const int cycle = integer(source, "cycle", 1, kGrooveSteps, song.beatsPerBar * g.divisions);
  return learnGroove(p, rangeOf(p, source), song.rowsPerBeat, g.divisions, cycle, g.group);
}
}  // namespace

json grooveReport(const Song& song, const json& options) {
  keys(options, {"pattern", "track", "from", "end", "cycle", "divisions", "group"});
  const auto g = settings(song, options);
  int i = patternIndex(song, options);
  auto steps = learn(song, i, options, g);
  auto list = json::array(), counts = json::array();
  for (const auto& s : steps) {
    if (s.present)
      list.push_back({{"shift", s.shift}, {"velocity", s.velocity}, {"gate", s.gate}});
    else
      list.push_back(nullptr);
    counts.push_back(s.observations);
  }
  auto range = rangeOf(song.patterns[i], options);
  return {{"source",
           {{"pattern", song.patterns[i].id},
            {"track", range.track + 1},
            {"from", range.from},
            {"end", range.end},
            {"cycle", steps.size()}}},
          {"divisions", g.divisions},
          {"group", g.group},
          {"steps", std::move(list)},
          {"observations", std::move(counts)},
          {"written", false}};
}

void grooveEdit(Song& song, const json& op) {
  keys(op, {"op", "pattern", "track", "last_track", "from", "end", "pitches", "divisions", "group", "strength",
            "accent", "length", "swing", "offset", "jitter", "dynamics", "seed", "source", "steps"});
  const int i = patternIndex(song, op);
  auto& p = song.patterns[i];
  auto target = rangeOf(p, op);
  auto g = settings(song, op);
  g.strength = value(op, "strength", 0, 100, g.strength);
  g.accent = value(op, "accent", 0, 100, g.accent);
  g.length = value(op, "length", 0, 100, g.length);
  g.swing = value(op, "swing", 0, 75, g.swing);
  g.offset = value(op, "offset", -100, 100, g.offset);
  g.jitter = value(op, "jitter", 0, 50, g.jitter);
  g.dynamics = integer(op, "dynamics", 0, 64, g.dynamics);
  g.seed = integer(op, "seed", 0, 65535, g.seed);
  if (op.contains("source")) {
    expect(!op.contains("steps"), "Use either steps or a source");
    const auto& src = op.at("source");
    keys(src, {"track", "from", "end", "pattern", "cycle", "pitches"});
    g.steps = learn(song, patternIndex(song, src, i), src, g);
  } else if (op.contains("steps")) {
    const auto& steps = op.at("steps");
    expect(steps.is_array() && !steps.empty() && steps.size() <= kGrooveSteps, "Use 1–384 template steps");
    for (const auto& step : steps) {
      if (step.is_null()) {
        g.steps.push_back({0, 0, 0, false});
        continue;
      }
      keys(step, {"shift", "velocity", "gate"});
      g.steps.push_back({value(step, "shift", -50, 50, 0), value(step, "velocity", 1, 127, 0),
                         value(step, "gate", .001, kMaxRows, 0)});
    }
  }
  if (g.accent > 0)
    expect(std::any_of(g.steps.begin(), g.steps.end(), [](const auto& s) { return s.velocity > 0; }),
           "Supply a source or step velocities for accent");
  if (g.length > 0)
    expect(std::any_of(g.steps.begin(), g.steps.end(), [](const auto& s) { return s.gate > 0; }),
           "Supply a source or step gates for length");
  p.notes = applyGroove(p, target, song.rowsPerBeat, g).notes;
}
}  // namespace ion
