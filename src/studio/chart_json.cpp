#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "studio/chart.h"

namespace ion {
namespace {
using nlohmann::json;
int integer(const json& obj, const char* key, int lo, int hi, int fallback) {
  if (!obj.contains(key)) return fallback;
  const auto& value = obj.at(key);
  if (!value.is_number_integer() || value < lo || value > hi)
    throw std::invalid_argument(std::string(key) + " must be an integer in " + std::to_string(lo) + ".." +
                                std::to_string(hi));
  return value.get<int>();
}
}  // namespace
Chart readChart(const json& op) {
  if (!op.is_object() || op.at("op") != "chart") throw std::invalid_argument("Expected a chart operation");
  for (auto it = op.begin(); it != op.end(); ++it) {
    auto& key = it.key();
    if (key != "op" && key != "line" && key != "at" && key != "mode" && key != "color" && key != "rows")
      throw std::invalid_argument("Unknown chart field: " + key);
  }
  Chart choice;
  choice.line = op.at("line").get<std::string>();
  choice.mode = op.value("mode", choice.mode);
  choice.rows = integer(op, "rows", 1, kMaxRows, 0);
  choice.color = integer(op, "color", 3, 13, 3);
  choice.at = integer(op, "at", 0, kMaxDraftSlots, -1);
  return choice;
}
json chartOperation(const Chart& chart) {
  json op = {{"op", "chart"}, {"mode", chart.mode}, {"line", chart.line}};
  if (chart.at >= 0) op["at"] = chart.at;
  if (chart.color != 3) op["color"] = chart.color;
  if (chart.rows) op["rows"] = chart.rows;
  return op;
}
json chartReport(const Song& song, const json& fields) {
  bool added = fields.contains("line");
  if (!added && !fields.empty()) throw std::invalid_argument("Chart options require --line");
  ChartResult result;
  json operation;
  if (added) {
    auto op = fields;
    op["op"] = "chart";
    const auto request = readChart(op);
    result = applyChart(song, request);
    operation = chartOperation(request);
  } else
    result.harmony = song.harmony;
  const auto& h = result.harmony;
  bool references = false;
  auto line = chartLine(h, references);
  if (!added && !line.empty()) operation = chartOperation({line, "replace"});
  auto voices = voiceDraft(h);
  Song document;
  document.harmony = h;
  auto draft = writeSong(document).at("harmony").at("draft");
  auto slots = json::array();
  int start = 0;
  for (size_t i = 0; i < voices.size(); ++i) {
    const auto& voice = voices[i];
    const int count = h.draft[i].rows;
    slots.push_back({{"slot", i},
                     {"name", voice.name},
                     {"degree", voice.degree},
                     {"pitches", voice.pitches},
                     {"row", start},
                     {"rows", count},
                     {"chord", std::move(draft.at(i))}});
    start += count;
  }
  return {{"line", line},
          {"op", std::move(operation)},
          {"references", references},
          {"key", pitchClass(h.key)},
          {"scale", h.scale},
          {"smooth", h.smooth},
          {"bar_rows", song.rowsPerBeat * song.beatsPerBar},
          {"slots", std::move(slots)},
          {"rows", start},
          {"first", result.start},
          {"added", result.count},
          {"removed", result.removed},
          {"new_rows", result.rows},
          {"bars", result.bars},
          {"written", false},
          {"trial", added}};
}
}  // namespace ion
