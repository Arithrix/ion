#include "studio/setup.h"

#include <algorithm>
#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

#include "project/session.h"
#include "studio/kits.h"
#include "studio/sounds.h"

namespace ion {
namespace {
using nlohmann::json;
constexpr std::array<StudioSetup, 6> setups{{
    {"loft",
     "Loft",
     "Soft electric keys, round bass and live drums",
     {"felt_tines", "round_bass", "room", "quiet_choir", "brass_pin", "thumb", "rosewood", "mist"}},
    {"tape",
     "Tape",
     "Reedy keys, finger bass and dark cymbals",
     {"reed_room", "knuckle", "dust", "soft_reed", "vowel", "cedar", "dark_gong", "rain"}},
    {"prism",
     "Prism",
     "Glass keys, low slide and bright percussion",
     {"night_glass", "sub_slide", "glass", "drift_ice", "phase_ribbon", "crystal_pick", "prism", "mouth"}},
    {"pulse",
     "Pulse",
     "Short keys, square bass and deep subs",
     {"saw_felt", "rubber", "sub", "cloud_fold", "filament", "short_fold", "porcelain", "terrain"}},
    {"pixel",
     "Pixel",
     "Pulse keys, hard drums and grainy plucks",
     {"paper_pulse", "sub_pulse", "wire", "amber_halo", "penny_pipe", "pixel", "hour", "woven_wire"}},
    {"organ",
     "Organ",
     "Drawbars, acid bass and close hats",
     {"pure_bars", "acid_tip", "arc", "air_organ", "wire", "bridge", "silver", "high_water"}},
}};
constexpr std::array<SetupRole, kSetupRoles> roles{{
    {"Keys", 60, -6, 0, -96, -18},
    {"Bass", 36, -5, 0, -96, -96},
    {"Drums", 36, -6, 0, -96, -24},
    {"Pad", 60, -10, -.12f, -96, -14},
    {"Lead", 60, -8, 0, -19, -20},
    {"Pluck", 60, -8, .18f, -22, -17},
    {"Bells", 60, -9, -.22f, -17, -16},
    {"Texture", 60, -12, .1f, -24, -13},
}};
void valid(bool ok, const std::string& reason) {
  if (!ok) throw std::invalid_argument(reason);
}
template <class Emit>
void visitBalance(const Session& session, int track, const SetupSelection& selection, Emit emit) {
  if (!selection.balance) return;
  const auto& role = setupRole(track);
  auto set = [&](MixerParam param, float value) {
    ParamRef ref{static_cast<uint16_t>(track), param};
    float def = mixerParam(param).def;
    // Never change a manually set value, including a fader at silence.
    if (value == def || session.param(ref) != def) return;
    emit(ref, value);
  };
  set(kFader, role.level);
  set(kPan, role.pan);
  set(kSendA, role.delay);
  set(kSendB, role.reverb);
}
int readIndex(const json& id) {
  valid(id.is_string(), "Expected a setup ID from setups");
  return setupIndex(id.get<std::string>());
}
}  // namespace

std::span<const StudioSetup> studioSetups() {
  return setups;
}
int setupIndex(std::string_view id) {
  for (std::size_t i = 0; i < setups.size(); ++i)
    if (setups[i].id == id) return static_cast<int>(i);
  throw std::invalid_argument("Unknown studio setup · see setups");
}
const SetupRole& setupRole(int track) {
  return roles.at(track);
}
const SynthSound* setupSound(int index, int track) {
  const auto& item = setups.at(index);
  if (track == kSetupDrums) return nullptr;
  auto key = item.source.at(track);
  for (const auto& sound : factorySounds())
    if (sound.id == key) return &sound;
  throw std::logic_error("Missing setup sound " + std::string(key));
}
int setupKit(int index) {
  return kitIndex(setups.at(index).source[kSetupDrums]);
}
std::array<Occupied, kMaxTracks> setupOccupancy(const Session& s) {
  std::array<Occupied, kMaxTracks> result{};
  auto audio = [&](const auto& clips) {
    for (const auto& clip : clips) result.at(clip.track) = Occupied::Audio;
  };
  auto& song = s.song();
  audio(song.clips);
  for (const auto& pattern : song.patterns) audio(pattern.clips);
  for (int t = 0; t < s.trackCount(); ++t) {
    if (song.midiOut.tracks[t].channel) result[t] = Occupied::Output;
    if (s.track(t).engine != EngineType::None) result[t] = Occupied::Instrument;
  }
  return result;
}

SetupSelection readSetup(const json& obj) {
  SetupSelection result;
  if (obj.is_string()) {
    result.base = readIndex(obj);
    return result;
  }
  valid(obj.is_object() && obj.contains("id"), "Expected a setup ID or object with id");
  for (auto it = obj.begin(); it != obj.end(); ++it)
    valid(it.key() == "id" || it.key() == "tracks" || it.key() == "balance" || it.key() == "variants",
          "Unknown setup field: " + it.key());
  result.base = readIndex(obj.at("id"));
  if (obj.contains("balance")) {
    valid(obj["balance"].is_boolean(), "setup balance must be true or false");
    result.balance = obj["balance"].get<bool>();
  }
  if (obj.contains("tracks")) {
    const auto& tracks = obj["tracks"];
    valid(tracks.is_array() && !tracks.empty() && tracks.size() <= kSetupRoles, "Choose 1–8 setup tracks");
    auto& mask = result.tracks.emplace();
    for (const auto& n : tracks) {
      valid(n.is_number_integer() && n >= 1 && n <= kSetupRoles, "Expected track 1–8");
      int t = n.get<int>() - 1;
      valid(!mask[t], "Duplicate setup track");
      mask.set(t);
    }
  }
  if (obj.contains("variants")) {
    const auto& v = obj["variants"];
    valid(v.is_object(), "Expected variants object with track numbers as keys");
    for (auto it = v.begin(); it != v.end(); ++it) {
      const auto& k = it.key();
      valid(k.size() == 1 && k[0] >= '1' && k[0] < '1' + kSetupRoles, "Expected track 1–8 for setup variant");
      int t = k[0] - '1';
      valid(!result.tracks || (*result.tracks)[t], "Choose a variant on a selected setup track");
      result.variants[t] = readIndex(it.value());
    }
  }
  return result;
}

void Session::previewSetupBalance(int track, const SetupSelection& selection) {
  valid(track >= 0 && track < kSetupRoles && track < trackCount() && setupOccupancy(*this)[track] == Occupied::Free, "Choose a vacant track");
  if (!selection.balance) {
    stopMixPreview();
    return;
  }
  auto preview = std::make_unique<MixPreview>();
  for (auto& strip : preview->targets) strip.fill(std::numeric_limits<float>::quiet_NaN());
  visitBalance(*this, track, selection,
               [&](ParamRef ref, float value) { preview->targets[ref.scope][ref.index] = value; });
  startMixPreview(std::move(preview));
}

int Session::applySetup(const SetupSelection& selection) {
  const auto& setup = setups.at(selection.base);
  auto availability = setupOccupancy(*this);
  std::bitset<kSetupRoles> use;
  std::array<const SynthSound*, kMaxTracks> sounds{};
  int kit = 0;
  Song labeled = song();
  // Resolve the entire selection and all IDs before touching the project.
  const int roomy = std::min(kSetupRoles, trackCount());
  for (int t = 0; t < roomy; ++t) {
    if (selection.tracks && !(*selection.tracks)[t]) continue;
    if (availability[t] != Occupied::Free) {
      valid(!selection.tracks && !selection.variants[t],
            "Track " + std::to_string(t + 1) + " already has an instrument, audio clip or MIDI output");
      continue;
    }
    use.set(t);
    if (labeled.names[t].empty()) labeled.names[t] = roles[t].name;
    sounds[t] = setupSound(selection.source(t), t);
    if (sounds[t])
      sounds[t]->check();
    else
      kit = setupKit(selection.source(t));
  }
  valid(use.any(), "No vacant setup tracks selected");
  std::string error;
  const auto label = "Studio setup · " + std::string(setup.name);
  if (!setSong(std::move(labeled), label, error)) throw std::invalid_argument(error);
  editLabel(label);
  for (int t = 0; t < roomy; ++t)
    if (use[t]) {
      if (sounds[t])
        applySound(t, *sounds[t]);
      else
        applyKit(t, {kit});
      visitBalance(*this, t, selection, [this](ParamRef ref, float target) { setIfDifferent(ref, target); });
    }
  return static_cast<int>(use.count());
}

json setupCatalog(std::string_view id) {
  int selected = id.empty() ? -1 : setupIndex(id);
  auto list = json::array();
  for (int i = 0; i < static_cast<int>(setups.size()); ++i) {
    if (selected != -1 && selected != i) continue;
    const auto& setup = setups[i];
    json item = {
        {"id", setup.id}, {"name", setup.name}, {"description", setup.description}, {"edit", {{"setup", setup.id}}}};
    auto parts = json::array();
    for (int t = 0; t < kSetupRoles; ++t) {
      const auto& role = roles[t];
      const auto* sound = setupSound(i, t);
      json part = {{"track", t + 1}, {"role", role.name}, {sound ? "sound" : "kit", setup.source[t]}};
      if (selected != -1) {
        part["engine"] = sound ? engineKey(sound->engine) : "drum";
        part["name"] = sound ? sound->name : std::string(kDrumKits[setupKit(i)].name);
        if (sound) part["voices"] = sound->voices();
        part["balance"] = {{"fader", role.level}, {"pan", role.pan}, {"send.a", role.delay}, {"send.b", role.reverb}};
      }
      parts.push_back(std::move(part));
    }
    item["parts"] = std::move(parts);
    list.push_back(std::move(item));
  }
  return {
      {"count", setups.size()},
      {"setups", std::move(list)},
      {"screen", "S i"},
      {"eligibility", "No instrument, audio clips or MIDI output. Only default mixer values and empty names change."}};
}
}  // namespace ion
