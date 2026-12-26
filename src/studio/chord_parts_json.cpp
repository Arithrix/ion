#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "project/session.h"
#include "studio/chord_parts.h"
#include "studio/polyphony.h"
#include "studio/setup.h"

namespace ion {
namespace {
using json = nlohmann::json;
void check(bool ok, const std::string& reason) {
  if (!ok) throw std::invalid_argument(reason);
}
void fields(const json& obj, std::initializer_list<std::string_view> allowed) {
  check(obj.is_object(), "Expected an object");
  for (auto it = obj.begin(); it != obj.end(); ++it)
    check(std::find(allowed.begin(), allowed.end(), it.key()) != allowed.end(), "Unknown parts field: " + it.key());
}
int integer(const json& value, int lo, int hi, const std::string& label) {
  check(value.is_number_integer() && value >= lo && value <= hi,
        label + " must be an integer in " + std::to_string(lo) + ".." + std::to_string(hi));
  return value.get<int>();
}
int take(const json& obj, const char* key, int min, int max, int fallback) {
  return obj.contains(key) ? integer(obj.at(key), min, max, key) : fallback;
}
bool flag(const json& obj, const char* key) {
  check(!obj.contains(key) || obj.at(key).is_boolean(), std::string(key) + " must be true or false");
  return obj.value(key, false);
}
void range(const json& obj, PartPlan& plan) {
  plan.first = take(obj, "first", 0, kMaxDraftSlots - 1, 0);
  plan.end = take(obj, "end", 1, kMaxDraftSlots, -1);
  plan.ripple = flag(obj, "ripple");
}
}  // namespace
PartPlan readParts(const json& op) {
  fields(op, {"op", "order", "after_order", "row", "replace", "parts", "ripple", "first", "end", "start"});
  check(op.at("op") == "parts", "Expected a parts operation");
  check(op.contains("order") + op.contains("after_order") + op.contains("start") == 1,
        "Choose order and row, after_order, or start");
  PartPlan plan;
  if (op.contains("start")) {
    check(flag(op, "start") && !op.contains("row") && !op.contains("replace"), "Use start:true without row or replace");
    plan.destination = PartDestination::Start;
  } else if (op.contains("after_order")) {
    check(!op.contains("row") && !op.contains("replace"), "A fresh section does not accept row or replace");
    plan.order = integer(op.at("after_order"), 0, kMaxOrders - 1, "after_order");
  } else {
    plan.destination = flag(op, "replace") ? PartDestination::Replace : PartDestination::Cursor;
    plan.order = integer(op.at("order"), 0, kMaxOrders - 1, "order");
    plan.row = integer(op.at("row"), 0, kMaxRows - 1, "row");
  }
  range(op, plan);
  auto& parts = op.at("parts");
  check(parts.is_array() && !parts.empty() && parts.size() <= kMaxTracks, "Provide 1..256 parts");
  for (auto& row : parts) {
    fields(row, {"track", "pick", "play", "octave", "accent", "step", "voices"});
    int t = integer(row.at("track"), 1, kMaxTracks, "track") - 1;
    auto& p = plan.parts[t];
    check(p.pick == "off", "Assign each track only once");
    p.pick = row.at("pick").get<std::string>();
    check(p.pick != "off", "Omit unused parts");
    partLabel(p.pick);
    p.play = row.value("play", std::string("draft"));
    check(std::find(kPartStyles.begin(), kPartStyles.end(), p.play) != kPartStyles.end(), "Unknown part play mode");
    p.octave = take(row, "octave", -3, 3, 0);
    p.accent = take(row, "accent", -126, 126, 0);
    check(!row.contains("step") || (p.play != "draft" && p.play != "stack"), "Step requires a repeating play mode");
    p.step = take(row, "step", 1, 32, 1);
    check((p.pick == "voices") == row.contains("voices"), "Supply voices with pick voices only");
    if (p.pick == "voices") {
      const auto& voices = row.at("voices");
      check(voices.is_array() && !voices.empty() && voices.size() <= kMaxPlayVoices, "Choose 1..13 voices");
      for (auto& v : voices)
        p.voices.push_back(integer(v, p.voices.empty() ? 1 : p.voices.back() + 1, kMaxPlayVoices, "voice"));
    }
  }
  return plan;
}
json writeParts(const PartPlan& plan) {
  json op = {{"op", "parts"}, {"parts", json::array()}};
  if (plan.destination == PartDestination::Start)
    op["start"] = true;
  else if (plan.destination == PartDestination::Insert)
    op["after_order"] = plan.order;
  else {
    op["order"] = plan.order;
    op["row"] = plan.row;
    if (plan.destination == PartDestination::Replace) op["replace"] = true;
  }
  if (plan.first) op["first"] = plan.first;
  if (plan.end >= 0) op["end"] = plan.end;
  if (plan.ripple) op["ripple"] = true;
  for (int t = 0; t < kMaxTracks; ++t) {
    const auto& p = plan.parts[t];
    if (p.pick == "off") continue;
    json row = {{"track", t + 1}, {"pick", p.pick}};
    if (p.play != "draft") row["play"] = p.play;
    if (p.step != 1 && p.play != "draft" && p.play != "stack") row["step"] = p.step;
    if (p.octave) row["octave"] = p.octave;
    if (p.accent) row["accent"] = p.accent;
    if (!p.voices.empty()) row["voices"] = p.voices;
    op["parts"].push_back(std::move(row));
  }
  return op;
}
json partReport(const Session& s, const json& obj) {
  fields(obj, {"layout", "track", "order", "row", "replace", "first", "end", "ripple", "start"});
  const auto layout = obj.value("layout", std::string("split"));
  auto plan = presetParts(s, take(obj, "track", 1, kMaxTracks, 1) - 1, layout);
  range(obj, plan);
  plan.order = take(obj, "order", 0, kMaxOrders - 1, 0);
  if (obj.contains("start")) {
    check(flag(obj, "start") && !obj.contains("order") && !obj.contains("row") && !obj.contains("replace"),
          "Use start without order, row or replace");
    plan.destination = PartDestination::Start;
  } else if (obj.contains("row")) {
    plan.destination = flag(obj, "replace") ? PartDestination::Replace : PartDestination::Cursor;
    plan.row = take(obj, "row", 0, kMaxRows - 1, 0);
  } else
    check(!obj.contains("replace"), "Use replace with row");
  auto score = scoreParts(s.song(), plan);
  auto next = placeParts(s.song(), plan, score);
  json result = {{"start", plan.destination == PartDestination::Start},
                 {"layout", layout},
                 {"op", writeParts(plan)},
                 {"rows", score.isolated.totalRows()},
                 {"notes", score.notes},
                 {"order", next.order},
                 {"pattern", next.song.order[next.order].pattern},
                 {"row", next.row},
                 {"uses", next.uses},
                 {"inserted", next.added},
                 {"replaced", next.replaced},
                 {"parts", json::array()},
                 {"warnings", json::array()}};
  for (int t = 0; t < s.trackCount(); ++t)
    if (score.active[t]) {
      const auto& p = score.stats[t];
      const auto caps = polyphony(s, t);
      const auto type = s.track(t).engine;
      result["parts"].push_back({{"track", t + 1},
                                 {"name", s.song().names[t]},
                                 {"engine", engineKey(type)},
                                 {"pick", plan.parts[t].pick},
                                 {"min_note", p.low},
                                 {"max_note", p.high},
                                 {"notes", p.notes},
                                 {"slots", p.slots},
                                 {"peak_keys", p.peak},
                                 {"voices", caps.current}});
      std::string warning;
      if (type == EngineType::None && !s.song().midiOut.tracks[t].channel)
        warning = "Missing instrument · supply a sound in tracks or use setup";
      else if (caps.current && caps.current < p.peak)
        warning = std::to_string(p.peak) + " keys and " + std::to_string(caps.current) + " voices";
      if (!warning.empty()) result["warnings"].push_back("Track " + std::to_string(t + 1) + " · " + warning);
    }
  if (next.uses > 1) result["warnings"].push_back("Linked pattern · " + std::to_string(next.uses) + " uses");
  return result;
}
}  // namespace ion
