#include "studio/effect_preset.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "project/document.h"
#include "project/session.h"

namespace ion {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;
using Bank = std::array<std::vector<EffectPreset>, kEffectTypes>;

void checkType(EffectType type) {
  if (type == EffectType::None || static_cast<int>(type) >= kEffectTypes)
    throw std::invalid_argument("choose an installed effect");
}
bool isPresetControl(const ParamInfo& p) {
  return std::string_view(p.key) != "key";
}
void valid(const ParamInfo& p, double value) {
  if (!std::isfinite(value) || value < p.min || value > p.max ||
      ((p.curve == Curve::Choice || p.curve == Curve::Toggle) && std::trunc(value) != value))
    throw std::invalid_argument(std::string("invalid effect preset control ") + p.key);
}
EffectPreset make(EffectType type, std::string id, std::string name, std::string description, const json& values) {
  EffectPreset preset{type, std::move(id), std::move(name), std::move(description), {}};
  if (!values.is_object()) throw std::invalid_argument("expected effect controls");
  std::size_t used = 0;
  for (const auto& p : effectParams(type)) {
    double value = p.def;
    if (isPresetControl(p) && values.contains(p.key)) {
      const auto& n = values.at(p.key);
      if (!n.is_number()) throw std::invalid_argument("expected a number");
      value = n.get<double>();
      valid(p, value);
      ++used;
    } else if (isPresetControl(p) && preset.id.empty())
      throw std::invalid_argument("missing effect control");
    preset.values.push_back(static_cast<float>(value));
  }
  if (used != values.size()) throw std::invalid_argument("unexpected effect control");
  return preset;
}
json controls(const EffectPreset& preset) {
  auto out = json::object();
  auto params = effectParams(preset.type);
  for (std::size_t i = 0; i < params.size(); ++i)
    if (isPresetControl(params[i])) out[params[i].key] = preset.values.at(i);
  return out;
}

Bank factory() {
  Bank bank;
  auto add = [&](EffectType type, const char* id, const char* label, const char* use, const json& overrides) {
    bank[static_cast<int>(type)].push_back(make(type, id, label, use, overrides));
  };
  for (int i = 1; i < kEffectTypes; ++i)
    add(static_cast<EffectType>(i), "default", "Default", "Reset settings and keep your routing", json::object());

  using enum EffectType;
  add(Compressor, "gentle_glue", "Gentle glue", "Settle a bus without flattening attacks",
      {{"threshold", -13}, {"ratio", 1.5}, {"attack", 30}, {"release", 220}, {"knee", 9}});
  add(Compressor, "peak_guard", "Peak guard", "Fast control for uneven peaks",
      {{"threshold", -10}, {"ratio", 6}, {"attack", .7}, {"release", 65}, {"knee", 3}});
  add(Compressor, "parallel", "Parallel body", "Mix compressed detail under the dry sound",
      {{"threshold", -28}, {"ratio", 8}, {"attack", 4}, {"release", 95}, {"knee", 8}, {"makeup", 4}, {"mix", .28}});

  add(Chorus, "soft_width", "Soft width", "Slow, shallow stereo movement",
      {{"rate", .17}, {"depth", .26}, {"mix", .23}, {"width", .92}});
  add(Chorus, "double", "Close double", "Tight doubling with a narrow image",
      {{"rate", .58}, {"depth", .14}, {"mix", .38}, {"width", .34}});
  add(Chorus, "drift", "Wide drift", "Deeper motion over a steady dry center",
      {{"rate", .31}, {"depth", .76}, {"mix", .34}, {"width", 1}});

  add(Delay, "slap", "Short slap", "One close, dark reflection",
      {{"sync", 0}, {"time", 94}, {"feedback", .06}, {"highcut", 4600}, {"lowcut", 180}, {"mix", .16}});
  add(Delay, "tape", "Dark repeats", "Trim the ends of each repeat",
      {{"division", 5}, {"feedback", .42}, {"highcut", 3300}, {"lowcut", 240}, {"width", .72}, {"mix", .19}});
  add(Delay, "bounce", "Stereo bounce", "Alternating echoes with a clear center",
      {{"division", 6}, {"feedback", .36}, {"highcut", 6500}, {"lowcut", 300}, {"pingpong", 1}, {"mix", .21}});

  add(Reverb, "small_room", "Small room", "Short early reflections for definition",
      {{"type", 2}, {"size", .22}, {"decay", 490}, {"predelay", 5}, {"lowcut", 180}, {"mod", .05}, {"mix", .14}});
  add(Reverb, "clean_plate", "Clean plate", "Bright tail set back from the attack",
      {{"type", 0}, {"size", .54}, {"decay", 1550}, {"predelay", 32}, {"damping", .28}, {"lowcut", 270}, {"mix", .18}});
  add(Reverb, "deep_hall", "Deep hall", "Wide, filtered and slowly decaying",
      {{"type", 1},
       {"size", .88},
       {"decay", 4750},
       {"predelay", 44},
       {"damping", .6},
       {"highcut", 6200},
       {"lowcut", 330},
       {"mod", .32},
       {"width", 1},
       {"mix", .17}});

  add(Drive, "touch", "Soft edge", "Subtle asymmetric saturation",
      {{"drive", 5}, {"bias", .08}, {"tone", 13500}, {"level", -4.5}, {"mix", .54}});
  add(Drive, "clip", "Clip peaks", "Hard clip in parallel at reduced level",
      {{"drive", 11}, {"shape", 1}, {"tone", 9400}, {"level", -9}, {"mix", .4}});
  add(Drive, "fold", "Fold texture", "Blend a small amount of wavefolding",
      {{"drive", 18}, {"shape", 2}, {"tone", 5200}, {"level", -14}, {"mix", .17}});

  add(DynamicEq, "de_ess", "De-ess", "Tame sharp highs only when they jump out",
      {{"shape", 2},
       {"frequency", 6200},
       {"q", .71},
       {"threshold", -30},
       {"range", -6},
       {"ratio", 4},
       {"attack", .5},
       {"release", 75},
       {"knee", 4}});
  add(DynamicEq, "harshness", "Ease harshness", "Control a narrow upper-mid peak",
      {{"frequency", 3100}, {"q", 2.4}, {"threshold", -26}, {"range", -4}, {"attack", 1.8}, {"release", 115}});
  add(DynamicEq, "low_bloom", "Low bloom", "Tighten lingering low-mid energy",
      {{"frequency", 235},
       {"q", 1.25},
       {"threshold", -26},
       {"range", -4.5},
       {"attack", 18},
       {"release", 200},
       {"detector", 1}});
  add(DynamicEq, "bass_space", "Bass space", "Try a different track as a low-end key",
      {{"shape", 1},
       {"frequency", 145},
       {"q", .71},
       {"threshold", -22},
       {"range", -5},
       {"ratio", 5},
       {"attack", 2},
       {"release", 120}});
  add(DynamicEq, "side_glare", "Side glare", "Soften hard edges outside the center",
      {{"shape", 2},
       {"frequency", 4600},
       {"q", .71},
       {"target", 2},
       {"threshold", -34},
       {"range", -3},
       {"attack", 2},
       {"release", 120}});
  add(DynamicEq, "presence", "Lift presence", "Bring forward an active midrange",
      {{"frequency", 1700},
       {"q", .85},
       {"threshold", -29},
       {"range", 2},
       {"ratio", 1.6},
       {"attack", 12},
       {"release", 140},
       {"detector", 1}});
  add(DynamicEq, "wide_key", "Wide key", "Duck the whole strip on a focused key",
      {{"shape", 3},
       {"frequency", 2100},
       {"q", .8},
       {"threshold", -26},
       {"range", -3},
       {"attack", 5},
       {"release", 180}});

  add(Multiband, "bus_balance", "Bus balance", "Small corrections with slower RMS response",
      {{"low_cut", 125},
       {"high_cut", 3600},
       {"low_threshold", -25},
       {"mid_threshold", -23},
       {"high_threshold", -29},
       {"low_ratio", 1.5},
       {"mid_ratio", 1.3},
       {"high_ratio", 1.4},
       {"range", 2},
       {"attack", 28},
       {"release", 230},
       {"detector", 1}});
  add(Multiband, "tight_lows", "Tight lows", "Control the low band, leave the rest free",
      {{"low_cut", 145},
       {"low_threshold", -21},
       {"low_ratio", 3},
       {"mid_ratio", 1},
       {"high_ratio", 1},
       {"range", 5},
       {"attack", 21},
       {"release", 175}});
  add(Multiband, "tame_highs", "Tame highs", "Catch bright spikes with a fast high band",
      {{"high_cut", 5200},
       {"high_threshold", -27},
       {"high_ratio", 3.5},
       {"mid_ratio", 1},
       {"low_ratio", 1},
       {"range", 4},
       {"attack", 1},
       {"release", 80}});

  add(Transient, "punch", "More punch", "Lift attacks and shorten the body",
      {{"attack", 4}, {"sustain", -2}, {"time", 17}, {"recovery", 115}, {"output", -2}});
  add(Transient, "round", "Round attacks", "Soften abrupt leading edges",
      {{"attack", -5}, {"sustain", .5}, {"time", 12}, {"recovery", 110}});
  add(Transient, "tail", "Bring up tails", "Reveal quieter detail after each attack",
      {{"attack", -1}, {"sustain", 3}, {"time", 29}, {"recovery", 250}, {"floor", -48}, {"output", -2}});
  add(Transient, "room", "Reduce room", "Shorten sustain without losing the hit",
      {{"attack", .5}, {"sustain", -7}, {"time", 24}, {"recovery", 165}, {"floor", -60}, {"low_cut", 95}});
  return bank;
}

fs::path folder(const Paths& paths, EffectType type) {
  checkType(type);
  return paths.presetsDir / "effects" / effectKey(type);
}
EffectPreset read(const fs::path& file, EffectType type) {
  const auto name = file.stem().string();
  if (!validProjectName(name)) throw std::invalid_argument("invalid preset name");
  std::ifstream stream(file, std::ios::binary);
  std::array<char, 16384> buffer{};
  if (!stream || stream.read(buffer.data(), buffer.size()) || !stream.eof())
    throw std::invalid_argument("effect preset unreadable or too large");
  const auto doc = parseDocument(std::string_view(buffer.data(), static_cast<std::size_t>(stream.gcount())));
  if (!doc.is_object() || doc.size() != 3 || !doc.at("ion_effect").is_number_integer() || doc.at("ion_effect") != 1 ||
      doc.at("type") != effectKey(type))
    throw std::invalid_argument("incompatible effect preset");
  return make(type, "", name, "Your saved settings", doc.at("params"));
}

template <typename Fn>
void visit(const Session& s, int scope, int slot, const EffectPreset& preset, float amount, Fn fn) {
  checkType(preset.type);
  if (s.insert(scope, slot) != preset.type) throw std::invalid_argument("the selected insert changed");
  if (!std::isfinite(amount) || amount < 0 || amount > 1) throw std::invalid_argument("expected an amount from 0 to 1");
  const auto params = effectParams(preset.type);
  if (params.size() != preset.values.size()) throw std::invalid_argument("incorrect effect control count");
  for (std::size_t i = 0; i < params.size(); ++i) {
    const auto& p = params[i];
    if (!isPresetControl(p) || (s.insertFixed(scope, slot) && std::string_view(p.key) == "mix")) continue;
    valid(p, preset.values[i]);
    fn(insertParamRef(scope, slot, static_cast<int>(i)), p, preset.values[i]);
  }
}
}  // namespace

std::span<const EffectPreset> factoryEffects(EffectType type) {
  checkType(type);
  static const auto all = factory();
  return all[static_cast<int>(type)];
}
const EffectPreset& factoryEffect(EffectType type, std::string_view id) {
  for (const auto& p : factoryEffects(type))
    if (p.id == id) return p;
  throw std::invalid_argument("unknown factory preset for " + std::string(effectKey(type)) + ": " + std::string(id));
}
json effectCatalog(EffectType type) {
  auto out = json::object();
  for (const auto& preset : factoryEffects(type))
    out[preset.id] = {{"name", preset.name}, {"description", preset.description}, {"params", controls(preset)}};
  return out;
}

std::vector<EffectPreset> localEffects(const Paths& paths, EffectType type, int& skipped) {
  std::vector<EffectPreset> out;
  skipped = 0;
  std::error_code ec;
  const auto dir = folder(paths, type);
  fs::directory_iterator it(dir, ec);
  if (ec == std::errc::no_such_file_or_directory) return out;
  for (; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
    if (it->path().extension() != ".json") continue;
    std::error_code fileError;
    if (!fs::is_regular_file(it->symlink_status(fileError)) || fileError) {
      ++skipped;
      continue;
    }
    try {
      out.push_back(read(it->path(), type));
    } catch (const std::exception&) {
      ++skipped;
    }
  }
  if (ec) throw fs::filesystem_error("cannot list effect presets", dir, ec);
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
  return out;
}

void saveEffectPreset(const Session& s, int scope, int slot, const std::string& name) {
  if (!validProjectName(name)) throw std::invalid_argument("Choose 1–64 letters, numbers, spaces, dots, - or _");
  const auto type = s.insert(scope, slot);
  const auto path = folder(s.paths(), type) / (name + ".json");
  const auto params = effectParams(type);
  auto values = json::object();
  for (std::size_t i = 0; i < params.size(); ++i) {
    const auto& p = params[i];
    if (!isPresetControl(p)) continue;
    // The source return is wet-only. Use the processor's default on inserts.
    const float value = s.insertFixed(scope, slot) && std::string_view(p.key) == "mix"
                            ? p.def
                            : s.param(insertParamRef(scope, slot, static_cast<int>(i)));
    valid(p, value);
    values[p.key] = value;
  }
  json doc = {{"ion_effect", 1}, {"type", effectKey(type)}, {"params", std::move(values)}};
  std::string error;
  if (!writeNewFileAtomic(path, doc.dump(2) + "\n", error)) throw std::runtime_error(error);
}

std::vector<MixDifference> effectDifferences(const Session& s, int scope, int slot, const EffectPreset& preset,
                                             float amount) {
  std::set<std::string_view> automated;
  auto scan = [&](const auto& lanes) {
    for (const auto& lane : lanes)
      if (lane.enabled && !lane.points.empty()) automated.insert(lane.target);
  };
  scan(s.song().lanes);
  for (const auto& p : s.song().patterns) scan(p.lanes);
  std::vector<MixDifference> changes;
  visit(s, scope, slot, preset, amount, [&](ParamRef ref, const ParamInfo& p, float target) {
    const float from = s.param(ref), to = mixValue(p, from, target, amount);
    if (to != from) changes.push_back({ref, from, to, !automated.empty() && automated.contains(paramKey(ref, p))});
  });
  return changes;
}

void Session::previewEffectPreset(int scope, int slot, const EffectPreset& preset, float amount) {
  auto preview = std::make_unique<MixPreview>();
  for (auto& strip : preview->targets) strip.fill(std::numeric_limits<float>::quiet_NaN());
  preview->amount = amount;
  visit(*this, scope, slot, preset, amount,
        [&](ParamRef ref, const ParamInfo&, float target) { preview->targets[ref.scope][ref.index] = target; });
  startMixPreview(std::move(preview));
}
void Session::recallEffectPreset(int scope, int slot, const EffectPreset& preset, float amount) {
  const auto changes = effectDifferences(*this, scope, slot, preset, amount);
  if (!changes.empty()) {
    editLabel(std::string(effectLabel(preset.type)) + " · " + preset.name);
    for (const auto& change : changes) setParam(change.ref, change.after);
  }
  stopMixPreview();
}
}  // namespace ion
