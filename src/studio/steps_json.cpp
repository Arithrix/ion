#include "studio/steps_json.h"

#include <set>
#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>

#include "studio/steps.h"

namespace ion {
namespace {
using nlohmann::json;
void expect(bool valid, const std::string& reason) {
  if (!valid) throw std::invalid_argument("Steps · " + reason);
}
void keys(const json& obj, std::initializer_list<std::string_view> allowed) {
  expect(obj.is_object(), "Expected object");
  for (auto it = obj.begin(); it != obj.end(); ++it)
    expect(std::find(allowed.begin(), allowed.end(), it.key()) != allowed.end(), "Unknown field " + it.key());
}
int number(const json& obj, const char* label, int low, int high, int fallback = -1) {
  if (!obj.contains(label)) return fallback;
  const auto& v = obj.at(label);
  expect(v.is_number_integer() && v >= low && v <= high,
         std::string(label) + " must be a whole number " + std::to_string(low) + "–" + std::to_string(high));
  return v.get<int>();
}
StepLine parse(const json& op) {
  keys(op, {"op", "pattern", "track", "line", "from", "mode", "repeat", "stride", "hit", "velocity", "gate", "delay",
            "chance", "ratchet"});
  StepLine line;
  line.track = number(op, "track", 1, kMaxTracks) - 1;
  expect(line.track >= 0, "Choose a track");
  line.from = number(op, "from", 0, kMaxRows - 1, 0);
  line.stride = number(op, "stride", 1, kMaxRows, 1);
  line.repeat = number(op, "repeat", 1, kMaxRows, 1);
  line.hit = number(op, "hit", 0, 127, 60);
  line.velocity = number(op, "velocity", 1, 127, 96);
  line.chance = number(op, "chance", 0, 100, 100);
  line.ratchet = number(op, "ratchet", 1, 16, 1);
  if (op.contains("gate")) {
    expect(op.at("gate").is_number(), "gate must be numeric");
    line.gate = op.at("gate").get<double>();
  }
  if (op.contains("delay")) {
    expect(op.at("delay").is_number(), "delay must be numeric");
    line.delay = op.at("delay").get<double>();
  }
  // A line for one key leaves the other keys alone unless told otherwise.
  const auto mode = op.value("mode", std::string(op.contains("hit") ? "hit" : "empty"));
  if (mode == "overlay")
    line.mode = StepMode::Overlay;
  else if (mode == "replace")
    line.mode = StepMode::Replace;
  else if (mode == "hit") {
    expect(op.contains("hit"), "Single-key mode needs a hit pitch");
    line.mode = StepMode::Hit;
  } else
    expect(mode == "empty", "Choose empty, overlay, replace or hit mode");
  expect(op.contains("line") && op.at("line").is_string(), "Supply tracker text in line");
  line.text = op.at("line").get<std::string>();
  return line;
}
}  // namespace

void editSteps(const json& song, json& pattern, const json& op) {
  const auto line = parse(op);
  // Only material on this track participates in conflict checks. Another
  // operation in the same batch may still be constructing the arrangement.
  auto temp = writeSong(Song::scratch());
  auto& p = temp["patterns"][0];
  p["rows"] = number(pattern, "rows", 1, kMaxRows, 64);
  auto& keep = p["notes"];
  auto& notes = pattern["notes"];
  if (notes.is_null()) notes = json::array();
  expect(notes.is_array(), "Expected pattern notes");
  auto onTrack = [&](const auto& n) { return n.at("track") == line.track + 1; };
  for (const auto& n : notes)
    if (onTrack(n)) keep.push_back(n);
  if (song.contains("harmony") && line.text.find_first_of("@[") != std::string::npos)
    temp["harmony"] = song.at("harmony");
  auto doc = readSong(temp);
  auto& focus = doc.patterns.front();
  auto result = applySteps(focus, doc.harmony, line);
  focus.notes = std::move(result.notes);
  auto after = writeSong(doc);
  notes.erase(std::remove_if(notes.begin(), notes.end(), onTrack), notes.end());
  for (auto& note : after["patterns"][0]["notes"]) notes.push_back(std::move(note));
}

json stepReport(const Song& s, const json& options, const PadNamer& pads) {
  keys(options, {"pattern", "order", "track", "from", "end", "pitch", "midi"});
  expect(options.contains("pattern") != options.contains("order"), "Supply a pattern or order");
  const int order = number(options, "order", 0, static_cast<int>(s.order.size()) - 1);
  const std::string id = order >= 0 ? s.order[order].pattern : options.at("pattern").get<std::string>();
  int i = s.index(id);
  expect(i >= 0, "Unknown pattern " + id);
  const auto& p = s.patterns[i];
  int track = number(options, "track", 1, kMaxTracks);
  if (track > 0) requireTrack(track - 1, s.trackCount());
  const int from = number(options, "from", 0, p.rows - 1, 0);
  const int end = number(options, "end", from + 1, p.rows, p.rows);
  const int pitch = number(options, "pitch", 0, 127);
  expect(track > 0 || pitch < 0, "Select one track for a single-pitch view");
  const bool midi = options.value("midi", false);
  auto ops = json::array();
  int uses = 0;
  for (const auto& part : s.order)
    if (part.pattern == id) uses += part.repeat;
  for (int t = 0; t < s.trackCount(); ++t) {
    if (track > 0 && t != track - 1) continue;
    if (pads && pitch < 0 && !midi) {
      std::set<int> used;
      for (const auto& n : p.notes)
        if (n.track == t && n.row >= from && n.row < end) used.insert(n.note);
      json lines = json::object();
      if (!used.empty() && !used.contains(-1))
        for (int key : used) {
          const auto name = pads(t, key);
          if (name.empty()) break;
          lines[name] = readSteps(p, t, from, end, s.rowsPerBeat, key, false).text;
        }
      if (!lines.empty() && lines.size() == used.size()) {
        ops.push_back({{"op", "steps"}, {"pattern", id}, {"track", t + 1}, {"from", from}, {"lines", std::move(lines)}, {"mode", "replace"}});
        continue;
      }
    }
    auto line = readSteps(p, t, from, end, s.rowsPerBeat, pitch, midi);
    json op = {{"op", "steps"},
               {"pattern", id},
               {"track", t + 1},
               {"from", from},
               {"line", std::move(line.text)},
               {"mode", pitch < 0 ? "replace" : "hit"}};
    if (pitch >= 0) op["hit"] = pitch;
    ops.push_back(std::move(op));
  }
  json out = {{"pattern", id},
              {"name", p.name},
              {"rows", p.rows},
              {"from", from},
              {"end", end},
              {"rows_per_beat", s.rowsPerBeat},
              {"beats_per_bar", s.beatsPerBar},
              {"uses", uses},
              {"pitches", "stored before order transpose"},
              {"middle_c", "C3 = 60"},
              {"ops", std::move(ops)},
              {"written", false}};
  if (order >= 0) {
    out["order"] = order;
    out["transpose"] = s.order[order].transpose;
  }
  return out;
}
}  // namespace ion
