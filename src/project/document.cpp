#include "project/document.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "project/session.h"

namespace ion {
using nlohmann::json;

json parseDocument(std::string_view text) {
  std::vector<std::set<std::string>> keys;
  auto inspect = [&](int depth, json::parse_event_t what, json& value) {
    if (depth > 48) throw std::invalid_argument("JSON nesting exceeds 48 levels");
    if (what == json::parse_event_t::object_start) keys.emplace_back();
    if (what == json::parse_event_t::object_end) keys.pop_back();
    if (what == json::parse_event_t::key && !keys.back().insert(value.get<std::string>()).second)
      throw std::invalid_argument("duplicate JSON key: " + value.dump());
    return true;
  };
  return json::parse(text, inspect);
}

namespace {
using Names = std::initializer_list<std::string_view>;
void require(bool ok, const std::string& why) {
  if (!ok) throw std::invalid_argument(why);
}

// Formats 1–10 retain Ion's tolerance of extra fields and clamped values.
// Their types and indices still need checking before e.g. subtracting 1.
class Object {
 public:
  Object(const json& value, std::string location, bool strict)
      : data(value), path(std::move(location)), current(strict) {
    require(data.is_object(), path + " must be an object");
  }
  void allow(Names list) const {
    if (!current) return;
    for (auto it = data.begin(); it != data.end(); ++it)
      require(std::find(list.begin(), list.end(), it.key()) != list.end(), "unknown field " + key(it.key()));
  }
  int number(const char* name, int lo, int hi, bool required = false) const {
    if (!data.contains(name) && !required) return lo;
    require(data.contains(name), "missing " + key(name));
    const auto& v = data.at(name);
    require(v.is_number_integer() && v.get<double>() >= lo && v.get<double>() <= hi,
            key(name) + " must be an integer in " + std::to_string(lo) + ".." + std::to_string(hi));
    return v.get<int>();
  }
  std::string text(const char* name, Names list = {}) const {
    if (!data.contains(name)) return {};
    const auto& v = data.at(name);
    require(v.is_string(), key(name) + " must be a string");
    const auto& s = v.get_ref<const std::string&>();
    require(s.find('\0') == std::string::npos && s.size() <= 8192, key(name) + " is invalid or too long");
    if (current && list.size())
      require(std::find(list.begin(), list.end(), s) != list.end(), key(name) + " has an unknown value");
    return s;
  }
  void flag(const char* name) const {
    if (data.contains(name)) require(data.at(name).is_boolean(), key(name) + " must be a boolean");
  }
  void unit(const char* name) const {
    if (!data.contains(name)) return;
    const auto& v = data.at(name);
    require(v.is_number() && v >= 0 && v <= 1, key(name) + " must be in 0..1");
  }
  Object child(const std::string& name) const { return Object(data.at(name), key(name), current); }
  template <class F>
  void array(const char* name, std::size_t max, F fn) const {
    if (!data.contains(name)) return;
    const auto& values = data.at(name);
    require(values.is_array() && values.size() <= max,
            key(name) + " must be an array with at most " + std::to_string(max) + " entries");
    std::size_t i = 0;
    for (const auto& value : values) fn(Object(value, key(name) + "[" + std::to_string(i++) + "]", current));
  }
  template <class F>
  void indexed(const char* name, int count, const char* index, F fn) const {
    std::set<int> seen;
    array(name, static_cast<std::size_t>(count), [&](const Object& item) {
      int n = item.number(index, 1, count, true);
      require(seen.insert(n).second, "duplicate " + item.key(index));
      fn(item);
    });
  }
  void voice() const {
    if (!data.contains("voice")) return;
    const auto hex = text("voice");
    if (current)
      require(hex.size() == 2 * syx::kVoiceSize && hex.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos,
              key("voice") + " must be a complete DX7 voice in hexadecimal");
  }
  void parameters(const char* name, std::span<const ParamInfo> table) const {
    if (!data.contains(name)) return;
    const auto values = child(name);
    for (auto it = values.data.begin(); it != values.data.end(); ++it) {
      const auto param =
          std::find_if(table.begin(), table.end(), [&](const ParamInfo& info) { return it.key() == info.key; });
      if (!current && param == table.end()) continue;
      require(param != table.end(), "unknown parameter " + values.key(it.key()));
      require(it->is_number(), values.key(it.key()) + " must be a number");
      const auto value = it->get<float>();
      require(std::isfinite(value) && (!current || clampValue(*param, value) == value),
              values.key(it.key()) + " outside range or invalid choice");
    }
  }
  std::string key(const std::string& name) const { return path + "." + name; }
  const json& data;
  std::string path;
  bool current;
};

void strip(const Object& obj, bool trackStrip = false) {
  if (!trackStrip && obj.data.contains("mixer"))
    require(!obj.data.at("mixer").contains("output"), "only tracks can route to a group");
  obj.parameters("mixer", mixerParams());
  obj.indexed("inserts", kInsertSlots, "slot", [](const Object& item) {
    item.allow({"type", "slot", "on", "params"});
    auto key = item.text("type");
    auto type = effectFromKey(key.c_str());
    require(!item.current || key == effectKey(type), "unknown effect in " + item.path);
    item.flag("on");
    item.parameters("params", effectParams(type));
  });
}

void track(const Object& obj) {
  const auto engine = obj.text("engine");
  const auto type = engineFromKey(engine.c_str());
  require(!obj.current || engine.empty() || engine == engineKey(type), "unknown engine in " + obj.path);
  obj.allow({"track", "channel", "engine", "mixer", "inserts", "mod", "frozen", engine});
  obj.number("channel", 0, 16);
  if (obj.data.contains("frozen")) {
    const auto frozen = obj.child("frozen");
    frozen.allow({"file", "key"});
    frozen.text("file");
    frozen.text("key");
  }
  strip(obj, true);
  if (obj.data.contains("mod")) {
    auto mod = obj.child("mod");
    mod.allow({"params", "routes"});
    mod.parameters("params", modParams());
    mod.indexed("routes", kModRoutes, "route", [](const Object& route) {
      route.allow({"route", "target"});
      route.text("target");
    });
  }
  if (type == EngineType::None || !obj.data.contains(engine)) return;
  const auto instrument = obj.child(engine);
  instrument.allow({"name", "params", "source", "voice", "kit", "pads", "patches", "sample", "zones"});
  instrument.parameters("params", engineParams(type));
  for (const auto* label : {"name", "source", "kit", "sample"}) instrument.text(label);
  instrument.voice();
  instrument.indexed("pads", DrumEngine::kPads, "pad", [](const Object& pad) {
    pad.allow({"pad", "sample"});
    pad.text("sample");
  });
  instrument.array("zones", DrumEngine::kPads, [](const Object& zone) {
    zone.allow({"root", "sample"});
    zone.text("sample");
  });
  instrument.array("patches", Session::kMaxPlaitsPatches, [](const Object& patch) {
    patch.allow({"voice", "name"});
    patch.voice();
    patch.text("name");
  });
}
}  // namespace

void validateProjectFields(const json& root) {
  const Object doc(root, "project", root.at("format") == kProjectFormat);
  doc.allow({"format", "song", "saved_by", "saved_at", "tracks", "master", "returns", "groups", "cc", "programs", "rec",
             "mixes"});
  doc.indexed("tracks", kMaxTracks, "track", track);
  if (root.contains("master")) {
    const auto master = doc.child("master");
    master.allow({"mixer", "inserts"});
    strip(master);
  }
  if (root.contains("groups")) {
    const auto groups = doc.child("groups");
    groups.allow({"group1", "group2", "group3", "group4"});
    for (int i = kFirstGroup; i < kScopeCount; ++i) {
      auto key = scopeKey(i);
      if (!groups.data.contains(key)) continue;
      auto group = groups.child(key);
      group.allow({"mixer", "inserts"});
      strip(group);
    }
  }
  if (root.contains("returns")) {
    const auto returns = doc.child("returns");
    returns.allow({"delay", "reverb"});
    for (auto* name : {"delay", "reverb"})
      if (returns.data.contains(name)) {
        const auto ret = returns.child(name);
        ret.allow({"mixer", "inserts"});
        strip(ret);
      }
  }
  doc.array("cc", kMaxCcMappings, [](const Object& item) {
    item.allow({"channel", "cc", "target", "lo", "hi"});
    item.number("cc", 0, 127);
    if (item.data.contains("channel") && item.data["channel"] != "any") item.number("channel", 1, 16);
    item.text("target");
    item.unit("lo");
    item.unit("hi");
  });
  doc.array("programs", kMaxPrograms, [](const Object& item) {
    item.allow({"name", "source", "voice"});
    item.voice();
    item.text("source");
  });
  if (root.contains("rec")) {
    const auto rec = doc.child("rec");
    rec.allow({"source", "tracks", "tap", "bars", "start", "send_to", "track", "first_pad", "slice", "slices",
               "mute_sources"});
    rec.text("source", {"input", "tracks", "master"});
    rec.text("tap", {"pre", "post"});
    rec.text("start", {"next bar", "now"});
    rec.text("send_to", {"drum", "sampler", "library", "clip", "song clip"});
    rec.text("slice", {"equal", "transients", "chords"});
    rec.number("track", 1, kMaxTracks);
    rec.number("first_pad", 1, DrumEngine::kPads);
    int bars = rec.number("bars", 0, 16);
    int slices = rec.number("slices", 4, 16);
    require(!rec.current || (bars & (bars - 1)) == 0, "unsupported recording length");
    require(!rec.current || slices == 4 || slices == 8 || slices == 16, "unsupported slice count");
    rec.flag("mute_sources");
    if (rec.data.contains("tracks")) {
      require(rec.data.at("tracks").is_array(), "rec.tracks must be a list");
      for (const auto& tr : rec.data.at("tracks"))
        require(tr.is_number_integer() && tr >= 1 && tr <= kMaxTracks, "invalid recording track");
    }
  }
}
}  // namespace ion
