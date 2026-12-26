// JSON Schema for the agent contract. Semantic constraints such as musical
// bounds and parameter availability are checked by the dry-run command.
#include <algorithm>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>

#include "library/sample_index.h"
#include "project/media.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/bounce.h"
#include "studio/chord_play.h"
#include "studio/chord_parts.h"
#include "studio/chart.h"
#include "studio/chord_search.h"
#include "studio/comp.h"
#include "studio/effect_preset.h"
#include "studio/groove.h"
#include "studio/steps.h"
#include "library/drum_sounds.h"
#include "studio/motion.h"
#include "studio/next_chord.h"
#include "studio/setup.h"
#include "studio/scenes.h"
#include "studio/sounds.h"
#include "studio/stretch.h"

namespace ion {
namespace {
using json = nlohmann::json;

json integer(int lo, int hi) {
  return {{"type", "integer"}, {"minimum", lo}, {"maximum", hi}};
}
json real(double lo, double hi) {
  return {{"type", "number"}, {"minimum", lo}, {"maximum", hi}};
}
json string(int n, int min = 0) {
  return {{"type", "string"}, {"minLength", min}, {"maxLength", n}};
}
json constant(std::string_view name) {
  return {{"const", name}};
}
json ref(std::string name) {
  return {{"$ref", "#/definitions/" + name}};
}
json keyOrName(int lo) {
  return {{"anyOf", json::array({integer(lo, 127), string(64, 1)})},
          {"description", "MIDI number, a pitch such as \"C3\" (60), or on a drum track a pad's name such as \"kick\""}};
}
json choices(json values) {
  return {{"enum", std::move(values)}};
}
json anyOf(json variants) {
  return {{"anyOf", std::move(variants)}};
}
json array(json item, int max, int min = 0) {
  return {{"type", "array"}, {"minItems", min}, {"maxItems", max}, {"items", std::move(item)}};
}
json object(json properties, json required = json::array()) {
  return {{"type", "object"},
          {"properties", std::move(properties)},
          {"required", std::move(required)},
          {"additionalProperties", false}};
}
const json flag = {{"type", "boolean"}};
const json number = {{"type", "number"}};
const json nullableTarget = anyOf({string(96, 1), {{"type", "null"}}});
const json track = integer(1, kMaxTracks);
const json row = integer(0, kMaxRows - 1);
const json id = string(32, 1);
const json curve = choices({"hold", "linear", "smooth"});
const json rowLength = integer(1, kMaxRows);
const json cueId = {{"type", "string"}, {"minLength", 1}, {"maxLength", 48}, {"pattern", "^[a-zA-Z0-9_-]+$"}};
const json cueStatus = choices({"marker", "open", "done"});
const json cueFields = {{"id", cueId},
                        {"title", string(96, 1)},
                        {"detail", string(kCueText)},
                        {"owner", string(48)},
                        {"status", cueStatus},
                        {"track", integer(0, kMaxTracks)},
                        {"row", integer(-1, kMaxSongRows - 1)},
                        {"end", integer(0, kMaxSongRows)}};
const json pitchDelta = integer(-127, 127);
const json velocity = integer(1, 127);
const json unit = real(0, 1);
const json gate = real(.001, kMaxRows);
const json delay = {{"type", "number"}, {"minimum", 0}, {"exclusiveMaximum", 1}};
const json chance = integer(0, 100);
const json ratchet = integer(1, 16);
const json channel = anyOf({integer(1, 16), constant("any")});
constexpr EngineType kEngines[]{EngineType::None,   EngineType::Fm,   EngineType::Drum, EngineType::Sampler,
                                EngineType::Plaits, EngineType::Acid, EngineType::Chip};
json engines() {
  json result = json::array();
  for (const auto engine : kEngines) result.push_back(engineKey(engine));
  return result;
}
json effects() {
  json result = json::array();
  for (int i = 0; i < kEffectTypes; ++i) result.push_back(effectKey(static_cast<EffectType>(i)));
  return result;
}
json effectPresetIds() {
  auto result = json::object();
  for (int i = 1; i < kEffectTypes; ++i) {
    const auto type = static_cast<EffectType>(i);
    auto& ids = result[effectKey(type)];
    for (const auto& item : factoryEffects(type)) ids.push_back(item.id);
  }
  return result;
}
// Every scope name, without listing 256 tracks one by one.
json scopes() {
  json result = {"track1 to track" + std::to_string(kMaxTracks)};
  for (int i = kMasterScope; i < kScopeCount; ++i) result.push_back(scopeKey(i));
  return result;
}
json scopeName() {
  std::string names;
  for (int i = kMasterScope; i < kScopeCount; ++i) names += "|" + scopeKey(i);
  return {{"type", "string"}, {"pattern", "^(track[1-9][0-9]{0,2}" + names + ")$"}};
}

void songSchemas(json& defs) {
  json scalesList = json::array(), qualitiesList = json::array();
  for (const auto& s : scales()) scalesList.push_back(s.id);
  for (const auto& q : qualities()) qualitiesList.push_back(q.id);
  auto custom = array(integer(0, 36), 12);
  custom["uniqueItems"] = true;
  auto voiceNumbers = array(integer(1, kMaxPlayVoices), kMaxPlayVoices, 1);
  voiceNumbers["uniqueItems"] = true;
  auto step = object({{"pick", choices(kPlayPicks)},
                      {"voices", voiceNumbers},
                      {"accent", integer(-126, 126)},
                      {"gate", anyOf({real(0, 0), real(.05, 1)})}},
                     {"pick"});
  step["if"] = {{"properties", {{"pick", constant("voices")}}}};
  step["then"] = {{"required", {"voices"}}};
  step["else"] = {{"not", {{"required", {"voices"}}}}};
  defs["playStep"] = step;
  auto play = object({{"mode", choices(kPlayModes)},
                      {"step_rows", integer(1, 32)},
                      {"steps", array(ref("playStep"), kMaxPlaySteps, 1)}},
                     {"mode"});
  play["if"] = {{"properties", {{"mode", constant("custom")}}}};
  play["then"] = {{"required", {"steps"}}};
  play["else"] = {{"not", {{"required", {"steps"}}}}};
  defs["chordPlay"] = play;
  auto chord = object({{"degree", integer(1, 7)},
                       {"accidental", integer(-1, 1)},
                       {"quality", choices(qualitiesList)},
                       {"inversion", integer(0, 11)},
                       {"octave", integer(-10, 10)},
                       {"voicing", choices(voicings())},
                       {"bass", integer(-1, 11)},
                       {"custom", custom},
                       {"octaves", array(integer(-10, 10), kMaxPlayVoices)},
                       {"rows", rowLength},
                       {"velocity", velocity},
                       {"gate", real(.05, 1)},
                       {"play", ref("chordPlay")},
                       {"strum", real(-.95, .95)}},
                      {"degree"});
  auto named = chord;
  named["properties"]["symbol"] = string(96, 1);
  named["required"] = {"symbol"};
  for (auto k : {"degree", "accidental", "quality", "custom", "bass"}) named["properties"].erase(k);
  auto patch = chord;
  patch.erase("required");
  defs["chordPatch"] = anyOf({patch, named});
  chord["if"] = {{"properties", {{"quality", constant("custom")}}}, {"required", {"quality"}}};
  chord["then"] = {{"required", {"custom"}}, {"properties", {{"custom", array(integer(0, 36), 12, 1)}}}};
  defs["chord"] = anyOf({chord, named});
  defs["idea"] = object({{"name", string(48, 1)},
                         {"key", integer(0, 11)},
                         {"octave", integer(0, 6)},
                         {"scale", choices(scalesList)},
                         {"smooth", flag},
                         {"draft", array(ref("chord"), 128, 1)}},
                        {"name", "draft"});
  const auto padId = integer(1, kChordPadCount);
  defs["chordPad"] =
      object({{"pad", padId}, {"trigger", integer(0, 127)}, {"label", string(32)}, {"chord", ref("chord")}}, {"pad"});
  defs["harmony"] = object({{"key", integer(0, 11)},
                            {"octave", integer(0, 6)},
                            {"scale", choices(scalesList)},
                            {"smooth", flag},
                            {"draft", array(ref("chord"), 128)},
                            {"favorites", array(ref("chord"), 32)},
                            {"pads", array(ref("chordPad"), kChordPadCount)},
                            {"pad_thru", flag},
                            {"ideas", array(ref("idea"), kMaxChordIdeas)}});
  defs["point"] = object({{"row", real(0, kMaxSongRows)}, {"value", number}, {"curve", curve}}, {"row", "value"});
  defs["lane"] =
      object({{"target", string(96, 1)}, {"points", array(ref("point"), kMaxSongRows * 8 + 1)}, {"enabled", flag}},
             {"target", "points"});
  defs["note"] = object({{"row", row},
                         {"track", track},
                         {"note", keyOrName(-1)},
                         {"velocity", velocity},
                         {"gate", gate},
                         {"delay", delay},
                         {"chance", chance},
                         {"ratchet", ratchet}},
                        {"row", "track", "note"});
  defs["note"]["description"] =
      "Zero-based row and one-based strip. Pitch -1 releases sequenced notes on this strip. Gate and delay use rows.";
  defs["notePatch"] = defs["note"];
  defs["notePatch"].erase("required");
  defs["notePatch"]["minProperties"] = 1;
  defs["cellNote"] = defs["note"];
  defs["cellNote"]["properties"].erase("row");
  defs["cellNote"]["properties"].erase("track");
  defs["cellNote"]["required"] = {"note"};
  defs["noteMatch"] =
      object({{"row", row}, {"track", track}, {"note", keyOrName(-1)}, {"delay", delay}}, {"row", "track", "note"});
  defs["clip"] = object({{"file", string(4096, 1)},
                         {"row", real(0, kMaxRows)},
                         {"length", {{"type", "number"}, {"exclusiveMinimum", 0}, {"maximum", kMaxRows}}},
                         {"track", track},
                         {"offset", real(0, 86400)},
                         {"gain", real(-96, 24)},
                         {"pitch", real(-36, 36)},
                         {"fade_in", real(0, 60000)},
                         {"fade_out", real(0, 60000)},
                         {"fade_in_curve", choices({"linear", "smooth", "power"})},
                         {"fade_out_curve", choices({"linear", "smooth", "power"})},
                         {"mode", choices({"once", "loop", "fit", "stretch"})},
                         {"beats", real(0, 4096)},
                         {"span", real(0, 86400)},
                         {"trim_in", real(0, kMaxRows)},
                         {"trim_out", real(0, kMaxRows)},
                         {"carry_in", real(0, kMaxRows)},
                         {"carry_out", real(0, kMaxRows)},
                         {"reverse", flag}},
                        {"file", "row", "length", "track"});
  defs["clip"]["description"] =
      "Offset and source span in seconds. Zero span means all remaining audio. Fit selects a playback rate "
      "automatically. Stretch loops the source at the song's tempo without changing its pitch and needs beats, how long "
      "the source lasts. The loop operation fills that in. "
      "Gain in dB, pitch in semitones, fades in milliseconds. Row, length, trims and fade carry use tracker rows.";
  defs["clipPatch"] = defs["clip"];
  defs["clipPatch"].erase("required");
  defs["clipPatch"]["minProperties"] = 1;
  auto songClip = defs["clip"];
  for (auto key : {"row", "length", "trim_in", "trim_out", "carry_in", "carry_out"})
    songClip["properties"][key]["maximum"] = kMaxSongRows;
  defs["songClip"] = songClip;
  songClip.erase("required");
  songClip["minProperties"] = 1;
  defs["songClipPatch"] = songClip;
  defs["pattern"] = object({{"id", id},
                            {"name", string(96)},
                            {"rows", rowLength},
                            {"notes", array(ref("note"), kMaxTracks * kMaxRows * kMaxPoly)},
                            {"clips", array(ref("clip"), kMaxClips)},
                            {"automation", array(ref("lane"), kMaxLanes)}},
                           {"id"});
  defs["order"] = object({{"pattern", id},
                          {"label", string(96)},
                          {"repeat", integer(1, 64)},
                          {"transpose", integer(-48, 48)},
                          {"bpm", anyOf({{{"const", 0}}, real(20, 400)})}},
                         {"pattern"});
  defs["orderPatch"] = defs["order"];
  defs["orderPatch"].erase("required");
  defs["midiRoute"] = object({{"channel", integer(0, 16)},
                              {"program", integer(0, 128)},
                              {"transpose", integer(-48, 48)},
                              {"thru", flag},
                              {"expression", flag},
                              {"cc", array(anyOf({integer(0, 0), integer(2, 63), integer(65, 119)}), kMidiOutSlots)}});
  defs["midiRouting"] =
      object({{"clock", choices({"off", "pulse", "transport"})}, {"delay_ms", integer(0, 200)}, {"audition", flag}});
  defs["midiRouting"]["patternProperties"]["^track([1-9][0-9]?|1[0-9][0-9]|2[0-4][0-9]|25[0-6])$"] = ref("midiRoute");
  auto cue = cueFields;
  cue["replies"] = array(object({{"by", string(32, 1)}, {"text", string(kCueText, 1)}}, {"by", "text"}), kCueReplies);
  defs["cue"] = object(cue, {"id", "title"});
  defs["song"] = object({{"bpm", real(20, 400)},
                         {"cues", array(ref("cue"), kMaxCues)},
                         {"clips", array(ref("songClip"), kMaxSongClips)},
                         {"rows_per_beat", integer(1, 24)},
                         {"beats_per_bar", integer(1, 16)},
                         {"swing", real(0, .75)},
                         {"seed", integer(INT32_MIN, INT32_MAX)},
                         {"note_chase", choices({"pitched", "all", "off"})},
                         {"midi_out", ref("midiRouting")},
                         {"track_names", array(string(48), kMaxTracks, 1)},
                         {"group_names", array(string(48), kGroupCount, kGroupCount)},
                         {"patterns", array(ref("pattern"), kMaxPatterns, 1)},
                         {"order", array(ref("order"), kMaxOrders, 1)},
                         {"automation", array(ref("lane"), kMaxLanes)},
                         {"harmony", ref("harmony")}},
                        {"patterns", "order"});
  defs["songPatch"] = defs["song"];
  defs["songPatch"].erase("required");
  defs["songPatch"]["description"] =
      "Only named properties change. Arrays replace the previous array. Use ops to keep other entries.";
}

json operations() {
  json ops = json::array();
  for (const std::string action : {"add", "update", "reply", "remove"}) {
    json fields = (action == "add" || action == "update") ? cueFields : json{{"id", cueId}};
    fields["op"] = constant("cue");
    fields["action"] = constant(action);
    json required = {"op", "action", "id"};
    if (action == "add") required.push_back("title");
    if (action == "reply") {
      fields["by"] = string(32, 1);
      fields["text"] = string(kCueText, 1);
      fields["status"] = cueStatus;
      required.push_back("by");
      required.push_back("text");
    }
    auto op = object(fields, required);
    if (action == "update") op["minProperties"] = 4;
    ops.push_back(std::move(op));
  }
  ops.push_back(object({{"op", constant("pattern")},
                        {"pattern", id},
                        {"name", string(96)},
                        {"rows", rowLength},
                        {"copy", id},
                        {"ripple", flag}},
                       {"op", "pattern"}));
  for (std::string name : {"notes", "clips"}) {
    auto items =
        name == "notes" ? array(ref("note"), kMaxTracks * kMaxRows * kMaxPoly) : array(ref("clip"), kMaxClips);
    ops.push_back(object({{"op", constant(name)}, {"pattern", id}, {"items", items}, {"replace", flag}},
                         {"op", "pattern", "items"}));
  }
  ops.push_back(object({{"op", constant("clips")},
                        {"scope", constant("song")},
                        {"items", array(ref("songClip"), kMaxSongClips)},
                        {"replace", flag}},
                       {"op", "scope", "items"}));
  ops.push_back(object({{"op", constant("loop")},
                        {"pattern", id},
                        {"scope", constant("song")},
                        {"track", track},
                        {"file", string(4096, 1)},
                        {"row", real(0, kMaxSongRows)},
                        {"length", {{"type", "number"}, {"exclusiveMinimum", 0}, {"maximum", kMaxSongRows}}},
                        {"beats", real(0.25, 4096)},
                        {"bpm", real(20, 400)},
                        {"pitch", real(-36, 36)},
                        {"key", string(8, 1)},
                        {"gain", real(-96, 24)},
                        {"offset", real(0, 86400)},
                        {"seconds", real(0.02, 300)},
                        {"replace", flag}},
                       {"op", "track", "file"}));
  ops.back()["description"] =
      "Place an audio loop that follows the song's tempo. Its tempo comes from beats, bpm, its name or the sample index. "
      "key transposes it from its own key to this one, by at most 6 semitones. Length is in rows and defaults to the rest of the pattern. "
      "offset and seconds take one phrase of the file, as ion-song phrases lists them: it plays once, as long as it lasts at the song's tempo.";
  for (std::string action : {"update", "remove", "copy"}) {
    json properties = {{"op", constant("note")},
                       {"action", constant(action)},
                       {"pattern", id},
                       {"index", integer(0, kMaxRows * kMaxPoly * kMaxTracks - 1)},
                       {"match", ref("noteMatch")}};
    json required = {"op", "action", "pattern"};
    if (action != "remove") properties["changes"] = ref("notePatch");
    if (action == "update") required.push_back("changes");
    if (action == "copy") properties["to_pattern"] = id;
    auto entry = object(properties, required);
    entry["anyOf"] = {{{"required", {"index"}}}, {{"required", {"match"}}}};
    if (action == "copy")
      entry["allOf"] = json::array({anyOf({{{"required", {"changes"}}}, {{"required", {"to_pattern"}}}})});
    ops.push_back(std::move(entry));
  }
  for (std::string content : {"items", "chord"}) {
    auto field = content == "chord" ? ref("chord") : array(ref("cellNote"), kMaxPoly, 1);
    if (content == "chord") {
      const json stackOnly = {{"type", "object"}, {"properties", {{"mode", constant("stack")}}}};
      const json cellChord = {{"type", "object"}, {"properties", {{"play", stackOnly}}}};
      field = {{"allOf", json::array({field, cellChord})}};
    }
    ops.push_back(object({{"op", constant("cell")},
                          {"pattern", id},
                          {"row", row},
                          {"track", track},
                          {content, field},
                          {"replace", flag}},
                         {"op", "pattern", "row", "track", content}));
  }
  {
    const auto index = integer(0, kMaxDraftSlots - 1);
    auto pins = array(index, kMaxDraftSlots);
    pins["uniqueItems"] = true;
    auto pitches = array(integer(0, 127), kMaxPlayVoices, 1);
    pitches["uniqueItems"] = true;
    const auto steps = anyOf({integer(-10, -1), integer(1, 10)});
    ops.push_back(object({{"op", constant("lead")},
                          {"action", constant("fit")},
                          {"profile", choices({"flow", "compact", "open"})},
                          {"loop", flag},
                          {"pins", pins},
                          {"keep_bass", flag},
                          {"keep_top", flag},
                          {"low", integer(0, 127)},
                          {"high", integer(0, 127)}},
                         {"op", "action"}));
    ops.push_back(object({{"op", constant("lead")},
                          {"action", constant("move")},
                          {"index", index},
                          {"voice", integer(1, kMaxPlayVoices)},
                          {"steps", steps}},
                         {"op", "action", "index", "voice", "steps"}));
    ops.push_back(
        object({{"op", constant("lead")}, {"action", constant("set")}, {"index", index}, {"pitches", pitches}},
               {"op", "action", "index", "pitches"}));
    ops.push_back(object({{"op", constant("lead")}, {"action", choices({"freeze", "release"})}, {"index", index}},
                         {"op", "action"}));
  }
  for (const std::string source : {"play", "source"}) {
    auto val = source == "play" ? ref("chordPlay") : integer(0, kMaxDraftSlots - 1);
    ops.push_back(object({{"op", constant("play_chords")},
                          {source, val},
                          {"start_slot", integer(0, kMaxDraftSlots - 1)},
                          {"count", integer(1, kMaxDraftSlots)}},
                         {"op", source}));
  }
  for (const char* selection : {"take", "picks"}) {
    const auto values =
        std::string_view(selection) == "take" ? integer(1, kMaxPasses) : array(integer(0, kMaxPasses), kMaxRows, 1);
    ops.push_back(object({{"op", constant("comp")},
                          {"file", string(4096, 1)},
                          {"pattern", id},
                          {"row", row},
                          {"track", track},
                          {"order", integer(0, kMaxOrders - 1)},
                          {"repeat", integer(0, 63)},
                          {"mode", choices({"place", "update", "replace"})},
                          {"fade_ms", integer(0, 100)},
                          {selection, values}},
                         {"op", "file", selection}));
  }
  ops.push_back(object({{"op", constant("clip")},
                        {"scope", constant("song")},
                        {"index", integer(0, kMaxSongClips - 1)},
                        {"action", constant("crossfade")},
                        {"with", integer(0, kMaxSongClips - 1)},
                        {"curve", choices({"linear", "smooth", "power"})}},
                       {"op", "scope", "index", "action", "with"}));
  for (bool absolute : {false, true}) {
    const auto clipIndex = integer(0, (absolute ? kMaxSongClips : kMaxClips) - 1);
    const auto clipRow = real(0, absolute ? kMaxSongRows : kMaxRows);
    const auto name = absolute ? "scope" : "pattern";
    const auto owner = absolute ? constant("song") : id;
    ops.push_back(object({{"op", constant("clip")},
                          {name, owner},
                          {"index", clipIndex},
                          {"action", constant("update")},
                          {"changes", ref(absolute ? "songClipPatch" : "clipPatch")}},
                         {"op", name, "index", "action", "changes"}));
    ops.push_back(object({{"op", constant("clip")},
                          {name, owner},
                          {"index", clipIndex},
                          {"action", constant("split")},
                          {"row", clipRow}},
                         {"op", name, "index", "action", "row"}));
    ops.push_back(object({{"op", constant("clip")},
                          {name, owner},
                          {"index", clipIndex},
                          {"action", choices({"trim", "erase"})},
                          {"from", clipRow},
                          {"end", clipRow}},
                         {"op", name, "index", "action", "from", "end"}));
    ops.push_back(object({{"op", constant("clip")},
                          {name, owner},
                          {"index", clipIndex},
                          {"action", constant("copy")},
                          {"row", clipRow},
                          {"track", track},
                          {"to_pattern", id}},
                         {"op", name, "index", "action", "row"}));
    if (!absolute)
      ops.push_back(object({{"op", constant("clip")},
                            {"pattern", id},
                            {"index", clipIndex},
                            {"action", constant("copy")},
                            {"row", real(0, kMaxSongRows)},
                            {"track", track},
                            {"to_scope", constant("song")}},
                           {"op", "pattern", "index", "action", "row", "to_scope"}));
    ops.push_back(object(
        {{"op", constant("clip")}, {name, owner}, {"index", clipIndex}, {"action", choices({"reveal", "remove"})}},
        {"op", name, "index", "action"}));
  }
  auto lane = object({{"op", constant("lane")},
                      {"pattern", id},
                      {"target", string(96, 1)},
                      {"enabled", flag},
                      {"remove", flag},
                      {"points", array(ref("point"), kMaxSongRows * 8 + 1)}},
                     {"op", "target"});
  lane["anyOf"] = json::array({json{{"required", {"points"}}},
                               json{{"required", {"remove"}}, {"properties", {{"remove", {{"const", true}}}}}}});
  ops.push_back(lane);
  ops.push_back(object({{"op", constant("point")},
                        {"target", string(96, 1)},
                        {"pattern", id},
                        {"row", real(0, kMaxSongRows)},
                        {"value", number},
                        {"curve", curve},
                        {"remove", flag}},
                       {"op", "target", "row"}));
  for (auto& wave : waves) {
    json fields = {{"op", constant("curve")},
                   {"action", constant("draw")},
                   {"wave", constant(wave.key)},
                   {"target", string(96, 1)},
                   {"pattern", id},
                   {"from", real(0, kMaxSongRows)},
                   {"through", real(0, kMaxSongRows)},
                   {"a", number},
                   {"b", number},
                   {"cycles", integer(1, wave.repeats ? 128 : 1)},
                   {"knob", flag},
                   {"replace", flag}};
    if (wave.split) fields["split"] = real(.01, .99);
    if (wave.random) fields["seed"] = integer(0, 65535);
    auto def = object(fields, {"op", "action", "wave", "target", "from", "through", "a", "b"});
    def["description"] = wave.description;
    ops.push_back(def);
  }
  for (std::string mode : {"copy", "move", "remove", "reverse", "thin", "scale", "shape"}) {
    json properties = {{"op", constant("curve")}, {"action", constant(mode)},      {"target", string(96, 1)},
                       {"pattern", id},           {"from", real(0, kMaxSongRows)}, {"through", real(0, kMaxSongRows)}};
    json required = {"op", "action", "target", "from", "through"};
    if (mode == "move" || mode == "copy") {
      properties.update({{"row", real(0, kMaxSongRows)},
                         {"length", real(0, kMaxSongRows)},
                         {"replace", flag},
                         {"to_target", string(96, 1)},
                         {"to_pattern", anyOf({id, {{"type", "null"}}})}});
      required.push_back("row");
    } else if (mode == "shape") {
      properties["curve"] = curve;
      required.push_back("curve");
    } else if (mode == "scale") {
      properties.update({{"factor", number}, {"offset", number}});
    } else if (mode == "thin") {
      properties["tolerance"] = {{"type", "number"}, {"minimum", 0}};
      required.push_back("tolerance");
    }
    auto definition = object(properties, required);
    if (mode == "scale")
      definition["anyOf"] = json::array({json{{"required", {"factor"}}}, json{{"required", {"offset"}}}});
    ops.push_back(definition);
  }
  {
    auto pitches = array(integer(0, 127), 128, 1);
    pitches["uniqueItems"] = true;
    auto step = object({{"shift", real(-50, 50)}, {"velocity", real(1, 127)}, {"gate", gate}});
    auto source = object({{"pattern", id}, {"track", track}, {"from", row}, {"end", rowLength},
                          {"pitches", pitches}, {"cycle", integer(1, kGrooveSteps)}}, {"track"});
    auto op = object({{"op", constant("groove")}, {"pattern", id}, {"track", track}, {"last_track", track},
                      {"from", row}, {"end", rowLength}, {"pitches", pitches}, {"divisions", integer(1, 24)},
                      {"group", real(0, 50)}, {"strength", real(0, 100)}, {"accent", real(0, 100)},
                      {"length", real(0, 100)}, {"offset", real(-100, 100)}, {"swing", real(0, 75)},
                      {"jitter", real(0, 50)}, {"dynamics", integer(0, 64)}, {"seed", integer(0, 65535)},
                      {"steps", array(anyOf({step, {{"type", "null"}}}), kGrooveSteps, 1)}, {"source", source}},
                     {"op", "pattern", "track"});
    op["not"] = {{"required", {"steps", "source"}}};
    op["description"] = "Adjust attacks in [from,end). Strength pulls to grid or template. Offsets, swing, group and jitter are percentages of one division. Use source or steps with accent and length.";
    ops.push_back(std::move(op));
  }
  {
    auto op = object({{"op", constant("chart")}, {"line", string(static_cast<int>(kMaxChartBytes), 1)},
                      {"mode", choices(kChartModes)}, {"at", integer(0, kMaxDraftSlots)},
                      {"rows", rowLength}, {"color", choices(kChartColors)}}, {"op", "line"});
    op["if"] = {{"required", {"mode"}}, {"properties", {{"mode", choices({"insert", "slot"})}}}};
    op["then"] = {{"required", {"at"}}};
    op["else"] = {{"not", {{"required", {"at"}}}}};
    op["description"] = "Edit the chord draft with symbols or scale degrees 1–7. Use degree.9 for a ninth, "
                        ":8 for eight rows, :2b for two beats, *N to repeat, - to extend and @0 for an existing slot. "
                        "Barlines divide one bar among each group. Insert or slot requires a zero-based at.";
    ops.push_back(std::move(op));
  }
  {
    auto picks = json::array();
    for (auto pick : kPartPicks) if (pick != "off") picks.push_back(pick);
    auto keys = array(integer(1, kMaxPlayVoices), kMaxPlayVoices, 1);
    keys["uniqueItems"] = true;
    auto part = object({{"track", track}, {"pick", choices(picks)}, {"voices", keys},
                        {"play", choices(kPartStyles)}, {"step", integer(1, 32)}, {"octave", integer(-3, 3)},
                        {"accent", integer(-126, 126)}}, {"track", "pick"});
    part["if"] = {{"properties", {{"pick", constant("voices")}}}};
    part["then"] = {{"required", {"voices"}}};
    part["else"] = {{"not", {{"required", {"voices"}}}}};
    part["dependencies"]["step"] = {{"required", {"play"}}, {"properties", {{"play", {{"not", choices({"draft", "stack"})}}}}}};
    auto op = object({{"op", constant("parts")}, {"order", integer(0, kMaxOrders - 1)},
                      {"after_order", integer(0, kMaxOrders - 1)}, {"start", {{"type","boolean"},{"const",true}}},
                      {"row", row}, {"parts", array(part, kMaxTracks, 1)},
                      {"replace", flag}, {"ripple", flag}, {"first", integer(0, kMaxDraftSlots - 1)},
                      {"end", integer(1, kMaxDraftSlots)}}, {"op", "parts"});
    op["if"] = {{"anyOf", {{{"required", {"after_order"}}}, {{"required", {"start"}}}}}};
    op["then"] = {{"not", {{"anyOf", {{{"required", {"start", "after_order"}}}, {{"required", {"order"}}},
                                         {{"required", {"row"}}}, {{"required", {"replace"}}}}}}}};
    op["else"] = {{"required", {"order", "row"}}};
    op["description"] = "Split draft voices across tracks. Use start:true to fit one empty section, after_order for new patterns or order and row. "
                        "Draft keeps exact attacks. Other play modes perform selected voices independently. "
                        "Bass folds the actual low note to 36..47. Voices count from 1, slots from 0, end exclusive.";
    ops.push_back(std::move(op));
  }
  {
    auto op = object({{"op", constant("steps")}, {"pattern", id}, {"track", track}, {"from", row},
                      {"line", string(static_cast<int>(kMaxStepText), 1)}, {"hit", keyOrName(0)},
                      {"lines", {{"type", "object"}, {"minProperties", 1}, {"maxProperties", 128},
                                 {"additionalProperties", string(static_cast<int>(kMaxStepText), 1)}}},
                      {"mode", choices({"empty", "overlay", "replace", "hit"})},
                      {"stride", rowLength}, {"repeat", rowLength},
                      {"velocity", velocity}, {"gate", gate}, {"delay", delay}, {"chance", chance}, {"ratchet", ratchet}},
                     {"op", "pattern", "track"});
    op["oneOf"] = json::array({{{"required", {"line"}}}, {{"required", {"lines"}}}});
    op["if"] = {{"required", {"mode"}}, {"properties", {{"mode", constant("hit")}}}};
    op["then"] = {{"anyOf", json::array({{{"required", {"hit"}}}, {{"required", {"lines"}}}})}};
    op["description"] = "Space-separated tracker cells. C3 = MIDI 60. Use . rest, - tie, ! cut, x hit, X accent. "
                        "Stack with +, [symbol] for a chord or @0 for a voiced draft slot. Suffixes :v :g :d :p :r "
                        "set velocity, gate in rows, delay, chance and ratchet. Repeat a token with *N. "
                        "Default empty mode protects occupied rows. Hit mode replaces only the hit key, and is the default when hit is given. "
                        "For a beat, use lines in place of line and hit: {\"kick\": \"x...x...\", \"snare\": \"....x...\"}.";
    ops.push_back(std::move(op));
  }
  for (std::string name : {"erase", "transform", "copy"}) {
    json properties = {{"op", constant(name)}, {"pattern", id}, {"from", row}, {"end", rowLength}, {"track", track}};
    properties["pitches"] = array(integer(0, 127), 128, 1);
    properties["pitches"]["uniqueItems"] = true;
    properties["pitches"]["description"] = "Limit to these stored MIDI keys. Cut commands stay in place.";
    json required = {"op", "pattern", "from", "end", "track"};
    if (name == "transform")
      properties.update({{"transpose", pitchDelta},
                         {"velocity", velocity},
                         {"gate", gate},
                         {"chance", chance},
                         {"delay", delay},
                         {"ratchet", ratchet}});
    if (name == "copy") {
      properties.update({{"transpose", pitchDelta},
                         {"row", row},
                         {"to_pattern", id},
                         {"to_track", track},
                         {"move", flag},
                         {"overlay", flag},
                         {"replace", flag}});
      required.push_back("row");
    }
    auto definition = object(properties, required);
    if (name == "copy")
      definition["not"] = {{"required", {"replace", "overlay"}},
                           {"properties", {{"replace", {{"const", true}}}, {"overlay", {{"const", true}}}}}};
    if (name == "transform") {
      definition["anyOf"] = json::array();
      for (const auto* field : {"transpose", "velocity", "gate", "delay", "chance", "ratchet"})
        definition["anyOf"].push_back({{"required", {field}}});
    }
    ops.push_back(definition);
  }
  ops.push_back(
      object({{"op", constant("idea")}, {"action", choices({"store", "recall", "remove"})}, {"name", string(48, 1)}},
             {"op", "action", "name"}));
  {
    const auto pad = integer(1, kChordPadCount);
    auto set = object({{"op", constant("chord_pad")},
                       {"action", constant("set")},
                       {"pad", pad},
                       {"trigger", integer(0, 127)},
                       {"label", string(32)},
                       {"chord", ref("chord")}},
                      {"op", "action", "pad"});
    set["minProperties"] = 4;
    ops.push_back(set);
    auto triggers = array(integer(0, 127), kChordPadCount, kChordPadCount);
    triggers["uniqueItems"] = true;
    ops.push_back(object({{"op", constant("chord_pad")}, {"action", constant("map")}, {"triggers", triggers}},
                         {"op", "action", "triggers"}));
    for (std::string from : {"draft", "favorites"})
      ops.push_back(object({{"op", constant("chord_pad")},
                            {"action", constant("assign")},
                            {"pad", pad},
                            {"from", constant(from)},
                            {"index", integer(0, from == "draft" ? kMaxDraftSlots - 1 : 31)}},
                           {"op", "action", "pad", "from", "index"}));
    ops.push_back(object({{"op", constant("chord_pad")}, {"action", choices({"clear", "append"})}, {"pad", pad}},
                         {"op", "action", "pad"}));
    ops.push_back(object({{"op", constant("chord_pad")}, {"action", constant("swap")}, {"pad", pad}, {"with", pad}},
                         {"op", "action", "pad", "with"}));
  }
  for (std::string origin : {"order", "pattern"}) {
    for (bool store : {true, false}) {
      json props = {{"op", constant("read_chords")},
                    {"action", store ? constant("store") : choices({"append", "replace"})},
                    {origin, origin == "pattern" ? id : integer(0, kMaxOrders - 1)},
                    {"track", track},
                    {"from", row},
                    {"end", rowLength},
                    {"window", integer(1, 64)},
                    {"minimum", integer(1, 12)},
                    {"fold", flag},
                    {"full", flag},
                    {"allow_changes", flag},
                    {"start_slot", integer(0, kMaxDraftSlots - 1)},
                    {"count", integer(1, kMaxDraftSlots)}};
      json required = {"op", "action", origin, "track"};
      if (store) {
        props["name"] = string(48, 1);
        required.push_back("name");
      }
      ops.push_back(object(props, required));
    }
  }
  ops.push_back(object({{"op", constant("order")},
                        {"action", constant("set")},
                        {"items", array(anyOf({id, ref("order")}), kMaxOrders, 1)}},
                       {"op", "action", "items"}));
  ops.push_back(object({{"op", constant("order")},
                        {"action", constant("isolate")},
                        {"index", integer(0, kMaxOrders - 1)},
                        {"occurrence", integer(0, 63)}},
                       {"op", "action", "index", "occurrence"}));
  for (std::string action : {"insert", "replace", "layers", "remove_unused"}) {
    json props = {{"op", constant("place_pattern")}, {"action", constant(action)}, {"pattern", id}};
    json required = {"op", "action", "pattern"};
    if (action != "remove_unused") {
      props["index"] = integer(0, kMaxOrders - 1);
      required.push_back("index");
      props["as"] = id;
      if (action != "insert") props["occurrence"] = integer(0, 63);
      if (action == "layers") {
        props["tracks"] = {
            {"type", "array"}, {"items", track}, {"minItems", 1}, {"maxItems", kMaxTracks}, {"uniqueItems", true}};
        props["fit"] = flag;
        required.push_back("as");
        required.push_back("tracks");
      } else
        props["ripple"] = flag;
    }
    ops.push_back(object(props, required));
  }
  {
    auto selected = array(track, kMaxTracks, 0);
    selected["uniqueItems"] = true;
    auto item = object({{"label", string(96)}, {"tracks", selected}, {"repeat", integer(1, 64)}, {"as", id}});
    auto op = object({{"op", constant("scenes")}, {"order", integer(0, kMaxOrders - 1)}, {"occurrence", integer(0, 63)},
                      {"after", flag}, {"link", flag}, {"ripple", flag}, {"items", array(item, kMaxScenes, 1)}},
                     {"op", "order", "items"});
    op["description"] = "Expand one pass into editable sections. Omit tracks for all. Use after:true to insert after the section, "
                        "link:true to reuse identical selections or as to name an independent copy.";
    op["not"] = {{"required", {"occurrence", "after"}}, {"properties", {{"after", {{"const", true}}}}}};
    ops.push_back(std::move(op));
  }
  for (std::string action : {"copy", "clone", "move", "remove", "unlink"}) {
    json props = {{"op", constant("sections")},
                  {"action", constant(action)},
                  {"index", integer(0, kMaxOrders - 1)},
                  {"count", integer(1, kMaxOrders)},
                  {"ripple", flag}};
    json required = {"op", "action", "index", "count"};
    if (action == "copy" || action == "clone" || action == "move") props["to"] = integer(0, kMaxOrders - 1);
    if (action == "move") required.push_back("to");
    ops.push_back(object(props, required));
  }
  for (std::string action : {"add", "remove", "move"}) {
    json properties = {{"op", constant("tone")},
                       {"action", constant(action)},
                       {"list", choices({"draft", "favorites"})},
                       {"index", integer(0, 127)},
                       {"offset", integer(0, 36)}};
    json required = {"op", "action", "index", "offset"};
    if (action == "move") {
      properties["to"] = integer(0, 36);
      required.push_back("to");
    }
    auto def = object(properties, required);
    def["if"] = {{"required", {"list"}}, {"properties", {{"list", constant("favorites")}}}};
    def["then"] = {{"properties", {{"index", integer(0, 31)}}}};
    ops.push_back(def);
  }
  for (std::string name : {"slot", "order", "favorite"}) {
    const bool isOrder = name == "order";
    const std::string key = isOrder ? "entry" : "chord";
    for (std::string action : {"insert", "update", "remove", "move"}) {
      json properties = {{"op", constant(name)},
                         {"action", constant(action)},
                         {"index", integer(0, isOrder          ? kMaxOrders - 1
                                              : name == "slot" ? 127
                                                               : 31)}};
      json required = {"op", "action"};
      if (isOrder) properties["ripple"] = flag;
      if (action != "insert") required.push_back("index");
      if (action == "move") {
        properties["to"] = properties["index"];
        required.push_back("to");
      } else if (action != "remove") {
        required.push_back(key);
        properties[key] = ref(std::string(isOrder ? "order" : "chord") + (action == "update" ? "Patch" : ""));
      }
      ops.push_back(object(properties, required));
    }
  }
  return {{"oneOf", ops}};
}

json mixParts() {
  auto names = json::array();
  for (int i = 0; i < static_cast<int>(MixPart::Count); ++i) names.push_back(mixPartKey(static_cast<MixPart>(i)));
  return names;
}
void editSchema(json& defs) {
  // A number, yes or no for a switch, or the name of a choice.
  const json setting = {{"type", {"number", "boolean", "string"}}};
  const auto patch = object({{"file", string(4096, 1)}, {"number", integer(1, 65536)}}, {"file"});
  auto drumIds = json::array(), kitIds = json::array();
  for (int k = 0; k < static_cast<int>(kDrumKits.size()); ++k) {
    kitIds.push_back(kDrumKits[k].id);
    for (int p = 0; p < static_cast<int>(kDrumPieces.size()); ++p) drumIds.push_back(drumId({k,p}));
  }
  const auto sample = anyOf({object({{"file", string(4096)}, {"pad", integer(1, 16)}}, {"pad", "file"}),
                            object({{"drum", choices(std::move(drumIds))}, {"pad", integer(1, 16)}}, {"pad", "drum"})});
  auto trackEdit = object({{"track", track},
                           {"sound", string(69, 1)},
                           {"kit", choices(std::move(kitIds))},
                           {"kit_mode", choices({"kit", "sounds", "fill"})},
                           {"reset_keys", flag},
                           {"output", choices({"master", "group1", "group2", "group3", "group4"})},
                           {"engine", choices(engines())},
                           {"name", string(48)},
                           {"channel", integer(0, 16)},
                           {"samples", array(sample, 16)},
                           {"multisample", string(4096, 1)},
                           {"fm_patch", patch}},
                          {"track"});
  auto presets = json::array();
  for (const auto& sound : factorySounds())
    presets.push_back({{"properties", {{"sound", constant(sound.id)}, {"engine", constant(engineKey(sound.engine))}}}});
  presets.push_back({{"properties",
                      {{"sound", {{"type", "string"}, {"pattern", "^(user:[A-Za-z0-9_. -]{1,64}|dx7:[0-9]{1,12})$"}}},
                       {"engine", choices({"plaits", "fm", "acid", "chip"})}}}});
  trackEdit["dependencies"]["sound"] = {
      {"anyOf", std::move(presets)}, {"not", {{"anyOf", {{{"required", {"samples"}}}, {{"required", {"fm_patch"}}}}}}}};
  trackEdit["dependencies"]["kit"] = {
      {"properties", {{"engine", constant("drum")}}},
      {"not", {{"anyOf", {{{"required", {"sound"}}}, {{"required", {"fm_patch"}}}}}}}};
  // As in "inserts", where the track is the scope and slots count up from 1.
  trackEdit["properties"]["params"] = {{"type", "object"}, {"additionalProperties", setting}};
  trackEdit["properties"]["inserts"] = array(object({{"slot", integer(1, kInsertSlots)},
                                                     {"type", choices(effects())},
                                                     {"on", flag},
                                                     {"preset", string(64, 1)},
                                                     {"params", {{"type", "object"}, {"additionalProperties", setting}}},
                                                     {"amount", unit}},
                                                    {"type"}),
                                             kInsertSlots);
  trackEdit["dependencies"]["kit_mode"] = json::array({"kit"});
  trackEdit["dependencies"]["reset_keys"] = json::array({"kit"});
  trackEdit["if"] = {{"required", {"reset_keys"}}, {"properties", {{"reset_keys", {{"const", true}}}}}};
  trackEdit["then"] = {{"properties", {{"kit_mode", constant("kit")}}}};
  auto insert = object({{"scope", scopeName()},
                        {"slot", integer(1, kInsertSlots)},
                        {"type", choices(effects())},
                        {"on", flag},
                        {"preset", string(64, 1)},
                        {"params", {{"type", "object"}, {"additionalProperties", setting}}},
                        {"amount", unit}},
                       {"scope", "slot", "type"});
  const auto ids = effectPresetIds();
  auto pairs = json::array();
  for (auto it = ids.begin(); it != ids.end(); ++it)
    pairs.push_back({{"properties", {{"type", constant(it.key())}, {"preset", choices(it.value())}}}});
  insert["dependencies"] = {{"amount", json::array({"preset"})}, {"preset", anyOf(std::move(pairs))}};
  const auto swap =
      object({{"scope", scopeName()}, {"a", integer(1, kInsertSlots)}, {"b", integer(1, kInsertSlots)}},
             {"scope", "a", "b"});
  const auto route = object({{"track", track}, {"route", integer(1, kModRoutes)}, {"target", nullableTarget}},
                            {"track", "route", "target"});
  const auto control =
      object({{"channel", channel}, {"cc", integer(0, 127)}, {"target", nullableTarget}, {"lo", unit}, {"hi", unit}},
             {"cc", "target"});
  defs["op"] = operations();
  const auto mixName = string(48, 1);
  const auto store = object({{"action", constant("store")},
                             {"name", mixName},
                             {"from", mixName},
                             {"replace", flag},
                             {"params", {{"type", "object"}, {"additionalProperties", number}}}},
                            {"action", "name"});
  const auto recall = object({{"action", constant("recall")},
                              {"name", mixName},
                              {"scope", scopeName()},
                              {"part", choices(mixParts())},
                              {"amount", unit},
                              {"allow_partial", flag}},
                             {"action", "name"});
  const auto rename =
      object({{"action", constant("rename")}, {"name", mixName}, {"to", mixName}}, {"action", "name", "to"});
  const auto remove = object({{"action", constant("remove")}, {"name", mixName}}, {"action", "name"});
  defs["mixAction"] = {{"oneOf", {store, recall, rename, remove}}};
  auto setupIds = json::array();
  for (const auto& setup : studioSetups()) setupIds.push_back(setup.id);
  auto setupId = choices(std::move(setupIds));
  auto setupVariants = json::object();
  for (int t = 1; t <= kSetupRoles; ++t) setupVariants[std::to_string(t)] = setupId;
  auto setupTracks = array(integer(1, kSetupRoles), kSetupRoles, 1);
  setupTracks["uniqueItems"] = true;
  auto selection = object({{"id", setupId}, {"tracks", setupTracks}, {"balance", flag},
                           {"variants", object(std::move(setupVariants))}}, {"id"});
  defs["edit"] = object(
      {{"revision", string(32, 1)},
       {"relink",
        array(object({{"from", string(4096, 1)},
                      {"file", string(4096, 1)},
                      {"uses", integer(1, kMaxPatterns * kMaxClips + kMaxSongClips + kMaxTracks * DrumEngine::kPads)}},
                     {"from", "file", "uses"}),
              kMaxMediaLinks, 1)},
       {"song", ref("songPatch")},
       {"setup", anyOf({setupId, selection})},
       {"track_edits",
        array(anyOf({object({{"action", constant("add")}, {"count", track}}, {"action"}),
                     object({{"action", choices({"remove", "duplicate"})}, {"track", track}}, {"action", "track"}),
                     object({{"action", constant("move")}, {"track", track}, {"to", track}}, {"action", "track", "to"})}),
              64)},
       {"tracks", array(trackEdit, kMaxTracks)},
       {"inserts", array(insert, kScopeCount * kInsertSlots)},
       {"swap_inserts", array(swap, kScopeCount * kInsertSlots)},
       {"mixes", array(ref("mixAction"), 64)},
       {"routes", array(route, kMaxTracks * kModRoutes)},
       {"cc", array(control, kMaxCcMappings)},
       {"params", {{"type", "object"}, {"additionalProperties", setting}}},
       {"ops", array(ref("op"), 16384)},
       {"write_draft",
        anyOf({object({{"pattern", id}, {"track", track}, {"row", row}, {"replace", flag}, {"ripple", flag}},
                      {"pattern", "track", "row"}),
               object({{"order", integer(0, kMaxOrders - 1)},
                       {"track", track},
                       {"row", row},
                       {"replace", flag},
                       {"ripple", flag}},
                      {"order", "track", "row"})})},
       {"insert_draft", object({{"after_order", integer(0, kMaxOrders - 1)}, {"track", track}, {"ripple", flag}},
                               {"after_order", "track"})}});
  defs["edit"]["not"] = {{"required", {"write_draft", "insert_draft"}}};
}

void projectSchema(json& defs) {
  // Parameter keys and units vary by engine, effect and scope. 'params' and
  // 'catalog' expose the live tables so schemas don't duplicate that data.
  const json params = {{"type", "object"}, {"additionalProperties", number}};
  const auto fx =
      object({{"slot", integer(1, kInsertSlots)}, {"type", choices(effects())}, {"params", params}, {"on", flag}},
             {"slot", "type"});
  const auto inserts = array(fx, kInsertSlots);
  const auto strip = object({{"mixer", params}, {"inserts", inserts}});
  const auto voice = json{{"type", "string"}, {"pattern", "^[0-9a-fA-F]{310}$"}};
  const auto mod = object(
      {{"params", params},
       {"routes", array(object({{"route", integer(1, kModRoutes)}, {"target", string(96, 1)}}, {"route", "target"}),
                        kModRoutes)}});
  auto trackProps = json{{"track", track}, {"channel", integer(0, 16)},   {"mixer", params}, {"inserts", inserts},
                         {"mod", mod},     {"engine", choices(engines())}};
  auto patch = object({{"name", string(8192)}, {"voice", voice}}, {"voice"});
  for (auto engine : kEngines) {
    if (engine == EngineType::None) continue;
    json props = {{"name", string(8192)}, {"params", params}};
    if (engine == EngineType::Fm) props.update({{"source", string(8192)}, {"voice", voice}});
    if (engine == EngineType::Sampler) {
      props["sample"] = string(4096);
      props["zones"] = array(object({{"root", integer(0, 127)}, {"sample", string(4096)}}, {"root", "sample"}), 16);
    }
    if (engine == EngineType::Plaits) props["patches"] = array(patch, Session::kMaxPlaitsPatches);
    if (engine == EngineType::Drum) {
      props["kit"] = string(8192);
      props["pads"] = array(object({{"pad", integer(1, 16)}, {"sample", string(4096)}}, {"pad", "sample"}), 16);
    }
    trackProps[engineKey(engine)] = object(props);
  }
  patch["properties"]["source"] = string(8192);
  auto rec = object({{"source", choices({"tracks", "master", "input"})},
                     {"tracks", array(track, kMaxTracks)},
                     {"tap", choices({"pre", "post"})},
                     {"bars", choices({0, 1, 2, 4, 8, 16})},
                     {"start", choices({"next bar", "now"})},
                     {"send_to", choices({"sampler", "library", "drum", "clip", "song clip"})},
                     {"track", track},
                     {"first_pad", integer(1, 16)},
                     {"slice", choices({"equal", "transients", "chords"})},
                     {"slices", choices({4, 8, 16})},
                     {"mute_sources", flag}});
  const auto control =
      object({{"cc", integer(0, 127)}, {"target", string(96, 1)}, {"channel", channel}, {"lo", unit}, {"hi", unit}},
             {"cc", "target"});
  const auto mix = object({{"name", string(48, 1)},
                           {"inserts",
                            {{"type", "object"},
                             {"maxProperties", kScopeCount * kInsertSlots},
                             {"additionalProperties", choices(effects())}}},
                           {"params", params}},
                          {"name", "inserts", "params"});
  defs["project"] =
      object({{"format", {{"const", kProjectFormat}}},
              {"saved_by", string(8192)},
              {"saved_at", string(8192)},
              {"tracks", array(object(trackProps, {"track"}), kMaxTracks)},
              {"master", strip},
              {"groups", object({{"group1", strip}, {"group2", strip}, {"group3", strip}, {"group4", strip}})},
              {"returns", object({{"reverb", strip}, {"delay", strip}})},
              {"cc", array(control, kMaxCcMappings)},
              {"programs", array(patch, kMaxPrograms)},
              {"rec", rec},
              {"mixes", array(mix, kMaxMixes)},
              {"song", ref("song")}},
             {"format", "song"});
}
}  // namespace

json schema(const std::string& kind) {
  json defs = json::object();
  songSchemas(defs);
  if (kind == "edit")
    editSchema(defs);
  else if (kind == "project")
    projectSchema(defs);
  else if (kind != "song")
    throw std::invalid_argument("choose edit, song or project");
  json out = ref(kind);
  out["$schema"] = "http://json-schema.org/draft-07/schema#";
  out["title"] = "ion " + kind;
  out["definitions"] = std::move(defs);
  return out;
}

namespace {
std::string rangeText(const json& v) {
  auto end = [](const json& n) {
    if (n.is_number_integer() || std::floor(n.get<double>()) == n.get<double>()) return std::to_string(n.get<int64_t>());
    char text[32];
    std::snprintf(text, sizeof text, "%g", n.get<double>());
    return std::string(text);
  };
  const auto lo = v.contains("minimum") ? v.at("minimum") : v.value("exclusiveMinimum", json());
  const auto hi = v.contains("maximum") ? v.at("maximum") : v.value("exclusiveMaximum", json());
  if (lo.is_null() && hi.is_null()) return "number";
  if (lo == hi) return end(lo);
  return (lo.is_null() ? "" : end(lo)) + ".." + (hi.is_null() ? "" : end(hi));
}
std::string fieldsText(const json& shape, const std::string& skip = {});
// Every way of joining one of these with one of those, as a.b, reads shorter as that.
std::string crossText(const json& list) {
  std::vector<std::string> left, right;
  const auto note = [](std::vector<std::string>& seen, std::string x) {
    if (std::find(seen.begin(), seen.end(), x) == seen.end()) seen.push_back(std::move(x));
  };
  for (const auto& x : list) {
    const auto text = x.is_string() ? x.get<std::string>() : std::string();
    const auto dot = text.find('.');
    if (dot == std::string::npos) return {};
    note(left, text.substr(0, dot));
    note(right, text.substr(dot + 1));
  }
  if (left.size() < 2 || right.size() < 2 || left.size() * right.size() != list.size()) return {};
  const auto join = [](const std::vector<std::string>& words) {
    std::string out;
    for (const auto& w : words) out += (out.empty() ? "" : "|") + w;
    return out;
  };
  return "(" + join(left) + ").(" + join(right) + ")";
}
std::string shapeText(const json& v) {
  auto plain = [](const json& x) { return x.is_string() ? x.get<std::string>() : x.dump(); };
  if (v.is_boolean()) return "any";
  if (v.contains("const")) return plain(v.at("const"));
  if (v.contains("enum")) {
    std::string out = crossText(v.at("enum"));
    if (!out.empty()) return out;
    for (const auto& x : v.at("enum")) out += (out.empty() ? "" : "|") + plain(x);
    return out;
  }
  if (v.contains("$ref")) {
    const auto ref = v.at("$ref").get<std::string>();
    return ref.substr(ref.rfind('/') + 1);
  }
  for (const char* choice : {"anyOf", "oneOf"})
    if (v.contains(choice)) {
      std::vector<std::string> seen;
      for (const auto& x : v.at(choice))
        if (auto text = shapeText(x); std::find(seen.begin(), seen.end(), text) == seen.end()) seen.push_back(std::move(text));
      std::string out;
      for (const auto& x : seen) out += (out.empty() ? "" : "|") + x;
      return out;
    }
  const auto type = v.value("type", json("any"));
  if (type == "integer" || type == "number") return rangeText(v);
  if (type == "string") return "text";
  if (type == "boolean") return "yes/no";
  if (type == "array") return "[" + (v.contains("items") && v.at("items").is_object() ? shapeText(v.at("items")) : "any") + "]";
  if (type == "object") return v.contains("properties") ? "{" + fieldsText(v) + "}" : "{name: value}";
  return type.is_string() ? type.get<std::string>() : "any";
}
std::string fieldsText(const json& shape, const std::string& skip) {
  std::string out;
  const auto required = shape.value("required", json::array());
  auto needed = [&](const std::string& key) { return std::find(required.begin(), required.end(), key) != required.end(); };
  const auto& all = shape.at("properties");
  if (all.size() > 2 && all.contains("1") && std::all_of(all.begin(), all.end(), [&](const json& v) { return v == all.at("1"); }))
    return "1.." + std::to_string(all.size()) + "?: " + shapeText(all.at("1"));
  for (const bool first : {true, false})
    for (const auto& [key, value] : all.items())
      if (key != skip && needed(key) == first) out += (out.empty() ? "" : ", ") + key + (first ? ": " : "?: ") + shapeText(value);
  if (shape.contains("patternProperties"))
    for (const auto& [key, value] : shape.at("patternProperties").items())
      out += (out.empty() ? "" : ", ") + std::string(key.starts_with("^track") ? "trackN" : key) + "?: " + shapeText(value);
  return out;
}
}  // namespace

// The same shapes on one line each, for reading rather than checking.
json schemaLines(const std::string& kind) {
  const auto full = schema(kind);
  json out = {{"reads", "name: needed, name?: may be left out, a..b: from a to b, a|b: one of these, [x]: a list of x"}};
  for (const auto& [name, shape] : full.at("definitions").items()) {
    if (name == "op") {
      json ops = json::object();
      for (const auto& op : shape.at("oneOf")) {
        const auto id = op.at("properties").at("op").at("const").get<std::string>();
        auto text = fieldsText(op, "op");
        auto& lines = ops[id];
        // Curves that differ only in their wave share a line.
        const auto at = text.find("wave: ");
        if (at != std::string::npos) {
          const auto stop = std::min(text.find(", ", at), text.size());
          bool joined = false;
          for (auto& line : lines) {
            auto old = line.get<std::string>();
            const auto from = old.find("wave: ");
            if (from == std::string::npos) continue;
            const auto end = std::min(old.find(", ", from), old.size());
            if (old.substr(0, from) != text.substr(0, at) || old.substr(end) != text.substr(stop)) continue;
            old.insert(end, "|" + text.substr(at + 6, stop - at - 6));
            line = old;
            joined = true;
            break;
          }
          if (joined) continue;
        }
        lines.push_back(std::move(text));
      }
      out["ops"] = std::move(ops);
    } else if (shape.contains("properties"))
      out["shapes"][name] = fieldsText(shape);
    else
      out["shapes"][name] = shapeText(shape);
  }
  // Long lists of choices that come back are spelled out once, under their field's name.
  std::map<std::string, std::string> names;
  const std::function<void(const json&)> collect = [&](const json& v) {
    if (v.is_object() && v.contains("properties"))
      for (const auto& [key, value] : v.at("properties").items())
        if (value.is_object() && value.contains("enum"))
          if (const auto text = shapeText(value); text.size() > 45) names.emplace(text, key);
    if (v.is_structured())
      for (const auto& x : v) collect(x);
  };
  collect(full);
  auto text = out.dump();
  json lists = json::object();
  for (const auto& [choices, key] : names) {
    const auto plain = json(choices).dump(), body = plain.substr(1, plain.size() - 2);
    std::size_t count = 0;
    const auto whole = [&](std::size_t at) {
      const char before = text[at - 1], after = text[at + body.size()];
      return before != '|' && after != '|';
    };
    for (std::size_t at = 0; (at = text.find(body, at)) != std::string::npos; at += body.size()) count += whole(at);
    if (count < 2) continue;
    auto name = key;
    for (int n = 2; lists.contains(name); ++n) name = key + std::to_string(n);
    lists[name] = choices;
    for (std::size_t at = 0; (at = text.find(body, at)) != std::string::npos;) {
      if (whole(at)) text.replace(at, body.size(), "<" + name + ">"), at += name.size();
      else at += body.size();
    }
  }
  out = json::parse(text);
  if (!lists.empty()) {
    out["reads"] = out["reads"].get<std::string>() + ", <x>: one of the choices under lists";
    out["lists"] = std::move(lists);
  }
  return out;
}

json capabilities() {
  auto colors = json::array();
  for (int i = 0; i < static_cast<int>(ChordColor::Count); ++i) colors.push_back(colorKey(static_cast<ChordColor>(i)));
  return {
      {"format", kProjectFormat},
      {"sample_rate", kSampleRate},
      {"sample_index",
       {{"commands", {"scan-samples", "samples", "tag-sample"}},
        {"categories", sampleCategories()},
        {"sort", {"name", "shortest", "longest", "recent", "tempo", "folder"}},
        {"hints", "filename or user tags"},
        {"review", "Ctrl+B"}}},
      {"media",
       {{"command", "media"},
        {"relink_limit", kMaxMediaLinks},
        {"match", "basename"},
        {"review", "Ctrl+B then l"},
        {"use_count_required", true}}},
      {"tracks",
       {{"max", kMaxTracks}, {"new_song", kNewTracks}, {"field", "track_edits"}, {"actions", {"add", "remove", "move", "duplicate"}}}},
      {"midi_out",
       {{"slots_per_track", kMidiOutSlots},
        {"clock_ppqn", 24},
        {"port_default", "closed"},
        {"panel", "Ctrl+O"},
        {"saved_routing", "song.midi_out"}}},
      {"find_chords", {{"command", "find-chords"}, {"colors", colors}, {"max_limit", 128}, {"tracker_keys", true}}},
      {"read_chords",
       {{"command", "read-chords"},
        {"max_slots", kMaxDraftSlots},
        {"max_window", 64},
        {"source", {"pattern", "order"}},
        {"review", "C Z"}}},
      {"slots", kInsertSlots},
      {"history",
       {{"commands", {"history", "checkpoint", "version", "restore", "fork-version"}},
        {"title_bytes", 96},
        {"parts", {"project", "song", "harmony", "pattern"}},
        {"preview", {"inspect", "brief", "read", "doctor", "timeline", "analyze", "compare", "render"}},
        {"review", "Ctrl+T"}}},
      {"proposals",
       {{"commands", {"propose", "proposals", "proposal"}},
        {"title_bytes", 96},
        {"message_bytes", 512},
        {"preview", {"inspect", "brief", "read", "doctor", "timeline", "analyze", "compare", "render"}},
        {"review", "Ctrl+P"}}},
      {"swap_inserts", true},
      {"doctor", {{"levels", {"error", "warning", "info"}}, {"max_limit", 1024}, {"review", "Ctrl+D"}}},
      {"pattern_pool",
       {{"preview", {"timeline", "analyze", "compare", "render"}},
        {"review", "F2"},
        {"actions", {"insert", "replace", "layers", "remove_unused"}}}},
      {"brief", {{"command", "brief"}, {"max_rows", 64}, {"pass_isolation", true}, {"source", "Ctrl+N"},
                 {"max_lanes", 16}, {"max_clips", 12}, {"max_tasks", 6}}},
      {"read", {{"json_pointer", true}, {"anchors", {"pattern", "track"}}, {"max_limit", 2048}}},
      {"mixes", {{"maximum", kMaxMixes}, {"parts", mixParts()}, {"actions", {"store", "recall", "rename", "remove"}}}},
      {"export",
       {{"preview_edit", true},
        {"mix", true},
        {"spectrum", scopes()},
        {"max_profile_columns", kMaxProfileColumns},
        {"stems", "additive pre-master"},
        {"sources", "post-track pre-group"}}},
      {"engines", engines()},
      {"effects", effects()},
      {"effect_presets", effectPresetIds()},
      {"sounds",
       {{"command", "sounds"},
        {"screen", "I h"},
        {"factory", factorySounds().size()},
        {"field", "tracks[].sound"},
        {"detail", "--id"}}},
      {"scopes", scopes()},
      {"groups",
       {{"count", kGroupCount},
        {"destinations", {"master", "group1", "group2", "group3", "group4"}},
        {"track_control", "output"}}},
      {"schema", {"edit", "song", "project"}},
      {"rows", {{"per_pattern", kMaxRows}, {"expanded", kMaxSongRows}}},
      {"patterns", kMaxPatterns},
      {"orders", kMaxOrders},
      {"lanes_per_scope", kMaxLanes},
      {"midi_files", {{"formats", {0, 1}}, {"export_ppq", 960}, {"commands", {"midi-import", "midi-export"}}}},
      {"clips_per_pattern", kMaxClips},
      {"clips_per_song", kMaxSongClips},
      {"sample_max_seconds", SampleLoader::kMaxSeconds},
      {"takes",
       {{"command", "takes"},
        {"max_passes", kMaxPasses},
        {"max_seconds", kMaxPassSeconds},
        {"modes", {"place", "update", "replace"}},
        {"take_base", 1},
        {"gap", 0}}},
      {"clip_modes", {"once", "loop", "fit", "stretch"}},
      {"compare",
       {{"bars", 16},
        {"max_seconds", 30},
        {"offset_unit", "seconds"},
        {"delta", "mix minus reference"},
        {"screen", "B j"}}},
      {"fade_curves", {"linear", "power", "smooth"}},
      {"automation_shapes",
       {{"screen", "U d"},
        {"op", "curve"},
        {"action", "draw"},
        {"waves", {"ramp", "ease", "triangle", "swell", "pulse", "pump", "steps", "random", "drift"}},
        {"max_cycles", 128},
        {"native_endpoints", true}}},
      {"voice_leading",
       {{"screen", "C v"}, {"profiles", {"flow", "compact", "open"}}, {"voice_base", 1}, {"slot_base", 0}}},
      {"chord_pads",
       {{"count", kChordPadCount},
        {"pad_base", 1},
        {"default_first_note", kChordPadBase},
        {"actions", {"set", "map", "assign", "clear", "append", "swap"}},
        {"screen", "C y"}}},
      {"stretch", canStretch()},
      {"timeline",
       {{"kinds", {"all", "section", "note", "cut", "clip"}},
        {"max_limit", 2048},
        {"max_overview", 256},
        {"at", true},
        {"preview_edit", true}}},
      {"print", {{"command", "print"}, {"screen", "S P"}, {"taps", {"post", "dry", "instrument"}},
                 {"targets", {"clip", "sampler", "drum", "file"}}, {"max_seconds", 900}, {"bits", 32},
                 {"project_written", false}}},
      {"next_chords", {{"command", "next-chords"}, {"screen", "C w"},
                       {"directions", {"mix", "settle", "bright", "dark", "float", "tension", "surprise"}},
                       {"pads_per_page", 7}, {"action", "slot"}}},
      {"groove", {{"op", "groove"}, {"command", "groove"}, {"max_steps", kGrooveSteps},
                  {"max_divisions_per_beat", 24}, {"screen", "S k"}}},
      {"steps", {{"op", "steps"}, {"command", "steps"}, {"screen", "S t"},
                 {"modes", {"empty", "overlay", "replace", "hit"}}, {"max_bytes", kMaxStepText},
                 {"max_rows", kMaxRows}, {"slot_base", 0}, {"voice_base", 1}}},
      {"chart", {{"command", "chart"}, {"op", "chart"}, {"screen", "C :"}, {"modes", kChartModes},
                 {"max_bytes", kMaxChartBytes}, {"colors", kChartColors}, {"slot_base", 0}}},
      {"chord_parts", {{"command", "parts"}, {"op", "parts"}, {"screen", "C Q"}, {"start", true},
                       {"layouts", kPartLayouts}, {"play", kPartStyles}, {"voice_base", 1}, {"slot_base", 0}}},
      {"scenes", {{"screen", "A f"}, {"op", "scenes"}, {"max_items", kMaxScenes}, {"track_base", 1}}},
      {"setups", {{"command", "setups"}, {"screen", "S i"}, {"factory", studioSetups().size()}, {"vacant_only", true}}},
      {"kits", {{"command", "kits"}, {"screen", "I K"}, {"factory", kDrumKits.size()},
                {"pads", kDrumPieces.size()}, {"modes", {"kit", "sounds", "fill"}}}},
      {"polyphony_per_cell", kMaxPoly},
      {"midi_c3", 60},
      {"track_base", 1},
      {"row_base", 0},
      {"order_base", 0},
      {"operations",
       {"pattern", "notes",         "note",        "cell",        "clips", "clip",  "comp",     "erase",    "transform",
        "copy",    "order",         "sections",    "lane",        "point", "curve", "slot",     "favorite", "idea",
        "tone",    "place_pattern", "read_chords", "play_chords", "lead",  "cue",   "chord_pad", "groove", "steps", "parts", "chart", "scenes", "loop"}}};
}

json parameterSpec(const ParamInfo& pi) {
  static constexpr std::string_view units[]{"",       "dB", "Hz",        "pan",   "fraction", "semitones",
                                            "offset", "ms", "MIDI note", "cents", "ratio", "track number"};
  static constexpr std::string_view curves[]{"linear", "log", "fader", "toggle", "choice"};
  json field = {{"label", pi.label},
                {"min", pi.min},
                {"max", pi.max},
                {"default", pi.def},
                {"unit", units[static_cast<int>(pi.unit)]},
                {"curve", curves[static_cast<int>(pi.curve)]},
                {"integer", pi.curve == Curve::Toggle || pi.curve == Curve::Choice}};
  if (pi.choices)
    for (int n = 0; n <= static_cast<int>(pi.max); ++n) field["choices"].push_back(pi.choices[n]);
  if (pi.minLabel) field["min_label"] = pi.minLabel;
  if (pi.maxLabel) field["max_label"] = pi.maxLabel;
  return field;
}

json descriptor(const std::string& name) {
  json out = json::object();
  auto add = [&](std::span<const ParamInfo> table) {
    for (auto& info : table) out[info.key] = parameterSpec(info);
  };
  if (name == "mixer")
    add(mixerParams());
  else if (name == "mod")
    add(modParams());
  else if (auto type = engineFromKey(name.c_str()); type != EngineType::None)
    add(engineParams(type));
  else if (auto effect = effectFromKey(name.c_str()); effect != EffectType::None)
    add(effectParams(effect));
  else
    throw std::invalid_argument("catalog expects mixer, mod, an engine ID or an effect ID");
  return out;
}
}  // namespace ion
