#include "studio/agent.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string_view>

#include "engine/drum/drum_engine.h"
#include "library/drum_sounds.h"
#include "library/multisample.h"
#include "library/sample_index.h"
#include "project/media.h"
#include "project/session.h"
#include "studio/arrange.h"
#include "studio/chord_play.h"
#include "studio/chord_parts.h"
#include "studio/chart.h"
#include "studio/chord_read_json.h"
#include "studio/check.h"
#include "studio/clip_edit.h"
#include "studio/comp_edit.h"
#include "studio/controls.h"
#include "studio/curves.h"
#include "studio/effect_preset.h"
#include "studio/groove_json.h"
#include "studio/kits.h"
#include "studio/setup.h"
#include "studio/steps.h"
#include "studio/steps_json.h"
#include "studio/motion.h"
#include "studio/pattern_pool.h"
#include "studio/scenes.h"
#include "studio/playback_keys.h"
#include "studio/polyphony.h"
#include "studio/sounds.h"
#include "studio/tones.h"
#include "studio/voice_leading.h"

namespace ion {
namespace {
using json = nlohmann::json;
// nlohmann's own messages, in words: "[json.exception.out_of_range.403] key 'track' not found".
std::string plain(std::string what) {
  if (what.starts_with("[json.exception"))
    if (const auto end = what.find("] "); end != std::string::npos) what.erase(0, end + 2);
  if (what.starts_with("key '") && what.ends_with("' not found")) what = "needs " + what.substr(5, what.size() - 16);
  return what;
}
void require(bool ok, const std::string& why) {
  if (!ok) throw std::invalid_argument(why);
}
void keys(const json& obj, std::initializer_list<std::string_view> names) {
  require(obj.is_object(), "expected an object");
  for (auto it = obj.begin(); it != obj.end(); ++it)
    if (std::find(names.begin(), names.end(), it.key()) == names.end()) {
      std::string known;
      for (auto n : names)
        if (n != "op") known += (known.empty() ? "" : ", ") + std::string(n);
      throw std::invalid_argument("unknown field: " + it.key() + " (it takes " + known + ")");
    }
}
int integer(const json& o, const char* key, int lo, int hi) {
  require(o.contains(key), std::string("needs ") + key + ", an integer in " + std::to_string(lo) + ".." + std::to_string(hi));
  const auto& v = o.at(key);
  require(v.is_number_integer() && v.get<double>() >= lo && v.get<double>() <= hi,
          std::string(key) + " must be an integer in " + std::to_string(lo) + ".." + std::to_string(hi));
  return v.get<int>();
}
int scopeIndex(const std::string& name) {
  for (int i = 0; i < kScopeCount; ++i)
    if (scopeKey(i) == name) return i;
  throw std::invalid_argument("unknown scope: " + name);
}
ParamRef resolve(const Session& s, const std::string& key) {
  auto ref = findControl(s, key);
  if (!ref) {
    // Offer the closest names on the same strip.
    std::vector<std::pair<int, std::string>> near;
    const auto scope = key.substr(0, key.find('.') + 1);
    for (auto option : controlCatalog(s)) {
      auto name = s.paramKey(option);
      if (!scope.empty() && !name.starts_with(scope)) continue;
      std::vector<int> row(name.size() + 1);
      for (std::size_t i = 0; i < row.size(); ++i) row[i] = static_cast<int>(i);
      for (std::size_t j = 1; j <= key.size(); ++j) {
        int corner = row[0];
        row[0] = static_cast<int>(j);
        for (std::size_t i = 1; i <= name.size(); ++i) {
          const int above = row[i];
          const bool same = std::tolower(static_cast<unsigned char>(name[i - 1])) == std::tolower(static_cast<unsigned char>(key[j - 1]));
          row[i] = std::min({above + 1, row[i - 1] + 1, corner + !same});
          corner = above;
        }
      }
      // "comp.threshold" is a likely way to write "fx1.threshold".
      const auto last = key.substr(key.rfind('.') + 1);
      near.emplace_back(row.back() - (last.size() > 2 && name.ends_with("." + last) ? 4 : 0), std::move(name));
    }
    std::stable_sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string offer;
    for (std::size_t i = 0; i < std::min<std::size_t>(4, near.size()); ++i) offer += (i ? ", " : ". Did you mean ") + near[i].second;
    throw std::invalid_argument("unknown parameter: " + key + (offer.empty() ? "" : offer + "?"));
  }
  return *ref;
}
// A setting is a number, yes or no for a switch, or a choice by its name.
float settingOf(const std::string& key, const ParamInfo& info, const json& value) {
  auto text = [](float v) {
    char out[32];
    std::snprintf(out, sizeof out, "%.6g", static_cast<double>(v));
    return std::string(out);
  };
  if (info.curve == Curve::Toggle && value.is_boolean()) return value.get<bool>() ? 1.f : 0.f;
  const bool named = info.curve == Curve::Choice && info.choices;
  std::string known;
  if (named)
    for (int i = 0; i <= static_cast<int>(info.max); ++i) {
      const std::string name = info.choices[i];
      auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
      if (value.is_string() && std::ranges::equal(value.get<std::string>(), name, same)) return static_cast<float>(i);
      known += (known.empty() ? "" : ", ") + std::to_string(i) + "=" + name;
    }
  if (value.is_number())
    if (const float v = value.get<float>(); std::isfinite(v) && clampValue(info, v) == v) return v;
  throw std::invalid_argument(key + " can't be " + value.dump() + ". It takes " +
                              (named ? known : info.curve == Curve::Toggle ? "0 or 1" : text(info.min) + " to " + text(info.max)));
}
void configureTrack(Session& s, std::map<int, std::string>& labels, const json& track) {
  keys(track, {"track", "engine", "sound", "kit", "kit_mode", "reset_keys", "channel", "name", "samples", "multisample", "fm_patch", "output", "inserts", "params"});
  require(track.contains("kit") || (!track.contains("kit_mode") && !track.contains("reset_keys")),
          "kit_mode and reset_keys require a kit");
  const int i = integer(track, "track", 1, kMaxTracks) - 1;
  if (track.contains("kit")) {
    require(!track.contains("sound") && !track.contains("fm_patch"), "A drum kit already supplies an instrument");
    require(!track.contains("engine") || track.at("engine") == "drum", "A kit needs the drum engine");
    KitSelection selection;
    selection.kit = kitIndex(track.at("kit").get<std::string>());
    selection.mode = kitMode(track.value("kit_mode", std::string("kit")));
    require(!track.contains("reset_keys") || track.at("reset_keys").is_boolean(), "reset_keys must be true or false");
    selection.resetKeys = track.value("reset_keys", false);
    s.applyKit(i, selection);
  } else if (track.contains("sound")) {
    require(!track.contains("samples") && !track.contains("fm_patch") && !track.contains("multisample"),
            "sound already supplies an instrument");
    auto sound = resolveSound(s.paths(), track.at("sound").get<std::string>());
    require(!track.contains("engine") || track.at("engine") == engineKey(sound.engine), "Engine does not match sound");
    s.applySound(i, sound);
  } else if (track.contains("engine")) {
    const auto key = track.at("engine").get<std::string>();
    const auto type = engineFromKey(key.c_str());
    require(key == engineKey(type), "unknown engine: " + key + ". Choose fm, plaits, acid, chip, drum, sampler or none");
    if (s.track(i).engine != type) s.setEngine(i, type);
  }
  if (track.contains("channel")) s.setChannel(i, integer(track, "channel", 0, 16) - 1);
  if (track.contains("name")) labels[i] = track.at("name").get<std::string>();
  if (track.contains("output")) {
    int target = scopeIndex(track.at("output").get<std::string>());
    require(target == kMasterScope || isGroup(target), "output must be master or group1..group4");
    s.setParam({static_cast<uint16_t>(i), kOutput},
               isGroup(target) ? static_cast<float>(target - kFirstGroup + 1) : 0.f);
  }
  if (track.contains("fm_patch")) {
    require(s.track(i).engine == EngineType::Fm, "fm_patch requires an FM track");
    const auto& patch = track.at("fm_patch");
    keys(patch, {"file", "number"});
    const auto file = patch.at("file").get<std::string>();
    require(file.size() <= 4096 && file.find('\0') == std::string::npos, "invalid patch path");
    auto path = s.resolveSample(file);
    int number = patch.contains("number") ? integer(patch, "number", 1, 65536) : 1;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    require(in.good() && in.tellg() > 0 && in.tellg() <= 16 * 1024 * 1024, "cannot read bank or bank exceeds 16 MiB");
    std::vector<uint8_t> bytes(static_cast<std::size_t>(in.tellg()));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    require(in.good(), "truncated FM bank");
    auto parsed = syx::parse(bytes);
    bool found = false;
    for (const auto& dump : parsed.dumps) {
      auto voices = syx::voices(dump);
      if (number <= static_cast<int>(voices.size())) {
        s.setVoice(i, voices[number - 1], path.stem().string());
        found = true;
        break;
      }
      number -= static_cast<int>(voices.size());
    }
    require(found, "patch number outside FM bank");
  }
  if (track.contains("multisample")) {
    require(!track.contains("samples"), "Choose samples or a multisample");
    if (s.track(i).engine != EngineType::Sampler) {
      require(!track.contains("engine"), "A multisample needs the sampler engine");
      s.setEngine(i, EngineType::Sampler);
    }
    const auto where = track.at("multisample").get<std::string>();
    require(where.find('\0') == std::string::npos, "invalid path");
    const auto found = findMultisample(s.paths(), s.resolveSample(where));
    require(!found.zones.empty(), "No notes there. A multisample is a folder with files such as pad_C2.wav, pad_F#2.wav and pad_C3.wav");
    std::vector<PadState> zones;
    for (const auto& zone : found.zones) zones.push_back({zone.file.string(), zone.root});
    s.setZones(i, zones, found.name);
    if (!track.contains("name") && s.song().names[static_cast<std::size_t>(i)].empty()) labels[i] = found.name.substr(0, 48);
  }
  if (track.contains("samples")) {
    auto type = s.track(i).engine;
    require(type == EngineType::Sampler || type == EngineType::Drum, "samples require a drum or sampler track");
    require(track["samples"].is_array(), "samples must be an array");
    require(track["samples"].size() <= 16, "at most 16 pad assignments per track");
    std::array<bool, 16> seen{};
    for (const auto& sample : track["samples"]) {
      keys(sample, {"pad", "file", "drum"});
      require(sample.contains("file") != sample.contains("drum"), "Choose a drum ID or a sample file");
      int pad = integer(sample, "pad", 1, type == EngineType::Sampler ? 1 : 16) - 1;
      require(!seen[pad], "duplicate pad assignment");
      seen[pad] = true;
      const auto file = sample.contains("drum") ? drumReference(drumKey(sample.at("drum").get<std::string>()))
                                                : sample.at("file").get<std::string>();
      require(file.size() <= 4096 && file.find('\0') == std::string::npos, "invalid sample path");
      s.setPadSample(i, pad, file);
    }
  }
}
void insert(Session& s, const json& obj) {
  keys(obj, {"scope", "slot", "type", "on", "preset", "amount"});
  const int scope = scopeIndex(obj.at("scope").get<std::string>());
  const int slot = integer(obj, "slot", 1, kInsertSlots) - 1;
  const auto key = obj.at("type").get<std::string>();
  const auto type = effectFromKey(key.c_str());
  if (key != effectKey(type)) {
    std::string known;
    for (int e = 1; e < kEffectTypes; ++e) known += (e > 1 ? ", " : "") + std::string(effectKey(static_cast<EffectType>(e)));
    throw std::invalid_argument("unknown effect: " + key + ". Choose " + known + ". EQ, filters and sends are parameters of every strip");
  }
  require(
      !s.insertFixed(scope, slot) || (s.insert(scope, slot) == type && obj.contains("preset") && !obj.contains("on")),
      "return slot 1 is fixed");
  require(!obj.contains("amount") || obj.contains("preset"), "amount requires a preset");
  const auto* preset = obj.contains("preset") ? &factoryEffect(type, obj.at("preset").get<std::string>()) : nullptr;
  const double amount = obj.value("amount", 1.);
  require((!obj.contains("amount") || obj.at("amount").is_number()) && amount >= 0 && amount <= 1,
          "preset amount must be from 0 to 1");
  // The master's compressor waits switched off with nothing set: asking for a sound means hearing it.
  // An effect the user bypassed stays so.
  const bool unused = s.insert(scope, slot) == type && s.insertUnused(scope, slot);
  if (s.insert(scope, slot) != type) s.setInsert(scope, slot, type);
  if (preset) s.recallEffectPreset(scope, slot, *preset, static_cast<float>(amount));
  if (obj.contains("on"))
    s.setParam(insertOnRef(scope, slot), obj.at("on").get<bool>() ? 1.f : 0.f);
  else if (preset && unused)
    s.setParam(insertOnRef(scope, slot), 1.f);
}
void configureCc(Session& s, const json& entry) {
  keys(entry, {"channel", "cc", "target", "lo", "hi"});
  const auto channel = !entry.contains("channel") || entry["channel"] == "any"
                           ? kAnyChannel
                           : static_cast<uint8_t>(integer(entry, "channel", 1, 16) - 1);
  const auto cc = static_cast<uint8_t>(integer(entry, "cc", 0, 127));
  if (entry.at("target").is_null()) {
    for (const auto& e : s.ccMappings())
      if (e.mapping.channel == channel && e.mapping.cc == cc) s.removeMapping(e.slot);
    return;
  }
  const auto ref = resolve(s, entry.at("target").get<std::string>());
  auto bound = [&](const char* key, float fallback) {
    if (!entry.contains(key)) return fallback;
    require(entry[key].is_number() && entry[key] >= 0 && entry[key] <= 1,
            std::string(key) + " must be normalized to 0..1");
    return entry[key].get<float>();
  };
  require(s.addMapping(channel, cc, ref, bound("lo", 0.f), bound("hi", 1.f)) >= 0, "CC mapping limit reached");
}

// Indexed operations leave all other order entries / draft slots intact.
void splice(json& song, const json& op, const std::string& action) {
  const bool order = action == "order";
  auto& array = order ? song.at("order") : song.at("harmony").at(action == "slot" ? "draft" : "favorites");
  const char* valueKey = order ? "entry" : "chord";
  if (op.at("action") == "move")
    keys(op, {"op", "index", "action", "to"});
  else
    keys(op, {"op", "index", "action", valueKey});
  require(array.is_array(), action + " target must be an array");
  const auto type = op.at("action").get<std::string>();
  const int limit = order ? kMaxOrders : action == "slot" ? 128 : 32;
  require(array.size() <= static_cast<std::size_t>(limit), action + " list too long");
  const auto count = static_cast<int>(array.size());
  if (type == "insert") {
    require(count < limit, action + " limit reached");
    require(op.at(valueKey).is_object(), "expected an object");
    const auto at = op.contains("index") ? integer(op, "index", 0, count) : count;
    array.insert(array.begin() + at, op.at(valueKey));
  } else {
    require(count > 0, action + " list is empty");
    int at = integer(op, "index", 0, count - 1);
    if (type == "move") {
      int to = integer(op, "to", 0, count - 1);
      auto item = std::move(array[at]);
      array.erase(array.begin() + at);
      array.insert(array.begin() + to, item);
    } else if (type == "remove") {
      require(!op.contains(valueKey), "remove cannot include " + std::string(valueKey));
      array.erase(array.begin() + at);
    } else {
      require(type == "update" && op.at(valueKey).is_object(), "expected insert, update or remove");
      // A voice map addresses the old chord's keys, after inversion and
      // spacing. Preserve it for timing-only edits and whole octave moves.
      if (!order) {
        const auto& change = op.at(valueKey);
        for (auto k : {"symbol", "degree", "accidental", "quality", "custom", "bass", "inversion", "voicing"})
          if (change.contains(k) && (!array.at(at).contains(k) || change.at(k) != array.at(at).at(k)))
            array.at(at).erase("octaves");
      }
      if (!order && op.at(valueKey).contains("symbol"))
        for (auto k : {"degree", "quality", "bass", "accidental", "custom"}) array.at(at).erase(k);
      // Each play setting is self-contained. Switching from custom to a
      // built-in mode must discard old steps, including when merged by an agent.
      if (!order && op.at(valueKey).contains("play")) array.at(at).erase("play");
      array.at(at).update(op.at(valueKey), true);
    }
  }
}

void editPoint(json& dest, const json& op) {
  keys(op, {"op", "pattern", "target", "row", "value", "curve", "remove"});
  auto& lanes = dest["automation"];
  if (lanes.is_null()) lanes = json::array();
  require(lanes.is_array(), "automation must be an array");
  const auto target = op.at("target").get<std::string>();
  const auto& row = op.at("row");
  require(row.is_number(), "point row must be numeric");
  auto lane = std::find_if(lanes.begin(), lanes.end(), [&](const auto& l) { return l.at("target") == target; });
  bool remove = op.value("remove", false);
  if (lane == lanes.end()) {
    require(!remove, "no lane for " + target);
    lanes.push_back({{"target", target}, {"points", json::array()}});
    lane = lanes.end() - 1;
  }
  auto& points = lane->at("points");
  require(points.is_array(), "points must be an array");
  auto point = std::find_if(points.begin(), points.end(), [&](const auto& p) { return p.at("row") == row; });
  if (remove) {
    require(!op.contains("curve") && !op.contains("value"), "remove cannot specify a curve or value");
    require(point != points.end(), "no point at row " + row.dump());
    points.erase(point);
  } else {
    require(op.contains("value") || op.contains("curve"), "specify a value or curve");
    if (point == points.end()) {
      points.push_back({{"row", row}, {"value", op.at("value")}});
      point = points.end() - 1;
    }
    if (op.contains("value")) (*point)["value"] = op["value"];
    if (op.contains("curve")) (*point)["curve"] = op["curve"];
  }
}

void editRegion(json& song, json& pattern, const json& op, const std::string& action) {
  const int track = integer(op, "track", 1, kMaxTracks);
  const int first = integer(op, "from", 0, kMaxRows - 1);
  const int end = integer(op, "end", first + 1, kMaxRows);
  const int delta = op.contains("transpose") ? integer(op, "transpose", -127, 127) : 0;
  const int rows = pattern.contains("rows") ? integer(pattern, "rows", 1, kMaxRows) : 64;
  require(end <= rows, "range exceeds source pattern");
  // A pitch filter works on stored keys even in a transposed section. A
  // strip release is not a key. It must stay when editing just one voice.
  std::set<int> selected;
  if (op.contains("pitches")) {
    const auto& pitches = op.at("pitches");
    require(pitches.is_array() && !pitches.empty() && pitches.size() <= 128, "select 1..128 distinct MIDI pitches");
    for (const auto& value : pitches) {
      require(value.is_number_integer() && value.get<double>() >= 0 && value.get<double>() <= 127,
              "pitches must be MIDI integers in 0..127");
      const int pitch = value.get<int>();
      require(selected.insert(pitch).second, "pitches must be distinct");
      require(pitch + delta >= 0 && pitch + delta <= 127, "selection would exceed MIDI range");
    }
  }
  auto inside = [&](const json& n, int tr, int a, int b, int shift = 0) {
    if (n.at("track") != tr || n.at("row") < a || n.at("row") >= b) return false;
    if (selected.empty()) return true;
    const int pitch = integer(n, "note", -1, 127);
    return pitch >= 0 && selected.contains(pitch - shift);
  };
  auto& notes = pattern["notes"];
  if (notes.is_null()) notes = json::array();
  require(notes.is_array(), "notes must be an array");
  if (action == "erase") {
    keys(op, {"op", "pattern", "track", "from", "end", "pitches"});
    notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const json& n) { return inside(n, track, first, end); }),
                notes.end());
    return;
  }
  if (action == "transform") {
    keys(op, {"op", "pattern", "track", "from", "end", "pitches", "transpose", "velocity", "gate", "delay", "chance",
              "ratchet"});
    require(op.size() > (op.contains("pitches") ? 6u : 5u), "transform requires at least one change");
    for (auto& n : notes)
      if (inside(n, track, first, end) && n.at("note") != -1) {
        int note = integer(n, "note", 0, 127) + delta;
        require(note >= 0 && note <= 127, "transposition would exceed the MIDI range");
        n["note"] = note;
        for (auto key : {"velocity", "gate", "delay", "chance", "ratchet"})
          if (op.contains(key)) n[key] = op[key];
      }
    return;
  }
  keys(op, {"op", "pattern", "track", "from", "end", "pitches", "to_pattern", "to_track", "row", "transpose", "move",
            "overlay", "replace"});
  const auto& id = op.contains("to_pattern") ? op["to_pattern"] : op.at("pattern");
  auto& patterns = song.at("patterns");
  auto to = std::find_if(patterns.begin(), patterns.end(), [&](const auto& p) { return p.at("id") == id; });
  require(to != patterns.end(), "unknown destination pattern");
  const int tr = op.contains("to_track") ? integer(op, "to_track", 1, kMaxTracks) : track;
  const int at = integer(op, "row", 0, kMaxRows - 1);
  int stop = at + end - first;
  require(stop <= (to->contains("rows") ? integer(*to, "rows", 1, kMaxRows) : 64), "range exceeds destination pattern");
  auto copied = json::array();
  for (auto& n : notes)
    if (inside(n, track, first, end)) {
      auto clone = n;
      clone["track"] = tr;
      clone["row"] = integer(n, "row", 0, kMaxRows - 1) + at - first;
      if (n.at("note") != -1) {
        int pitch = integer(n, "note", 0, 127) + delta;
        require(pitch >= 0 && pitch <= 127, "copy would exceed MIDI range");
        clone["note"] = pitch;
      }
      copied.push_back(std::move(clone));
    }
  const auto move = op.value("move", false);
  const auto overlay = op.value("overlay", false);
  const auto replace = op.value("replace", false);
  require(!replace || !overlay, "choose either replace or overlay");
  require(!copied.empty() || (!move && selected.empty()), "no source notes in this selection");
  if (move)
    notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const auto& n) { return inside(n, track, first, end); }),
                notes.end());
  auto& dest = (*to)["notes"];
  if (dest.is_null()) dest = json::array();
  require(dest.is_array(), "destination notes must be an array");
  auto occupied = [&](const auto& n) { return inside(n, tr, at, stop, delta); };
  if (replace)
    dest.erase(std::remove_if(dest.begin(), dest.end(), occupied), dest.end());
  else if (!overlay)
    require(std::none_of(dest.begin(), dest.end(), occupied), "copy destination contains notes");
  dest.insert(dest.end(), copied.begin(), copied.end());
}

// Only the layout and arrangement lanes need to resolve during a ripple edit.
// An agent can still fill in notes, clips or missing lane targets later in the batch.
Song layout(const json& song, bool points) {
  json patterns = json::array();
  for (const auto& p : song.at("patterns")) {
    json entry = {{"id", p.at("id")}};
    if (p.contains("rows")) entry["rows"] = p.at("rows");
    patterns.push_back(std::move(entry));
  }
  json j = {{"patterns", std::move(patterns)}, {"order", song.at("order")}};
  if (points) j["automation"] = song.at("automation");
  if (points && song.contains("cues")) j["cues"] = song.at("cues");
  if (points && song.contains("clips")) j["clips"] = song.at("clips");
  return readSong(j);
}

float settingOf(const std::string& key, const ParamInfo& info, const json& value);
void curveOperation(const Session& s, json& song, const json& op) {
  auto doc = readSong(song);
  auto from = op.at("from").get<double>(), through = op.at("through").get<double>();
  auto action = op.at("action").get<std::string>();
  LaneAddress ref{op.value("pattern", std::string{}), op.at("target").get<std::string>()};
  require(!op.contains("pattern") || !ref.pattern.empty(), "Omit pattern for a song lane");
  auto lookup = [&](const std::string& key) {
    auto control = findControl(s, key);
    return control ? s.paramInfo(*control) : nullptr;
  };
  auto* info = lookup(ref.target);
  if (action == "draw") {
    keys(op, {"op", "action", "pattern", "target", "from", "through", "wave", "a", "b", "cycles", "split", "seed",
              "knob", "replace"});
    require(info, "Unknown automation control " + ref.target);
    Motion spec;
    spec.wave = waveByKey(op.at("wave").get<std::string>());
    const auto& detail = waveDetail(spec.wave);
    for (auto tag : {"a", "b"}) {
      const float value = settingOf(ref.target + " " + tag, *info, op.at(tag));
      (tag[0] == 'a' ? spec.a : spec.b) = value;
    }
    if (op.contains("cycles")) spec.cycles = integer(op, "cycles", 1, detail.repeats ? 128 : 1);
    if (op.contains("split")) {
      require(detail.split && op.at("split").is_number(), "split needs a triangle, swell, pump or pulse");
      spec.split = op.at("split").get<double>();
    }
    if (op.contains("seed")) {
      require(detail.random, "seed needs random or drift");
      spec.seed = integer(op, "seed", 0, 65535);
    }
    spec.knob = op.value("knob", true);
    applyMotion(doc, ref, *info, from, through, spec, op.value("replace", false));
  } else if (action == "move" || action == "copy") {
    keys(op, {"op", "action", "pattern", "target", "from", "through", "to_pattern", "to_target", "row", "length",
              "replace"});
    auto dest = ref;
    if (op.contains("to_pattern")) {
      if (op["to_pattern"].is_null())
        dest.pattern.clear();
      else {
        dest.pattern = op["to_pattern"].get<std::string>();
        require(!dest.pattern.empty(), "Use null for a song destination");
      }
    }
    if (op.contains("to_target")) dest.target = op["to_target"].get<std::string>();
    auto block = copyCurve(doc, ref, from, through, info);
    if (action == "move") editCurve(doc, ref, info, from, through, {CurveEdit::Remove});
    std::optional<double> length;
    if (op.contains("length")) length = op.at("length").get<double>();
    pasteCurve(doc, dest, lookup(dest.target), op.at("row").get<double>(), block, op.value("replace", false), length);
  } else {
    CurveOptions opt{CurveEdit::Remove};
    if (action == "remove" || action == "reverse") {
      keys(op, {"op", "action", "pattern", "target", "from", "through"});
      if (action == "reverse") opt.action = CurveEdit::Reverse;
    } else if (action == "shape") {
      keys(op, {"op", "action", "pattern", "target", "from", "through", "curve"});
      opt.action = CurveEdit::Shape;
      auto curve = op.at("curve").get<std::string>();
      opt.shape = curve == "hold"     ? Shape::Hold
                  : curve == "linear" ? Shape::Linear
                  : curve == "smooth" ? Shape::Smooth
                                      : throw std::invalid_argument("Choose hold, linear or smooth");
    } else if (action == "scale") {
      keys(op, {"op", "action", "pattern", "target", "from", "through", "factor", "offset"});
      opt.action = CurveEdit::Scale;
      require(op.contains("factor") || op.contains("offset"), "Give factor or offset");
      opt.factor = op.value("factor", 1.);
      opt.offset = op.value("offset", 0.);
    } else if (action == "thin") {
      keys(op, {"op", "action", "pattern", "target", "from", "through", "tolerance"});
      opt.action = CurveEdit::Thin;
      opt.tolerance = op.at("tolerance").get<double>();
    } else
      throw std::invalid_argument("Unknown curve action");
    editCurve(doc, ref, info, from, through, opt);
  }
  normalizeSong(doc);
  song = writeSong(doc);
}

// Decode only the affected pattern here. Later operations in this batch can
// still finish an unrelated order edit or replace notes on another pattern.
void editClip(const Session& s, json& song, json& dest, const json& op);

// An audio loop that follows the song: its beats come from what's known of the file.
void placeLoop(const Session& s, json& song, json& dest, const json& op) {
  keys(op, {"op", "pattern", "scope", "track", "file", "row", "length", "beats", "bpm", "pitch", "key", "gain", "offset", "seconds", "replace"});
  const bool absolute = &song == &dest;
  const auto file = op.at("file").get<std::string>();
  const auto path = s.resolveSample(file);
  std::error_code ec;
  require(std::filesystem::is_regular_file(path, ec), "There is no file " + file);
  const auto about = sampleAbout(s.paths(), path);
  require(about.status() == "ready", "Can't play " + file);
  const double offset = op.value("offset", 0.0);
  require(offset < about.info.seconds, "offset is past the end of the file");
  const bool piece = op.contains("seconds");  // a phrase, not a loop
  const double seconds = piece ? std::min(op.at("seconds").get<double>(), about.info.seconds - offset) : about.info.seconds - offset;
  LoopLength loop;
  if (op.contains("beats"))
    loop.beats = op.at("beats").get<double>();
  else {
    const double bpm = op.value("bpm", static_cast<double>(about.bpm));
    const auto found = loopLength(seconds, bpm);
    require(bpm > 0 || !piece, "The tempo of " + path.filename().string() + " isn't known. Give the file's bpm, or place it as a clip with mode once, offset and span");
    char choices[128];
    std::snprintf(choices, sizeof choices, "4 beats is %.1f bpm, 8 is %.1f, 16 is %.1f, 32 is %.1f", 240 / seconds, 480 / seconds,
                  960 / seconds, 1920 / seconds);
    require(found.has_value(), "The tempo of " + path.filename().string() + " isn't known. Give beats or bpm: " + choices);
    loop = piece ? LoopLength{std::max(0.25, seconds * bpm / 60), 0} : *found;
  }
  double pitch = op.value("pitch", 0.0);
  if (op.contains("key")) {
    require(!op.contains("pitch"), "Give key or pitch");
    const auto to = sampleKey(op.at("key").get<std::string>());
    require(!to.empty(), "key expects a key such as Eb or F#m");
    require(!about.key.empty(), "The key of " + path.filename().string() + " isn't known. Give pitch");
    pitch = keyShift(about.key, to);
  }
  const double perBeat = song.value("rows_per_beat", 4), row = op.value("row", 0.0);
  const double length = op.contains("length") ? op.at("length").get<double>()
                        : absolute            ? loop.beats * perBeat
                        : piece               ? std::min(loop.beats * perBeat, dest.value("rows", 64) - row)
                                              : dest.value("rows", 64) - row;
  require(length > 0, "row is past the end of the pattern");
  auto& list = dest["clips"];
  if (list.is_null()) list = json::array();
  require(list.is_array(), "clips must be an array");
  const int track = op.at("track").get<int>();
  if (op.value("replace", false))
    for (auto it = list.begin(); it != list.end();)
      it = it->at("track") == track && it->at("row").get<double>() < row + length &&
                   it->at("row").get<double>() + it->at("length").get<double>() > row
               ? list.erase(it)
               : it + 1;
  json clip = {{"file", file}, {"track", track}, {"row", row}, {"length", length}, {"mode", "stretch"}, {"beats", loop.beats}};
  if (piece) {
    clip["span"] = seconds;
    clip["fade_in"] = 4;  // a cut in the middle of a sound would click
    clip["fade_out"] = 20;
  } else if (loop.seconds > 0)
    clip["span"] = loop.seconds;
  if (offset > 0) clip["offset"] = offset;
  if (pitch != 0) clip["pitch"] = pitch;
  if (op.contains("gain")) clip["gain"] = op.at("gain");
  list.push_back(std::move(clip));
}

void editClip(const Session& s, json& song, json& dest, const json& op) {
  const bool absolute = &song == &dest;
  const auto mode = op.at("action").get<std::string>();
  auto& list = dest.at("clips");
  require(list.is_array() && !list.empty(), absolute ? "song has no global clips" : "pattern has no clips");
  const int index = integer(op, "index", 0, static_cast<int>(list.size()) - 1);
  if (mode == "update") {
    keys(op, {"op", "pattern", "action", "index", "changes"});
    const auto& patch = op.at("changes");
    require(patch.is_object() && !patch.empty(), "clip update needs changes");
    auto& item = list[index];
    if (patch.contains("fade_in") || patch.contains("fade_in_curve") || patch.contains("trim_in"))
      item.erase("carry_in");
    if (patch.contains("fade_out") || patch.contains("fade_out_curve") || patch.contains("trim_out"))
      item.erase("carry_out");
    item.update(patch);
  }
  Song temporary;
  if (absolute) {
    auto grid = writeSong(layout(song, false));
    for (const auto* key : {"bpm", "rows_per_beat", "beats_per_bar", "swing"})
      if (song.contains(key)) grid[key] = song.at(key);
    grid["clips"] = list;
    temporary = readSong(grid);
  } else {
    json current = {{"id", "01"}, {"rows", dest.value("rows", 64)}, {"clips", list}};
    auto grid = writeSong(Song::scratch());
    grid["patterns"] = json::array({current});
    temporary = readSong(grid);
  }
  auto p = absolute ? ClipLane(temporary) : ClipLane(temporary.patterns.front());
  if (mode == "crossfade") {
    keys(op, {"op", "index", "action", "with", "curve"});
    require(absolute, "Crossfades use song clips");
    crossfadeAudio(s, temporary, index, integer(op, "with", 0, static_cast<int>(list.size()) - 1),
                   fadeCurve(op.value("curve", std::string("power"))));
  } else if (mode == "split") {
    keys(op, {"op", "pattern", "action", "index", "row"});
    splitClip(p, index, op.at("row").get<double>());
  } else if (mode == "trim" || mode == "erase") {
    keys(op, {"op", "pattern", "action", "index", "from", "end"});
    if (mode == "trim")
      trimClip(p, index, op.at("from").get<double>(), op.at("end").get<double>());
    else
      eraseClipRange(p, index, op.at("from").get<double>(), op.at("end").get<double>());
  } else if (mode == "copy") {
    keys(op, {"op", "pattern", "action", "index", "row", "track", "to_pattern", "to_scope"});
    const auto to = op.value("to_pattern", op.value("pattern", std::string{}));
    require(!op.contains("to_pattern") || !to.empty(), "Use a valid destination pattern ID");
    const auto track = op.contains("track") ? integer(op, "track", 1, kMaxTracks) - 1 : p.clips[index].track;
    const double row = op.at("row").get<double>();
    if (op.contains("to_scope")) {
      require(!absolute && !op.contains("to_pattern") && op.at("to_scope") == "song",
              "Choose a single destination for this clip");
      auto entry = list[index];
      entry["track"] = track + 1;
      entry["row"] = row;
      auto& target = song.at("clips");
      require(target.is_array() && target.size() < kMaxSongClips, "Song clip list unavailable or full");
      target.push_back(std::move(entry));
      return;
    }
    if (to != op.value("pattern", std::string{})) {
      for (auto& pat : song.at("patterns"))
        if (pat.at("id") == to) {
          auto entry = list[index];
          entry["track"] = track + 1;
          entry["row"] = row;
          auto& target = pat["clips"];
          if (target.is_null()) target = json::array();
          require(target.is_array() && target.size() < kMaxClips, "destination clip list unavailable or full");
          target.push_back(std::move(entry));
          return;
        }
      throw std::invalid_argument("unknown destination pattern: " + to);
    }
    duplicateClip(p, index, row, track);
  } else if (mode == "reveal" || mode == "remove") {
    keys(op, {"op", "pattern", "action", "index"});
    if (mode == "reveal")
      revealClip(p, index);
    else
      removeClip(p, index);
  } else
    require(mode == "update", "unknown clip action: " + mode);
  auto saved = writeSong(temporary);
  list = absolute ? std::move(saved["clips"]) : std::move(saved["patterns"][0]["clips"]);
}

// A source key is stable when operations earlier in the same batch have
// inserted or removed other notes. Optional simultaneous index + key acts
// as a guard against editing a different member of the stack.
void editNote(json& song, json& pattern, const json& op) {
  const auto mode = op.at("action").get<std::string>();
  if (mode == "remove")
    keys(op, {"op", "pattern", "action", "index", "match"});
  else if (mode == "update")
    keys(op, {"op", "pattern", "action", "index", "match", "changes"});
  else if (mode == "copy")
    keys(op, {"op", "pattern", "action", "index", "match", "changes", "to_pattern"});
  else
    throw std::invalid_argument("Choose update, copy or remove for note");
  auto& notes = pattern.at("notes");
  require(notes.is_array() && !notes.empty(), "Pattern has no notes");
  int index = -1;
  if (op.contains("index")) index = integer(op, "index", 0, static_cast<int>(notes.size()) - 1);
  if (op.contains("match")) {
    const auto& match = op.at("match");
    keys(match, {"row", "track", "note", "delay"});
    int row = integer(match, "row", 0, kMaxRows - 1);
    int track = integer(match, "track", 1, kMaxTracks);
    int pitch = integer(match, "note", -1, 127);
    if (match.contains("delay"))
      require(match["delay"].is_number() && match["delay"] >= 0 && match["delay"] < 1, "Expected delay in [0,1)");
    auto matches = [&](const json& n) {
      return n.at("row") == row && n.at("track") == track && n.at("note") == pitch &&
             (!match.contains("delay") || n.value("delay", 0.) == match["delay"].get<double>());
    };
    if (index >= 0)
      require(matches(notes.at(index)), "Source note has changed");
    else
      for (size_t i = 0; i < notes.size(); ++i)
        if (matches(notes[i])) {
          require(index < 0, "Ambiguous source note, include delay or index");
          index = static_cast<int>(i);
        }
    require(index >= 0, "No matching source note");
  }
  require(index >= 0, "Supply a note index or a match object");
  if (mode == "remove") {
    notes.erase(notes.begin() + index);
    return;
  }
  auto result = notes.at(index);
  if (op.contains("changes")) {
    const auto& patch = op.at("changes");
    keys(patch, {"row", "track", "note", "velocity", "delay", "gate", "chance", "ratchet"});
    require(!patch.empty(), "Expected at least one changed note field");
    result.update(patch);
  } else
    require(mode == "copy" && op.contains("to_pattern"), "Expected note changes");
  if (mode == "update") {
    notes[index] = std::move(result);
    return;
  }
  json* dest = &pattern;
  if (op.contains("to_pattern")) {
    dest = nullptr;
    for (auto& candidate : song.at("patterns"))
      if (candidate.at("id") == op["to_pattern"]) dest = &candidate;
    require(dest, "Unknown destination pattern");
  }
  auto& copied = (*dest)["notes"];
  if (copied.is_null()) copied = json::array();
  require(copied.is_array(), "Expected notes array");
  copied.push_back(std::move(result));
}

void editCell(const json& song, json& pattern, const json& op) {
  const int track = integer(op, "track", 1, kMaxTracks);
  const int row = integer(op, "row", 0, kMaxRows - 1);
  auto& notes = pattern["notes"];
  if (notes.is_null()) notes = json::array();
  require(notes.is_array(), "Expected notes array");
  const auto occupied = [&](const json& note) { return note.at("row") == row && note.at("track") == track; };
  if (op.value("replace", false))
    notes.erase(std::remove_if(notes.begin(), notes.end(), occupied), notes.end());
  else
    require(std::none_of(notes.begin(), notes.end(), occupied),
            "Cell already contains notes, use replace to overwrite");
  json items;
  if (op.contains("chord")) {
    keys(op, {"op", "pattern", "track", "row", "chord", "replace"});
    // Reuse the draft parser, voicing and strum expansion. Stage one
    // isolated shape so adjacent cells and the owner's draft stay intact.
    auto staging = writeSong(Song::scratch());
    if (song.contains("harmony")) {
      const auto& settings = song.at("harmony");
      for (const auto* field : {"key", "scale", "octave", "smooth"})
        if (settings.contains(field)) staging["harmony"][field] = settings.at(field);
    }
    staging["harmony"]["draft"] = json::array({op.at("chord")});
    auto shape = readSong(staging);
    require(shape.harmony.draft.front().play.mode == "stack",
            "cell accepts a chord stack only. Use a draft slot and write_draft for other play modes");
    writeDraft(shape, 0, track - 1, 0, false, 0);
    items = writeSong(shape)["patterns"][0]["notes"];
  } else {
    keys(op, {"op", "pattern", "track", "row", "items", "replace"});
    items = op.at("items");
    require(items.is_array() && !items.empty() && items.size() <= kMaxPoly, "Use 1..16 items per cell");
    for (const auto& item : items) keys(item, {"note", "velocity", "delay", "gate", "chance", "ratchet"});
  }
  for (auto& item : items) {
    item["track"] = track;
    item["row"] = row;
    notes.push_back(std::move(item));
  }
}

// Keep register edits independent of the number of notes in the session.
// Reuse the song reader for symbolic chord spelling, timing and validation.
void editVoices(json& song, const json& op) {
  auto part = writeSong(Song::scratch());
  part["harmony"] = song.at("harmony");
  auto parsed = readSong(part);
  auto& h = parsed.harmony;
  require(!h.draft.empty(), "Add chords to the working draft first");
  const auto last = static_cast<int>(h.draft.size()) - 1;
  const auto action = op.at("action").get<std::string>();
  if (action == "fit") {
    keys(op, {"op", "action", "profile", "loop", "keep_bass", "keep_top", "pins", "low", "high"});
    VoiceSettings s;
    const auto mode = op.value("profile", "flow");
    require(mode == "flow" || mode == "compact" || mode == "open", "Choose flow, compact or open");
    s.style = mode == "open" ? LeadStyle::Open : mode == "compact" ? LeadStyle::Compact : LeadStyle::Flow;
    s.loop = op.value("loop", true);
    s.keepBass = op.value("keep_bass", false);
    s.keepTop = op.value("keep_top", false);
    if (!last) s.pins.clear();
    if (op.contains("low")) s.low = integer(op, "low", 0, 127);
    if (op.contains("high")) s.high = integer(op, "high", 0, 127);
    if (op.contains("pins")) {
      const auto& pins = op.at("pins");
      require(pins.is_array() && pins.size() <= h.draft.size(), "Supply a list of pinned slot indices");
      s.pins.clear();
      for (const auto& pin : pins) {
        require(pin.is_number_integer() && pin.get<double>() >= 0 && pin.get<double>() <= last,
                "Pin index out of range");
        s.pins.push_back(pin.get<int>());
      }
    }
    h = withRegisters(h, leadVoices(h, s));
  } else if (action == "move" || action == "set") {
    auto plan = soundingKeys(h);
    auto i = integer(op, "index", 0, last);
    if (action == "move") {
      keys(op, {"op", "action", "index", "voice", "steps"});
      auto voice = integer(op, "voice", 1, static_cast<int>(plan[i].size())) - 1;
      plan[i] = liftKey(plan[i], voice, integer(op, "steps", -10, 10));
    } else {
      keys(op, {"op", "action", "index", "pitches"});
      const auto& pitches = op.at("pitches");
      require(pitches.is_array() && pitches.size() == plan[i].size(), "Keep the same number of keys");
      for (const auto& note : pitches)
        require(note.is_number_integer() && note.get<double>() >= 0 && note.get<double>() <= 127,
                "Use integer MIDI keys 0..127");
      plan[i] = pitches.get<Keys>();
      setRegisters(h, h.draft[i], plan[i]);
    }
    h = withRegisters(h, plan);
  } else if (action == "freeze" || action == "release") {
    keys(op, {"op", "action", "index"});
    auto plan = soundingKeys(h);
    int selected = op.contains("index") ? integer(op, "index", 0, last) : -1;
    for (int i = 0; i <= last; ++i) {
      if (selected >= 0 && i != selected) continue;
      if (action == "freeze")
        h.draft[i] = setRegisters(h, h.draft[i], plan[i]);
      else
        h.draft[i].octaves.clear();
    }
  } else
    throw std::invalid_argument("Choose fit, set, move, freeze or release");
  validateHarmony(h);
  song["harmony"]["draft"] = writeSong(parsed).at("harmony").at("draft");
}

void editPad(json& song, const json& op) {
  json part = writeSong(Song::scratch());
  part["harmony"] = song.at("harmony");
  auto next = readSong(part);
  auto& h = next.harmony;
  auto layout = padPage(h);
  const auto mode = op.at("action").get<std::string>();
  if (mode == "map") {
    keys(op, {"op", "action", "triggers"});
    const auto& list = op.at("triggers");
    require(list.is_array() && list.size() == kChordPadCount, "Set exactly 16 MIDI notes");
    std::array<int, kChordPadCount> notes{};
    for (int i = 0; i < kChordPadCount; ++i) {
      require(list[i].is_number_integer() && list[i].get<double>() >= 0 && list[i].get<double>() <= 127,
              "MIDI trigger notes must be integers in 0..127");
      notes[i] = list[i].get<int>();
    }
    mapTriggers(layout, notes);
  } else {
    int pad = integer(op, "pad", 1, kChordPadCount);
    auto& slot = layout[pad - 1];
    if (mode == "set") {
      keys(op, {"op", "action", "pad", "trigger", "label", "chord"});
      require(op.size() > 3, "Supply a trigger, label or chord");
      if (op.contains("trigger")) assignTrigger(layout, pad, integer(op, "trigger", 0, 127));
      if (op.contains("label")) slot.label = op.at("label").get<std::string>();
      if (op.contains("chord")) {
        part["harmony"]["pads"] = json::array({{{"pad", 1}, {"chord", op.at("chord")}}});
        slot.chord = readSong(part).harmony.pads.at(0).chord;
      }
    } else if (mode == "assign") {
      keys(op, {"op", "action", "pad", "from", "index"});
      const std::string from = op.at("from").get<std::string>();
      require(from == "draft" || from == "favorites", "Choose draft or favorites");
      const auto& list = from == "draft" ? h.draft : h.favorites;
      require(!list.empty(), "No chords in " + from);
      slot.chord = list[integer(op, "index", 0, static_cast<int>(list.size()) - 1)];
    } else if (mode == "clear") {
      keys(op, {"op", "action", "pad"});
      slot.chord.reset();
      slot.label.clear();
    } else if (mode == "append") {
      keys(op, {"op", "action", "pad"});
      require(slot.chord.has_value(), "Assign a chord to this pad first");
      require(h.draft.size() < kMaxDraftSlots, "Draft is full");
      h.draft.push_back(*slot.chord);
    } else if (mode == "swap") {
      keys(op, {"op", "action", "pad", "with"});
      auto& other = layout[integer(op, "with", 1, kChordPadCount) - 1];
      require(&slot != &other, "Choose two different pads");
      std::swap(slot.chord, other.chord);
      std::swap(slot.label, other.label);
    } else
      throw std::invalid_argument("Unknown chord_pad action");
  }
  savePadPage(h, layout);
  song["harmony"] = writeSong(next).at("harmony");
}

ScenePlan sceneEdit(const json& op) {
  keys(op, {"op", "order", "occurrence", "after", "ripple", "link", "items"});
  ScenePlan plan;
  plan.order = integer(op, "order", 0, kMaxOrders - 1);
  for (const auto& flag : {"after", "link", "ripple"})
    require(!op.contains(flag) || op.at(flag).is_boolean(), std::string(flag) + " must be boolean");
  plan.after = op.value("after", false);
  plan.link = op.value("link", false);
  plan.ripple = op.value("ripple", false);
  if (op.contains("occurrence")) {
    require(!plan.after, "Choose occurrence or after, not both");
    plan.occurrence = integer(op, "occurrence", 0, 63);
  }
  const auto& items = op.at("items");
  require(items.is_array() && !items.empty() && items.size() <= kMaxScenes, "Supply 1..32 scene items");
  for (const auto& item : items) {
    keys(item, {"label", "tracks", "repeat", "as"});
    auto& scene = plan.items.emplace_back();
    if (item.contains("label")) scene.label = item.at("label").get<std::string>();
    if (item.contains("repeat")) scene.repeat = integer(item, "repeat", 1, 64);
    if (item.contains("as")) {
      scene.copy = item.at("as").get<std::string>();
      require(!scene.copy.empty(), "Supply a new pattern ID");
    }
    if (item.contains("tracks")) {
      const auto& list = item.at("tracks");
      require(list.is_array() && list.size() <= kMaxTracks, "Supply an array of track numbers");
      scene.tracks.reset();
      for (const auto& tr : list) {
        require(tr.is_number_integer() && tr.get<double>() >= 1 && tr.get<double>() <= kMaxTracks,
                "Choose tracks 1..256");
        int track = tr.get<int>() - 1;
        require(!scene.tracks.test(track), "Duplicate scene track");
        scene.tracks.set(track);
      }
    }
  }
  return plan;
}

PlacePattern placement(const json& op) {
  PlacePattern spec;
  const auto mode = op.at("action").get<std::string>();
  spec.source = op.at("pattern").get<std::string>();
  if (mode == "remove_unused") {
    keys(op, {"op", "action", "pattern"});
    spec.action = PlacePattern::RemoveUnused;
  } else {
    spec.index = integer(op, "index", 0, kMaxOrders - 1);
    if (op.contains("as")) {
      spec.copy = op.at("as").get<std::string>();
      require(!spec.copy.empty(), "Choose a fresh pattern ID");
    }
    if (mode == "insert") {
      keys(op, {"op", "action", "pattern", "index", "as", "ripple"});
      spec.action = PlacePattern::Insert;
    } else if (mode == "replace") {
      keys(op, {"op", "action", "pattern", "index", "as", "occurrence", "ripple"});
      spec.action = PlacePattern::Replace;
    } else {
      require(mode == "layers", "Unknown place_pattern action");
      keys(op, {"op", "action", "pattern", "index", "as", "occurrence", "tracks", "fit"});
      spec.action = PlacePattern::Layers;
      const auto& tracks = op.at("tracks");
      require(tracks.is_array() && !tracks.empty() && tracks.size() <= kMaxTracks, "Choose one or more tracks");
      for (const auto& n : tracks) {
        require(n.is_number_integer() && n >= 1 && n <= kMaxTracks, "Expected track in 1..256");
        const int t = n.get<int>() - 1;
        require(!spec.tracks[t], "Duplicate layer track");
        spec.tracks.set(t);
      }
      spec.fit = op.value("fit", false);
    }
    spec.repeat = op.contains("occurrence") ? integer(op, "occurrence", 0, 63) : 0;
    spec.ripple = op.value("ripple", false);
  }
  return spec;
}

// The song during a batch, as JSON or as a Song: whichever the last operation
// used. Converting a long song both ways for every operation was most of the
// time a large batch took.
class Work {
 public:
  explicit Work(const Song& song) : song_(song), haveSong_(true) {}
  json& doc() {
    if (!haveJson_) {
      json_ = writeSong(song_);
      haveJson_ = true;
    }
    haveSong_ = false;
    return json_;
  }
  const Song& song() {
    if (!haveSong_) {
      song_ = readSong(json_);
      haveSong_ = true;
    }
    return song_;
  }
  int tracks() const {
    if (haveSong_) return song_.trackCount();
    const auto it = json_.find("track_names");
    return it != json_.end() && it->is_array() ? static_cast<int>(it->size()) : kMaxTracks;
  }
  void set(Song next) {
    normalizeSong(next);
    song_ = std::move(next);
    haveSong_ = true;
    haveJson_ = false;
  }

 private:
  json json_;
  Song song_;
  bool haveJson_ = false, haveSong_ = false;
};

void placeDraft(Work& work, const json& dest, bool insert) {
  Song next = work.song();
  if (insert) {
    keys(dest, {"op", "after_order", "track", "ripple"});
    const int at = integer(dest, "after_order", 0, static_cast<int>(next.order.size()) - 1);
    const Song before = next;
    const int added = insertDraft(next, at, integer(dest, "track", 1, kMaxTracks) - 1);
    if (dest.value("ripple", false)) followSections(before, next, {SectionEdit::Insert, at + 1, added});
    work.set(std::move(next));
    return;
  }
  keys(dest, {"op", "pattern", "order", "track", "row", "replace", "ripple"});
  require(dest.contains("order") != dest.contains("pattern"), "write_draft requires a pattern or an order index");
  int index = 0, transpose = 0;
  if (dest.contains("order")) {
    const auto& order = next.order.at(integer(dest, "order", 0, static_cast<int>(next.order.size()) - 1));
    index = next.index(order.pattern);
    transpose = order.transpose;
  } else
    index = next.index(dest.at("pattern").get<std::string>());
  require(index >= 0, "unknown write_draft pattern");
  const Song before = next;
  writeDraft(next, index, integer(dest, "track", 1, kMaxTracks) - 1, integer(dest, "row", 0, kMaxRows - 1),
             dest.value("replace", false), transpose);
  if (dest.value("ripple", false)) followSections(before, next);
  work.set(std::move(next));
}

void documentOperation(const Session& s, json& song, const json& op);

// A track number past the song's last one, wherever an operation names it.
void needTracks(const json& at, int count, int depth = 0) {
  if (at.is_array()) {
    for (const auto& item : at)
      if (item.is_structured()) needTracks(item, count, depth + 1);
    return;
  }
  auto see = [&](const json& n) {
    if (n.is_number_integer() && n.get<double>() > count && n.get<double>() <= kMaxTracks)
      throw std::invalid_argument("There is no track " + n.dump() + ": the song has " + std::to_string(count) +
                                  R"(. Add it in the same edit with "tracks":[{"track":)" + n.dump() + "}]");
  };
  for (const auto& [key, value] : at.items()) {
    if (key == "track" || key == "to_track" || key == "last_track")
      see(value);
    else if (key == "tracks" && value.is_array())
      for (const auto& n : value) see(n);
    else if (value.is_structured() && depth < 4)
      needTracks(value, count, depth + 1);
  }
}

// Whole tracks: added, taken out, moved or copied with everything on them.
void trackEdit(Session& s, const json& op) {
  require(op.is_object() && op.contains("action") && op.at("action").is_string(),
          "needs an action: add, remove, move or duplicate");
  const auto action = op.at("action").get<std::string>();
  std::string error;
  if (action == "add") {
    keys(op, {"action", "count"});
    const int count = op.contains("count") ? integer(op, "count", 1, kMaxTracks) : 1;
    require(s.addTracks(count) >= 0, "a song has at most " + std::to_string(kMaxTracks) + " tracks");
    return;
  }
  const int track = integer(op, "track", 1, s.trackCount()) - 1;
  bool ok = false;
  if (action == "remove") {
    keys(op, {"action", "track"});
    ok = s.removeTrack(track, error);
  } else if (action == "move") {
    keys(op, {"action", "track", "to"});
    ok = s.moveTrack(track, integer(op, "to", 1, s.trackCount()) - 1, error);
  } else if (action == "duplicate") {
    keys(op, {"action", "track"});
    ok = s.duplicateTrack(track, error);
  } else
    throw std::invalid_argument("unknown action " + action + " (add, remove, move, duplicate)");
  require(ok, error.empty() ? "could not " + action + " track " + std::to_string(track + 1) : error);
}

// "kick", "Closed hat", "pad 3", a sample's name or a pitch such as C1.
int namedKey(const Session& s, int track, const std::string& word) {
  auto plainWord = [](std::string_view text) {
    std::string out;
    for (unsigned char c : text)
      if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
    return out;
  };
  if (track < 0 || track >= s.trackCount() || s.track(track).engine != EngineType::Drum) return stepPitch(word);
  const auto want = plainWord(word);
  require(!want.empty(), "Name a pad or a pitch");
  int found = -1;
  auto look = [&](auto matches) {
    for (int pad = 0; pad < DrumEngine::kPads && found < 0; ++pad)
      if (!s.track(track).pads[pad].sample.empty() && matches(pad)) found = pad;
  };
  look([&](int pad) { return plainWord(s.padName(track, pad)) == want || want == "pad" + std::to_string(pad + 1); });
  static const std::map<std::string, std::string, std::less<>> kShort{
      {"bd", "kick"}, {"kickdrum", "kick"}, {"bassdrum", "kick"}, {"sd", "snare"}, {"cp", "clap"}, {"rimshot", "rim"},
      {"hh", "hat"},  {"hihat", "hat"},     {"closed", "hat"},    {"ch", "hat"},   {"oh", "open"}, {"openhihat", "open"},
      {"tom", "mid_tom"}, {"cymbal", "crash"}, {"cowbell", "bell"}, {"perc", "block"}};
  const auto alias = kShort.find(want);
  const auto piece = plainWord(alias == kShort.end() ? want : alias->second);
  auto isPiece = [&](int pad) { return plainWord(kDrumPieces[pad].id) == piece || plainWord(kDrumPieces[pad].name) == piece; };
  // The user's own sample, "SO_deep_snare_04", beats the usual place of a snare.
  look([&](int pad) {
    if (!builtinDrum(s.track(track).pads[pad].sample)) {
      const auto own = plainWord(s.padName(track, pad));
      const auto has = [&](std::string_view part) { return own.find(part) != std::string::npos; };
      if (has(want)) return want != "hat" || !(has("ohat") || has("open"));
      // chat_01 is a closed hat and ohat_01 an open one.
      if (piece == "hat") return has("hat") && !has("ohat") && !has("open");
      if (piece == "open") return has("ohat") || has("openhat");
      return piece != want && has(piece);
    }
    return isPiece(pad);
  });
  look(isPiece);
  if (found >= 0) return static_cast<int>(std::lround(s.param(engineParamRef(track, DrumEngine::param(found, DrumEngine::kNote)))));
  try {
    return stepPitch(word);
  } catch (const std::invalid_argument&) {
    std::string known;
    look([&](int pad) {
      known += (known.empty() ? "" : ", ") + s.padName(track, pad);
      return false;
    });
    throw std::invalid_argument("track " + std::to_string(track + 1) + " has no pad called \"" + word + "\"" +
                                (known.empty() ? "" : ". It has " + known));
  }
}

// Notes may be written as names. Everything after this reads numbers.
void nameKeys(const Session& s, json& value, int track) {
  if (value.is_array()) {
    for (auto& item : value) nameKeys(s, item, track);
    return;
  }
  if (!value.is_object()) return;
  if (value.contains("track") && value.at("track").is_number_integer()) track = static_cast<int>(value.at("track").get<int64_t>()) - 1;
  for (const char* field : {"note", "hit"})
    if (value.contains(field) && value.at(field).is_string()) value[field] = namedKey(s, track, value.at(field).get<std::string>());
  for (auto& [key, item] : value.items())
    if (item.is_structured()) nameKeys(s, item, track);
}

void operation(const Session& s, Work& work, const json& given) {
  require(given.is_object() && given.contains("op") && given.at("op").is_string(), "each operation needs an \"op\" name");
  auto op = given;
  nameKeys(s, op, -1);
  if (op.at("op") == "steps" && op.contains("lines")) {
    // A whole beat: one line for each pad or pitch.
    const auto lines = op.at("lines");
    require(lines.is_object() && !lines.empty() && !op.contains("line") && !op.contains("hit") && op.contains("track") &&
                op.at("track").is_number_integer(),
            "lines pairs each pad or pitch with its steps, such as {\"kick\": \"x...x...\"}, in place of line and hit");
    op.erase("lines");
    if (!op.contains("mode")) op["mode"] = "hit";
    const bool replace = op.at("mode") == "replace";
    for (const auto& [name, text] : lines.items()) {
      op["hit"] = namedKey(s, static_cast<int>(op.at("track").get<int64_t>()) - 1, name);
      op["line"] = text;
      try {
        operation(s, work, op);
      } catch (const std::exception& e) {
        throw std::invalid_argument(name + ": " + e.what());
      }
      // The first line clears the passage. The others join it.
      if (replace) op["mode"] = "hit";
    }
    return;
  }
  const auto action = op.at("op").get<std::string>();
  needTracks(op, work.tracks());
  if (action == "write_draft" || action == "insert_draft") return placeDraft(work, op, action == "insert_draft");
  if (action == "chart") {
    auto doc = work.song();
    doc.harmony = applyChart(doc, readChart(op)).harmony;
    return work.set(std::move(doc));
  }
  if (action == "scenes") return work.set(buildScenes(work.song(), sceneEdit(op)).song);
  if (action == "parts") {
    const auto& doc = work.song();
    const auto plan = readParts(op);
    const auto score = scoreParts(doc, plan);
    return work.set(placeParts(doc, plan, score).song);
  }
  if (action == "groove") {
    auto doc = work.song();
    grooveEdit(doc, op);
    return work.set(std::move(doc));
  }
  if (action == "place_pattern") return work.set(placePattern(work.song(), placement(op)).song);
  if (action == "sections") {
    const auto mode = op.at("action").get<std::string>();
    const auto type = mode == "copy"     ? SectionAction::Copy
                      : mode == "clone"  ? SectionAction::Clone
                      : mode == "remove" ? SectionAction::Remove
                      : mode == "move"   ? SectionAction::Move
                      : mode == "unlink" ? SectionAction::Unlink
                                         : throw std::invalid_argument("sections action must be copy, clone, remove, move or unlink");
    if (mode == "unlink" || mode == "remove")
      keys(op, {"op", "action", "index", "count", "ripple"});
    else
      keys(op, {"op", "action", "index", "count", "to", "ripple"});
    const int index = integer(op, "index", 0, kMaxOrders - 1);
    const int count = integer(op, "count", 1, kMaxOrders);
    const int to = (mode == "move" || op.contains("to")) ? integer(op, "to", 0, kMaxOrders - 1) : index + count;
    return work.set(editSections(work.song(), type, index, count, to, op.value("ripple", false)).song);
  }
  documentOperation(s, work.doc(), op);
}

void documentOperation(const Session& s, json& song, const json& op) {
  if (op.at("op") == "comp") {
    keys(op, {"op", "file", "pattern", "row", "track", "order", "repeat", "take", "picks", "fade_ms", "mode"});
    compEdit(s, song, op);
    return;
  }
  if (op.at("op") == "curve") {
    curveOperation(s, song, op);
    return;
  }
  const auto action = op.at("op").get<std::string>();
  if (action == "lead") {
    editVoices(song, op);
    return;
  }
  if (action == "chord_pad") {
    editPad(song, op);
    return;
  }
  if (action == "cue") {
    const auto verb = op.at("action").get<std::string>();
    const auto id = op.at("id").get<std::string>();
    auto& list = song.at("cues");
    require(list.is_array(), "Expected song.cues array");
    auto at = std::find_if(list.begin(), list.end(), [&](const json& c) { return c.at("id") == id; });
    const bool add = verb == "add";
    if (add)
      require(at == list.end(), "Cue already exists: " + id);
    else
      require(at != list.end(), "Unknown cue: " + id);
    if (verb == "remove") {
      keys(op, {"op", "action", "id"});
      list.erase(at);
    } else if (verb == "reply") {
      keys(op, {"op", "action", "id", "by", "text", "status"});
      auto& thread = (*at)["replies"];
      if (thread.is_null()) thread = json::array();
      require(thread.is_array() && thread.size() < kCueReplies, "Cue thread full");
      thread.push_back({{"by", op.at("by")}, {"text", op.at("text")}});
      if (op.contains("status")) (*at)["status"] = op.at("status");
    } else {
      require(add || verb == "update", "Cue action must be add, update, reply or remove");
      keys(op, {"op", "action", "id", "title", "detail", "owner", "row", "end", "track", "status"});
      auto fields = op;
      fields.erase("op");
      fields.erase("action");
      if (add) {
        require(list.size() < kMaxCues && fields.contains("title"), "Need a title and a free cue slot");
        list.push_back(std::move(fields));
      } else {
        require(fields.size() > 1, "Provide at least one field to update");
        at->update(fields);
      }
    }
    return;
  }
  if (action == "play_chords") {
    keys(op, {"op", "start_slot", "count", "play", "source"});
    require(op.contains("source") != op.contains("play"), "Supply either play or source");
    auto& list = song.at("harmony").at("draft");
    require(list.is_array() && !list.empty() && list.size() <= kMaxDraftSlots, "Need an active chord draft");
    const int size = static_cast<int>(list.size());
    const int start = op.contains("start_slot") ? integer(op, "start_slot", 0, size - 1) : 0;
    const int count = op.contains("count") ? integer(op, "count", 1, size - start) : size - start;
    const auto play = op.contains("play")
                          ? op.at("play")
                          : list.at(integer(op, "source", 0, size - 1)).value("play", json{{"mode", "stack"}});
    for (int at = start; at < start + count; ++at) list.at(at)["play"] = play;
    return;
  }
  if (action == "read_chords") {
    keys(op, {"op", "action", "track", "pattern", "order", "from", "end", "minimum", "window", "fold", "full",
              "start_slot", "count", "allow_changes", "name"});
    auto next = readSong(song);
    chordReadEdit(next, op);
    song = writeSong(next);
    return;
  }
  if (action == "tone") {
    auto mode = op.at("action").get<std::string>();
    const auto change = mode == "add"      ? ToneAction::Add
                        : mode == "remove" ? ToneAction::Remove
                        : mode == "move"   ? ToneAction::Move
                                           : throw std::invalid_argument("Choose add, remove or move for tone");
    if (change == ToneAction::Move)
      keys(op, {"op", "action", "list", "index", "offset", "to"});
    else
      keys(op, {"op", "action", "list", "index", "offset"});
    auto which = op.value("list", std::string("draft"));
    require(which == "draft" || which == "favorites", "Choose draft or favorites");
    auto next = readSong(song);
    auto& h = next.harmony;
    auto& list = which == "draft" ? h.draft : h.favorites;
    require(!list.empty(), "No chords in " + which);
    auto& slot = list[integer(op, "index", 0, static_cast<int>(list.size()) - 1)];
    slot = editTone(h, slot, change, integer(op, "offset", 0, 36),
                    change == ToneAction::Move ? integer(op, "to", 0, 36) : -1);
    song = writeSong(next);
    return;
  }
  if (action == "order" && op.at("action") == "isolate") {
    keys(op, {"op", "action", "index", "occurrence"});
    auto next = readSong(song);
    isolateRepeat(next, integer(op, "index", 0, kMaxOrders - 1), integer(op, "occurrence", 0, 63));
    song = writeSong(next);
    return;
  }
  if (action == "order" && op.at("action") == "set") {
    // The whole arrangement at once.
    keys(op, {"op", "action", "items"});
    const auto& items = op.at("items");
    require(items.is_array() && !items.empty() && items.size() <= kMaxOrders, "items lists the sections in the order they play");
    auto order = json::array();
    std::set<std::string> used;
    for (const auto& item : items) {
      order.push_back(item.is_string() ? json{{"pattern", item}} : item);
      require(order.back().is_object() && order.back().contains("pattern") && order.back().at("pattern").is_string(),
              "each section needs its pattern");
      used.insert(order.back().at("pattern").get<std::string>());
    }
    auto& patterns = song.at("patterns");
    for (const auto& id : used)
      require(std::any_of(patterns.begin(), patterns.end(), [&](const auto& p) { return p.at("id") == id; }), "unknown pattern: " + id);
    song["order"] = std::move(order);
    // The blank pattern every project starts with goes once nothing plays it.
    const auto untouched = [](const auto& p) {
      const auto name = p.value("name", std::string{});
      return name.empty() || name == "Pattern " + p.at("id").template get<std::string>();
    };
    std::erase_if(patterns.get_ref<json::array_t&>(), [&](const auto& p) {
      const auto none = [&](const char* list) { return !p.contains(list) || p.at(list).empty(); };
      return !used.contains(p.at("id").template get<std::string>()) && untouched(p) && none("notes") &&
             none("clips") && none("automation");
    });
    return;
  }
  if ((action == "order" || action == "pattern") && op.contains("ripple")) {
    const bool move = op.at("ripple").get<bool>();
    auto edit = op;
    edit.erase("ripple");
    if (!move || (song.contains("automation") && song.at("automation").empty() &&
                  (!song.contains("cues") || song.at("cues").empty()) &&
                  (!song.contains("clips") || song.at("clips").empty()))) {
      documentOperation(s, song, edit);
      return;
    }
    const auto before = layout(song, true);
    documentOperation(s, song, edit);
    auto after = layout(song, false);
    SectionEdit change;
    if (action == "order") {
      const int index = edit.value("index", static_cast<int>(before.order.size()));
      if (edit.at("action") == "insert") change = {SectionEdit::Insert, index};
      if (edit.at("action") == "remove") change = {SectionEdit::Remove, index};
      if (edit.at("action") == "move") change = {SectionEdit::Move, index, 1, edit.at("to").get<int>()};
    }
    followSections(before, after, change);
    auto result = writeSong(after);
    song["automation"] = std::move(result["automation"]);
    song["cues"] = std::move(result["cues"]);
    song["clips"] = std::move(result["clips"]);
    return;
  }
  if (action == "idea") {
    keys(op, {"op", "action", "name"});
    auto& h = song.at("harmony");
    auto& list = h.at("ideas");
    require(list.is_array(), "ideas must be a list");
    auto name = op.at("name").get<std::string>();
    auto mode = op.at("action").get<std::string>();
    auto it = std::find_if(list.begin(), list.end(), [&](const auto& entry) { return entry.at("name") == name; });
    if (mode == "store") {
      require(it == list.end(), "a draft with this name already exists");
      require(list.size() < kMaxChordIdeas && !h.at("draft").empty(),
              "need a non-empty draft and a free saved draft slot");
      list.push_back({{"name", name},
                      {"key", h.at("key")},
                      {"octave", h.at("octave")},
                      {"scale", h.at("scale")},
                      {"smooth", h.at("smooth")},
                      {"draft", h.at("draft")}});
    } else {
      require(it != list.end(), "no saved draft called " + name);
      if (mode == "remove")
        list.erase(it);
      else if (mode == "recall") {
        h["key"] = it->value("key", 0);
        h["octave"] = it->value("octave", 3);
        h["scale"] = it->value("scale", std::string("major"));
        h["smooth"] = it->value("smooth", false);
        h["draft"] = it->at("draft");
      } else
        require(false, "idea action must be store, recall or remove");
    }
    return;
  }
  if (action == "order" || action == "slot" || action == "favorite") {
    splice(song, op, action);
    return;
  }
  if (action == "pattern") {
    keys(op, {"op", "pattern", "name", "rows", "copy"});
    auto id = op.at("pattern").get<std::string>();
    auto& patterns = song.at("patterns");
    require(patterns.is_array(), "patterns must be an array");
    json* p = nullptr;
    for (auto& pat : patterns)
      if (pat.at("id") == id) p = &pat;
    if (!p) {
      require(op.contains("copy") || op.contains("rows") || op.contains("name"),
              "unknown pattern: " + id + ". To create it, give its rows or a pattern to copy");
      require(patterns.size() < kMaxPatterns, "pattern limit reached");
      json fresh = {{"id", id}, {"notes", json::array()}, {"automation", json::array()}, {"clips", json::array()}};
      if (op.contains("copy")) {
        bool found = false;
        for (const auto& pat : patterns)
          if (pat.at("id") == op["copy"]) {
            fresh = pat;
            found = true;
            break;
          }
        require(found, "copy references an unknown pattern");
        fresh["id"] = id;
      }
      patterns.push_back(fresh);
      p = &patterns.back();
    } else
      require(!op.contains("copy"), "copy destination already exists");
    for (const char* k : {"name", "rows"})
      if (op.contains(k)) (*p)[k] = op[k];
    return;
  }
  json* dest = &song;
  if (op.contains("pattern")) {
    dest = nullptr;
    for (auto& p : song.at("patterns"))
      if (p.at("id") == op["pattern"]) dest = &p;
    require(dest, "unknown pattern: " + op["pattern"].dump());
  }
  if (action == "point") {
    editPoint(*dest, op);
    return;
  }
  if (action == "loop") {
    require(dest != &song || (op.contains("scope") && op.at("scope") == "song"), "Choose a pattern, or scope song");
    placeLoop(s, song, *dest, op);
    return;
  }
  if ((action == "clips" || action == "clip") && dest == &song) {
    require(op.contains("scope") && op.at("scope") == "song", "Choose pattern or scope song for audio clips");
    if (action == "clip") {
      auto fields = op;
      fields.erase("scope");
      editClip(s, song, song, fields);
    } else {
      keys(op, {"op", "scope", "items", "replace"});
      auto& list = song.at("clips");
      if (op.value("replace", false)) list = json::array();
      require(list.is_array() && op.at("items").is_array(), "items must be an array");
      for (const auto& item : op.at("items")) list.push_back(item);
    }
    return;
  }
  if (action == "lane") {
    keys(op, {"op", "pattern", "target", "enabled", "points", "remove"});
    auto& lanes = (*dest)["automation"];
    if (lanes.is_null()) lanes = json::array();
    require(lanes.is_array(), "automation must be an array");
    auto target = op.at("target").get<std::string>();
    auto it = std::find_if(lanes.begin(), lanes.end(), [&](const auto& l) { return l.at("target") == target; });
    if (it != lanes.end()) lanes.erase(it);
    if (!op.value("remove", false))
      lanes.push_back({{"target", target}, {"points", op.at("points")}, {"enabled", op.value("enabled", true)}});
    return;
  }
  require(dest != &song, action + " requires pattern");
  if (action == "note") {
    editNote(song, *dest, op);
  } else if (action == "cell") {
    editCell(song, *dest, op);
  } else if (action == "steps") {
    editSteps(song, *dest, op);
  } else if (action == "clip") {
    editClip(s, song, *dest, op);
  } else if (action == "notes" || action == "clips") {
    keys(op, {"op", "pattern", "items", "replace"});
    auto& items = (*dest)[action];
    if (items.is_null() || op.value("replace", false)) items = json::array();
    require(items.is_array() && op.at("items").is_array(), "items must be an array");
    for (const auto& item : op.at("items")) items.push_back(item);
  } else if (action == "erase" || action == "transform" || action == "copy") {
    editRegion(song, *dest, op, action);
  } else
    throw std::invalid_argument(
        "unknown operation: " + action +
        " (note, notes, cell, steps, pattern, order, sections, scenes, place_pattern, copy, transform, erase, clip, clips, "
        "loop, comp, point, lane, curve, groove, chart, parts, slot, favorite, idea, lead, tone, chord_pad, play_chords, "
        "read_chords, write_draft, insert_draft, cue)");
}
void mixOperation(Session& s, const json& entry) {
  const auto action = entry.at("action").get<std::string>();
  const auto name = entry.at("name").get<std::string>();
  if (action == "store") {
    keys(entry, {"action", "name", "from", "params", "replace"});
    auto mix = entry.contains("from") ? s.savedMix(entry.at("from").get<std::string>()) : captureMix(s, name);
    mix.name = name;
    if (entry.contains("params")) patchMix(mix, entry.at("params"));
    s.storeMix(std::move(mix), entry.value("replace", false));
  } else if (action == "rename") {
    keys(entry, {"action", "name", "to"});
    s.renameMix(name, entry.at("to").get<std::string>());
  } else if (action == "remove") {
    keys(entry, {"action", "name"});
    s.removeMix(name);
  } else if (action == "recall") {
    keys(entry, {"action", "name", "scope", "part", "amount", "allow_partial"});
    MixSelection range;
    if (entry.contains("scope")) range.scope = scopeIndex(entry.at("scope").get<std::string>());
    if (entry.contains("part")) {
      const auto& part = entry.at("part");
      int k = 0;
      while (k < static_cast<int>(MixPart::Count) && part != mixPartKey(static_cast<MixPart>(k))) ++k;
      require(k < static_cast<int>(MixPart::Count), "unknown mix part");
      range.part = static_cast<MixPart>(k);
    }
    if (entry.contains("amount")) {
      const auto& amount = entry.at("amount");
      require(amount.is_number() && amount >= 0 && amount <= 1, "mix amount must be 0..1");
      range.amount = amount.get<float>();
    }
    s.recallMix(name, range, entry.value("allow_partial", false));
  } else
    throw std::invalid_argument("unknown mix action: " + action);
}
}  // namespace

std::string padKeyName(const Session& s, int track, int key) {
  if (track < 0 || track >= s.trackCount() || s.track(track).engine != EngineType::Drum) return "";
  auto fits = [&](const std::string& name) {
    try {
      return !name.empty() && namedKey(s, track, name) == key;
    } catch (const std::invalid_argument&) {
      return false;
    }
  };
  for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
    const auto& file = s.track(track).pads[pad].sample;
    if (file.empty() || std::lround(s.param(engineParamRef(track, DrumEngine::param(pad, DrumEngine::kNote)))) != key) continue;
    const auto built = builtinDrum(file);
    const std::string piece(built ? kDrumPieces[built->piece].id : "");
    for (const auto& name : {piece, s.padName(track, pad)})
      if (fits(name)) return name;
  }
  return noteName(key);
}

namespace {
// A track may bring its effects and settings with it, and an effect its
// settings: {"track": 2, "sound": "reese", "params": {"fader": -4}, "inserts":
// [{"type": "drive", "params": {"mix": 0.4}}]}. They join the edit's own lists.
json gathered(json edit) {
  json inserts = json::array(), params = json::object();
  auto settings = [&](const json& from, const std::string& prefix) {
    require(from.is_object(), "params must be an object of names and values");
    for (const auto& [name, value] : from.items())
      require(params.emplace(prefix + name, value).second, prefix + name + " is set twice");
  };
  auto effect = [&](json entry) {
    if (entry.is_object() && entry.contains("params")) {
      settings(entry.at("params"), entry.at("scope").get<std::string>() + ".fx" + std::to_string(integer(entry, "slot", 1, kInsertSlots)) + ".");
      entry.erase("params");
    }
    inserts.push_back(std::move(entry));
  };
  if (edit.contains("tracks") && edit.at("tracks").is_array())
    for (auto& track : edit.at("tracks")) {
      if (!track.is_object() || (!track.contains("inserts") && !track.contains("params"))) continue;
      const auto scope = scopeKey(integer(track, "track", 1, kMaxTracks) - 1);
      if (track.contains("params")) settings(track.at("params"), scope + ".");
      if (track.contains("inserts")) {
        require(track.at("inserts").is_array(), scope + " inserts must be an array");
        int slot = 0;
        for (auto entry : track.at("inserts")) {
          require(entry.is_object() && !entry.contains("scope"), scope + " inserts are objects such as {\"type\": \"delay\"}");
          slot = entry.contains("slot") ? integer(entry, "slot", 1, kInsertSlots) : slot + 1;
          require(slot <= kInsertSlots, scope + " has room for " + std::to_string(kInsertSlots) + " inserts");
          entry["scope"] = scope;
          entry["slot"] = slot;
          effect(std::move(entry));
        }
      }
      track.erase("inserts");
      track.erase("params");
    }
  if (edit.contains("inserts") && edit.at("inserts").is_array()) {
    for (auto& entry : edit.at("inserts")) effect(std::move(entry));
    edit.erase("inserts");
  }
  if (!inserts.empty()) edit["inserts"] = std::move(inserts);
  if (!params.empty()) {
    if (edit.contains("params")) settings(edit.at("params"), "");
    edit["params"] = std::move(params);
  }
  return edit;
}
}  // namespace

void applyEdit(Session& s, const json& given) {
  const json edit = given.is_object() && (given.contains("tracks") || given.contains("inserts")) ? gathered(given) : given;
  keys(edit, {"label", "revision", "track_edits", "setup", "tracks", "inserts", "swap_inserts", "params", "routes", "cc", "song", "ops", "write_draft",
              "insert_draft", "mixes", "relink"});
  if (edit.contains("revision")) require(edit["revision"] == s.revision(), "revision conflict; read the project again");
  if (edit.contains("track_edits")) {
    const auto& list = edit.at("track_edits");
    require(list.is_array() && list.size() <= 64, "expected up to 64 track_edits");
    for (std::size_t i = 0; i < list.size(); ++i) {
      try {
        trackEdit(s, list[i]);
      } catch (const std::exception& e) {
        throw std::invalid_argument("track_edits[" + std::to_string(i) + "]: " + plain(e.what()));
      }
    }
  }
  if (edit.contains("setup")) s.applySetup(readSetup(edit.at("setup")));
  if (edit.contains("relink")) s.relinkMedia(readMediaLinks(edit.at("relink")));
  if (edit.contains("swap_inserts")) {
    const auto& swaps = edit.at("swap_inserts");
    require(swaps.is_array() && swaps.size() <= kScopeCount * kInsertSlots, "invalid swap_inserts list");
    for (const auto& item : swaps) {
      keys(item, {"scope", "a", "b"});
      const int scope = scopeIndex(item.at("scope").get<std::string>());
      const int a = integer(item, "a", 1, kInsertSlots) - 1;
      const int b = integer(item, "b", 1, kInsertSlots) - 1;
      require(a != b, "choose two different insert slots");
      require(!s.insertFixed(scope, a) && !s.insertFixed(scope, b), "return slot 1 is fixed");
      s.moveInsert(scope, a, b - a);
    }
  }
  auto each = [&](const char* key, std::size_t limit, auto perform) {
    if (!edit.contains(key)) return;
    const auto& list = edit.at(key);
    require(list.is_array(), std::string(key) + " must be an array");
    require(list.size() <= limit, std::string(key) + " has too many entries");
    // Report every entry that fails, not just the first. Nothing is written
    // when any does.
    std::string failures;
    int failed = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
      try {
        perform(list[i]);
      } catch (const std::exception& e) {
        if (++failed > 8) continue;
        const auto& item = list[i];
        const bool named = item.is_object() && item.contains("op") && item.at("op").is_string();
        failures += (failures.empty() ? "" : "\n") + std::string(key) + "[" + std::to_string(i) + "]" +
                    (named ? " " + item.at("op").get<std::string>() : "") + ": " + plain(e.what());
      }
    }
    if (failed > 8) failures += "\n… and " + std::to_string(failed - 8) + " more";
    if (failed) throw std::invalid_argument(failures);
  };
  // Device changes can disarm inherited automation. Build the song after
  // those changes so explicit replacement lanes in this batch take priority.
  std::map<int, std::string> labels;
  // Naming a track past the last one adds the tracks up to it.
  {
    int wanted = 0;
    if (edit.contains("tracks") && edit.at("tracks").is_array())
      for (const auto& entry : edit.at("tracks"))
        if (entry.is_object() && entry.contains("track") && entry.at("track").is_number_integer())
          wanted = std::max(wanted, static_cast<int>(std::min<int64_t>(kMaxTracks, entry.at("track").get<int64_t>())));
    if (edit.contains("song") && edit.at("song").is_object() && edit.at("song").contains("track_names") &&
        edit.at("song").at("track_names").is_array())
      wanted = std::max(wanted, static_cast<int>(std::min<std::size_t>(kMaxTracks, edit.at("song").at("track_names").size())));
    if (wanted > s.trackCount()) s.addTracks(wanted - s.trackCount());
  }
  each("tracks", kMaxTracks, [&](const json& entry) { configureTrack(s, labels, entry); });
  each("inserts", kScopeCount * kInsertSlots, [&](const json& entry) { insert(s, entry); });
  Work work(s.song());
  if (edit.contains("song")) {
    require(edit["song"].is_object(), "song must be an object");
    auto song = edit["song"];
    if (song.contains("patterns")) nameKeys(s, song["patterns"], -1);
    work.doc().update(song, true);
  }
  for (const auto& [i, label] : labels) work.doc().at("track_names").at(i) = label;
  each("ops", 16384, [&](const json& entry) { operation(s, work, entry); });
  each("routes", kMaxTracks * kModRoutes, [&](const json& entry) {
    keys(entry, {"track", "route", "target"});
    int tr = integer(entry, "track", 1, kMaxTracks) - 1;
    int route = integer(entry, "route", 1, kModRoutes) - 1;
    std::optional<ParamRef> target;
    if (!entry.at("target").is_null()) {
      target = resolve(s, entry.at("target").get<std::string>());
      require(target->scope == tr && s.modulatable(*target), "invalid modulation target");
    }
    s.setModTarget(tr, route, target);
  });
  each("cc", kMaxCcMappings, [&](const json& entry) { configureCc(s, entry); });
  if (edit.contains("params")) {
    const auto& params = edit["params"];
    require(params.is_object(), "params must be an object");
    // As above: say everything that's wrong at once.
    std::string failures;
    int failed = 0;
    for (const auto& [key, value] : params.items()) try {
        const auto ref = resolve(s, key);
        s.setParam(ref, settingOf(key, *s.paramInfo(ref), value));
      } catch (const std::invalid_argument& e) {
        if (++failed <= 8) failures += (failures.empty() ? "" : "\n") + std::string(e.what());
      }
    if (failed > 8) failures += "\n… and " + std::to_string(failed - 8) + " more";
    if (failed) throw std::invalid_argument(failures);
  }
  if (edit.contains("mixes")) {
    const auto& mixes = edit.at("mixes");
    require(mixes.is_array() && mixes.size() <= 64, "expected up to 64 mix actions");
    for (std::size_t i = 0; i < mixes.size(); ++i) {
      try {
        mixOperation(s, mixes[i]);
      } catch (const std::exception& ex) {
        throw std::invalid_argument("mixes[" + std::to_string(i) + "]: " + ex.what());
      }
    }
  }
  require(!edit.contains("insert_draft") || !edit.contains("write_draft"), "choose one draft destination");
  for (const char* key : {"insert_draft", "write_draft"})
    if (edit.contains(key)) {
      try {
        placeDraft(work, edit.at(key), key[0] == 'i');
      } catch (const std::exception& e) {
        throw std::invalid_argument(std::string(key) + ": " + plain(e.what()));
      }
    }
  auto next = work.song();
  std::string error;
  if (!s.setSong(std::move(next), edit.value("label", std::string("agent edit")), error)) throw std::invalid_argument(error);
}

json describeMixes(const Session& s, const std::string& name) {
  auto result = json::array();
  if (!name.empty()) s.savedMix(name);
  for (const auto& mix : s.mixes()) {
    if (!name.empty() && mix.name != name) continue;
    const auto diff = compareMix(s, mix);
    const int automated =
        static_cast<int>(std::count_if(diff.changes.begin(), diff.changes.end(), [](auto x) { return x.automated; }));
    json item = {
        {"name", mix.name}, {"changes", diff.changes.size()}, {"automated", automated}, {"skipped", diff.skipped}};
    if (!name.empty()) {
      auto changes = json::array();
      for (const auto& change : diff.changes) {
        changes.push_back({{"param", s.paramKey(change.ref)},
                           {"part", mixPartKey(mixPartFor(change.ref))},
                           {"current", change.before},
                           {"saved", change.after},
                           {"automated", change.automated}});
      }
      item["diff"] = std::move(changes);
    }
    result.push_back(std::move(item));
  }
  return result;
}

json describeSession(const Session& s) {
  const auto& song = s.song();
  auto t = s.timeline(song);
  auto warnings = t->warnings;
  if (!s.historyWarning().empty()) warnings.push_back(s.historyWarning());
  json tracks = json::array(), patterns = json::array(), chords = json::array();
  std::array<int, kMaxTracks> notes{};
  PlaybackKeys held;
  for (const auto& e : t->events) held.visit(*t, e);
  const auto& peak = held.peak;
  const auto& peakRow = held.peakRow;
  auto bank = inventory(song);
  for (std::size_t i = 0; i < song.patterns.size(); ++i) {
    const auto& p = song.patterns[i];
    auto active = json::array();
    for (int tr = 0; tr < s.trackCount(); ++tr)
      if (bank[i].tracks[tr].used()) active.push_back(tr + 1);
    patterns.push_back({{"id", p.id},
                        {"name", p.name},
                        {"rows", p.rows},
                        {"uses", bank[i].uses},
                        {"sections", bank[i].sections},
                        {"tracks", std::move(active)},
                        {"notes", p.notes.size()},
                        {"clips", p.clips.size()},
                        {"lanes", p.lanes.size()}});
    for (const auto& n : p.notes)
      if (n.note >= 0) ++notes[n.track];
  }
  auto groups = json::array();
  for (int g = 0; g < kGroupCount; ++g) {
    const auto scope = static_cast<uint16_t>(g + kFirstGroup);
    groups.push_back({{"scope", scopeKey(scope)},
                      {"name", song.groupNames[g]},
                      {"tracks", json::array()},
                      {"fader", s.param({scope, kFader})},
                      {"mute", s.param({scope, kMute}) > .5f},
                      {"solo", s.param({scope, kSolo}) > .5f}});
  }
  for (int i = 0; i < s.trackCount(); ++i) {
    const auto& tr = s.track(i);
    const auto route = static_cast<int>(s.param({static_cast<uint16_t>(i), kOutput}));
    if (route) groups[route - 1]["tracks"].push_back(i + 1);
    tracks.push_back({{"track", i + 1},
                      {"name", song.names[i]},
                      {"engine", engineKey(tr.engine)},
                      {"channel", tr.channel + 1},
                      {"output", scopeKey(route ? kFirstGroup + route - 1 : kMasterScope)},
                      {"notes", notes[i]}});
    auto& item = tracks.back();
    if (const auto frozen = s.freezeState(i); frozen != Session::Freeze::Off) item["frozen"] = frozen == Session::Freeze::On;
    for (const auto& sound : factorySounds())
      if (sameSound(s, i, sound)) {
        item["factory_sound"] = sound.id;
        break;
      }
    item["peak_keys"] = peak[i];
    if (peak[i]) item["peak_row"] = peakRow[i];
    const auto label = "track" + std::to_string(i + 1);
    const auto voices = polyphony(s, i);
    if (voices.current) {
      item["voices"] = voices.current;
      item["max_voices"] = voices.maximum;
      if (peak[i] > voices.current)
        warnings.push_back(label + " holds " + std::to_string(peak[i]) + " keys at row " + std::to_string(peakRow[i]) +
                           " with " + std::to_string(voices.current) + " voices configured");
    }
    if (notes[i] && tr.engine == EngineType::None) warnings.push_back(label + " has notes without an engine");
    if (notes[i] && tr.engine == EngineType::Fm && !tr.hasVoice) warnings.push_back(label + " has no FM patch");
    bool anySample = false;
    for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
      if (tr.engine == EngineType::Drum) {
        auto ref = [i, pad](int param) { return engineParamRef(i, DrumEngine::param(pad, param)); };
        const auto status = s.padStatus(i, pad);
        auto& pads = item["pads"];
        pads.push_back({{"pad", pad + 1},
                        {"name", s.padName(i, pad)},
                        {"note", static_cast<int>(std::lround(s.param(ref(DrumEngine::kNote))))},
                        {"target", s.paramKey(ref(DrumEngine::kNote))},
                        {"choke", static_cast<int>(std::lround(s.param(ref(DrumEngine::kChoke))))},
                        {"mode", s.param(ref(DrumEngine::kMode)) >= .5f ? "gate" : "one_shot"},
                        {"status", status == Session::PadStatus::Ready     ? "ready"
                                   : status == Session::PadStatus::Loading ? "loading"
                                   : status == Session::PadStatus::Failed  ? "failed"
                                                                           : "empty"}});
        if (auto key = builtinDrum(tr.pads[pad].sample)) pads.back()["drum"] = drumId(*key);
      }
      anySample |= s.padStatus(i, pad) == Session::PadStatus::Ready;
      if (s.padStatus(i, pad) == Session::PadStatus::Failed)
        warnings.push_back(label + " pad " + std::to_string(pad + 1) + ": " + s.padError(i, pad));
    }
    if (notes[i] && !anySample && (tr.engine == EngineType::Sampler || tr.engine == EngineType::Drum))
      warnings.push_back(label + " has no playable sample");
  }
  const auto tooFast = [&](const Clip& c, const std::string& where) {
    if (const auto speed = wrongClipSpeed(s, c)) {
      char text[32];
      std::snprintf(text, sizeof text, "%.2f", *speed);
      warnings.push_back("The clip " + std::filesystem::path(c.file).filename().string() + " at row " + json(c.row).dump() + " of " + where + " plays " + text +
                         " times as fast as it was recorded: beats has to count the part from its offset on. The loop operation with offset and seconds does that");
    }
  };
  for (const auto& c : song.clips) tooFast(c, "the song");
  for (const auto& p : song.patterns)
    for (const auto& c : p.clips) tooFast(c, "pattern " + p.id);
  int draftRow = 0;
  const auto context = voiceDraft(song.harmony);
  for (const auto& v : context) {
    const auto& shape = song.harmony.draft[chords.size()];
    chords.push_back({{"name", v.name},
                      {"degree", v.degree},
                      {"pitches", v.pitches},
                      {"intervals", chordIntervals(song.harmony, shape)},
                      {"play_mode", shape.play.mode},
                      {"octaves", shape.octaves},
                      {"peak_voices", playPolyphony(shape, static_cast<int>(v.pitches.size()))},
                      {"row", draftRow},
                      {"rows", shape.rows}});
    draftRow += shape.rows;
  }
  auto edge = [&](std::size_t from, std::size_t to) {
    const auto& a = context[from].pitches;
    const auto& b = context[to].pitches;
    const auto path = movement(a, b);
    auto links = json::array();
    for (auto link : path.links)
      links.push_back(
          {link.from < 0 ? json(nullptr) : json(a[link.from]), link.to < 0 ? json(nullptr) : json(b[link.to])});
    return json{{"from", from},
                {"to", to},
                {"common", path.common},
                {"travel", path.travel},
                {"largest", path.largest},
                {"links", std::move(links)}};
  };
  json leading = {{"transitions", json::array()}, {"return", nullptr}};
  for (std::size_t i = 1; i < context.size(); ++i) leading["transitions"].push_back(edge(i - 1, i));
  if (context.size() > 1) leading["return"] = edge(context.size() - 1, 0);
  auto assigned = json::array();
  auto triggers = json::array();
  std::span<const int> beforePad;
  if (song.harmony.smooth && !context.empty()) beforePad = context.back().pitches;
  for (const auto& p : padPage(song.harmony)) {
    triggers.push_back(p.trigger);
    if (p.chord) {
      const auto v = voiceChord(song.harmony, *p.chord, beforePad);
      assigned.push_back({{"pad", p.pad},
                          {"trigger", p.trigger},
                          {"label", p.label},
                          {"name", v.name},
                          {"pitches", v.pitches},
                          {"play_mode", p.chord->play.mode},
                          {"rows", p.chord->rows}});
    }
  }
  auto ideas = json::array();
  for (const auto& idea : song.harmony.ideas)
    ideas.push_back({{"name", idea.name}, {"key", idea.key}, {"scale", idea.scale}, {"slots", idea.draft.size()}});
  json cues = {{"total", song.cues.size()}, {"marker", 0}, {"open", 0}, {"done", 0}, {"inbox", 0}};
  for (const auto& cue : song.cues) {
    ++cues[cue.status].get_ref<json::number_integer_t&>();
    if (cue.row < 0) ++cues["inbox"].get_ref<json::number_integer_t&>();
  }
  return {{"project", s.name()},
          {"format", kProjectFormat},
          {"revision", s.revision()},
          {"ideas", std::move(ideas)},
          {"chord_pads",
           {{"triggers", std::move(triggers)}, {"thru", song.harmony.padThru}, {"assigned", std::move(assigned)}}},
          {"mixes", describeMixes(s)},
          {"path", s.paths().projectFile(s.name()).string()},
          {"recovery", s.hasRecovery(s.name())},
          {"bpm", song.bpm},
          {"note_chase", chaseName(song.chase)},
          {"midi_out", writeMidiRouting(song.midiOut, song.trackCount())},
          {"song_clips", song.clips.size()},
          {"rows", t->count()},
          {"frames", t->duration()},
          {"seconds", static_cast<double>(t->duration()) / kSampleRate},
          {"tracks", tracks},
          {"groups", std::move(groups)},
          {"patterns", patterns},
          {"order", writeSong(song)["order"]},
          {"draft", chords},
          {"voice_leading", std::move(leading)},
          {"cues", std::move(cues)},
          {"warnings", warnings}};
}

json catalog(const Session& s, const std::string& prefix) {
  json out = json::object();
  for (auto ref : controlCatalog(s)) {
    const auto* pi = s.paramInfo(ref);
    const auto key = s.paramKey(ref);
    if (!key.starts_with(prefix)) continue;
    auto field = parameterSpec(*pi);
    field["label"] = s.paramLabel(ref);
    field["value"] = s.param(ref);
    field["display"] = formatValue(*pi, s.param(ref));
    field["modulatable"] = s.modulatable(ref);
    out[key] = std::move(field);
  }
  return out;
}
json harmonyCatalog() {
  json out;
  for (const auto& s : scales())
    out["scales"].push_back({{"id", s.id}, {"label", s.label}, {"feel", s.feel}, {"steps", s.steps}});
  for (const auto& q : qualities())
    out["qualities"].push_back({{"id", q.id},
                                {"label", q.symbol},
                                {"feel", q.feel},
                                {"intervals", q.intervals},
                                {"stack", q.stack},
                                {"family", qualityFamily(q)}});
  out["voicings"] = voicings();
  out["play_modes"] = kPlayModes;
  out["step_picks"] = kPlayPicks;
  for (int i = 0; i <= 36; ++i) {
    const auto& tone = toneFor(i);
    out["tones"].push_back({{"offset", i}, {"interval", tone.label}, {"feel", tone.feel}});
  }
  return out;
}
}  // namespace ion
