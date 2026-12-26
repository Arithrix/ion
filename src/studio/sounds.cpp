#include "studio/sounds.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

#include "engine/fm/fm_engine.h"
#include "engine/plaits/plaits_engine.h"
#include "project/document.h"
#include "library/fm_library.h"
#include "project/session.h"

namespace ion {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;
constexpr auto folder = "studio";

void require(bool valid, const std::string& message) {
  if (!valid) throw std::invalid_argument(message);
}
void checkTrack(int track) {
  require(track >= 0 && track < kMaxTracks, "Track out of range");
}
void checkEngine(EngineType type) {
  require(type == EngineType::Plaits || type == EngineType::Acid || type == EngineType::Chip || type == EngineType::Fm,
          "Use a Plaits, Acid, Chip or FM synth. Save sample assignments with a kit or project.");
}
std::size_t at(EngineType engine, std::string_view key) {
  auto table = engineParams(engine);
  for (std::size_t i = 0; i < table.size(); ++i)
    if (key == table[i].key) return i;
  throw std::invalid_argument("Unknown " + std::string(engineKey(engine)) + " control " + std::string(key));
}
json parameters(const SynthSound& sound) {
  auto values = json::object();
  auto table = engineParams(sound.engine);
  for (std::size_t i = 0; i < table.size(); ++i) values[table[i].key] = sound.values.at(i);
  return values;
}
syx::Voice readVoice(const json& bytes) {
  syx::Voice voice{};
  require(bytes.is_array() && bytes.size() == voice.size(), "Expected one unpacked FM voice");
  for (std::size_t i = 0; i < voice.size(); ++i) {
    require(bytes[i].is_number_integer() && bytes[i] >= 0 && bytes[i] <= 127, "Invalid voice data");
    voice[i] = bytes[i].get<uint8_t>();
  }
  return voice;
}
SynthSound local(const Paths& paths, const std::string& name) {
  require(validProjectName(name), "Invalid sound name");
  auto file = paths.presetFile(folder, name);
  std::error_code ec;
  require(fs::is_regular_file(fs::symlink_status(file, ec)), "No saved sound called " + name);
  auto bytes = fs::file_size(file, ec);
  require(!ec && bytes > 0 && bytes <= 65536, "Saved sound exceeds 64 KiB or is empty");
  std::string data(bytes, '\0');
  std::ifstream in(file, std::ios::binary);
  require(static_cast<bool>(in.read(data.data(), static_cast<std::streamsize>(data.size()))) &&
              in.peek() == std::char_traits<char>::eof(),
          "Could not read " + name);
  auto doc = parseDocument(data);
  require(doc.is_object() && doc.at("ion_sound") == 1, "Unsupported saved sound");
  for (auto it = doc.begin(); it != doc.end(); ++it) {
    auto& k = it.key();
    require(k == "ion_sound" || k == "engine" || k == "params" || k == "voice" || k == "patches",
            "Unknown sound field " + k);
  }
  auto id = doc.at("engine").get<std::string>();
  auto type = engineFromKey(id.c_str());
  require(id == engineKey(type), "Unknown sound engine");
  auto sound = makeSound(type, "user:" + name, name, "Mine", "Saved synth settings");
  const auto& values = doc.at("params");
  require(values.is_object() && values.size() == sound.values.size(), "Incomplete sound controls");
  for (auto it = values.begin(); it != values.end(); ++it) {
    require(it->is_number(), "Non-numeric sound control");
    sound.set(it.key(), it->get<float>());
  }
  if (doc.contains("voice")) sound.voice = readVoice(doc.at("voice"));
  if (doc.contains("patches")) {
    const auto& patches = doc.at("patches");
    require(patches.is_array() && patches.size() <= 32, "Invalid patch bank");
    for (auto& bytesIn : patches) sound.patches.push_back(readVoice(bytesIn));
  }
  sound.check();
  return sound;
}

std::string lower(std::string text) {
  for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}
}  // namespace

SynthSound makeSound(EngineType engine, std::string id, std::string name, std::string family, std::string description) {
  checkEngine(engine);
  SynthSound sound{std::move(id), std::move(name), std::move(family), std::move(description), engine, {}, {}, {}};
  for (auto& pi : engineParams(engine)) sound.values.push_back(pi.def);
  return sound;
}
float SynthSound::get(std::string_view key) const {
  return values.at(at(engine, key));
}
void SynthSound::set(std::string_view key, float value) {
  auto i = at(engine, key);
  require(clampValue(engineParams(engine)[i], value) == value, id + " · invalid value for " + std::string(key));
  values.at(i) = value;
}
int SynthSound::voices() const {
  if (engine == EngineType::Acid || (engine == EngineType::Fm && get("mono") != 0)) return 1;
  return static_cast<int>(std::lround(get("poly")));
}
std::string SynthSound::model() const {
  if (engine == EngineType::Plaits) return PlaitsEngine::modelName(static_cast<int>(get("model")));
  if (engine == EngineType::Chip) return formatValue(engineParams(engine)[at(engine, "shape")], get("shape"));
  if (engine == EngineType::Acid)
    return get("waveform") < .25f ? "Saw" : get("waveform") > .75f ? "Square" : "Saw + square";
  return voice ? syx::name(*voice) : "";
}
void SynthSound::check() const {
  checkEngine(engine);
  require(!name.empty() && !id.empty(), "Name the sound");
  auto table = engineParams(engine);
  require(values.size() == table.size(), "Wrong control count");
  for (std::size_t i = 0; i < table.size(); ++i)
    require(std::isfinite(values[i]) && values[i] == clampValue(table[i], values[i]),
            id + " · invalid " + table[i].key);
  require((engine == EngineType::Fm) == bool(voice), "FM sounds need one voice");
  if (voice) require(*voice == syx::normalize(*voice), "Invalid FM voice");
  require(patches.empty() || (engine == EngineType::Plaits && patches.size() <= 32), "Invalid Plaits bank");
  for (auto& v : patches) require(v == syx::normalize(v), "Invalid Plaits voice");
}
std::vector<SynthSound> soundLibrary(const Paths& paths, int* badFiles) {
  auto built = factorySounds();
  std::vector<SynthSound> list(built.begin(), built.end());
  std::error_code ec;
  std::vector<std::string> names;
  if (badFiles) *badFiles = 0;
  for (fs::directory_iterator it(paths.presetsDir / folder, ec), end; !ec && it != end; it.increment(ec)) {
    auto path = it->path();
    if (path.extension() == ".json" && validProjectName(path.stem().string())) names.push_back(path.stem().string());
  }
  std::sort(names.begin(), names.end());
  for (auto& name : names) {
    try {
      list.push_back(local(paths, name));
    } catch (const std::exception&) {
      if (badFiles) ++*badFiles;
    }
  }
  return list;
}
SynthSound voiceSound(const FmPatch& patch) {
  const auto id = "dx7:" + std::to_string(patch.id);
  auto sound = makeSound(EngineType::Fm, id, patch.name.empty() ? id : patch.name, "DX7", "From " + patch.source);
  sound.voice = patch.voice;
  return sound;
}
SynthSound resolveSound(const Paths& paths, const std::string& id) {
  if (id.starts_with("user:")) return local(paths, id.substr(5));
  if (id.starts_with("dx7:")) {
    int64_t number = 0;
    const auto* end = id.data() + id.size();
    const auto [last, bad] = std::from_chars(id.data() + 4, end, number);
    std::string error;
    const auto library = bad == std::errc{} && last == end ? FmLibrary::open(paths.libraryFile(), error) : nullptr;
    require(error.empty(), error);
    const auto* patch = library ? library->find(number) : nullptr;
    require(patch, "There is no DX7 voice " + id + " · use ion-song patches");
    return voiceSound(*patch);
  }
  for (const auto& sound : factorySounds())
    if (sound.id == id) return sound;
  throw std::invalid_argument("Unknown sound " + id + " · use ion-song sounds");
}
SynthSound captureSound(const Session& s, int track, const std::string& name) {
  checkTrack(track);
  require(validProjectName(name), "Use 1–64 letters, numbers, spaces, dashes, dots or underscores");
  const auto& t = s.track(track);
  auto sound = makeSound(t.engine, "user:" + name, name, "Mine", "Saved synth settings");
  for (std::size_t i = 0; i < sound.values.size(); ++i)
    sound.values[i] = s.param(engineParamRef(track, static_cast<int>(i)));
  if (t.engine == EngineType::Fm) {
    require(t.hasVoice, "Load an FM voice before saving a sound");
    sound.voice = t.voice;
  }
  if (t.engine == EngineType::Plaits) sound.patches = t.plaitsPatches;
  sound.check();
  return sound;
}
void saveSound(const Paths& paths, const SynthSound& sound) {
  sound.check();
  require(validProjectName(sound.name) && sound.id == "user:" + sound.name, "Invalid personal sound ID");
  json data = {{"ion_sound", 1}, {"engine", engineKey(sound.engine)}, {"params", parameters(sound)}};
  if (sound.voice) data["voice"] = *sound.voice;
  if (!sound.patches.empty()) data["patches"] = sound.patches;
  std::string error;
  if (!writeNewFileAtomic(paths.presetFile(folder, sound.name), data.dump() + "\n", error))
    throw std::runtime_error(error);
}
bool sameSound(const Session& s, int track, const SynthSound& sound) {
  checkTrack(track);
  auto& t = s.track(track);
  if (t.engine != sound.engine || (t.engine == EngineType::Fm && (!t.hasVoice || sound.voice != t.voice)) ||
      (t.engine == EngineType::Plaits && t.plaitsPatches != sound.patches))
    return false;
  for (std::size_t i = 0; i < sound.values.size(); ++i)
    if (sound.values[i] != s.param(engineParamRef(track, static_cast<int>(i)))) return false;
  return true;
}
bool matchesSound(const SynthSound& sound, std::string_view search) {
  if (search.empty()) return true;
  return matchesSoundText(sound.id + " " + sound.name + " " + sound.family + " " + sound.description + " " +
                              engineKey(sound.engine) + " " + sound.model(),
                          search);
}
bool matchesSoundText(std::string text, std::string_view search) {
  text = lower(std::move(text));
  std::istringstream words{lower(std::string(search))};
  for (std::string word; words >> word;)
    if (text.find(word) == std::string::npos) return false;
  return true;
}
void Session::applySound(int t, const SynthSound& sound) {
  checkTrack(t);
  sound.check();
  if (sameSound(*this, t, sound)) return;
  editLabel("Track " + std::to_string(t + 1) + " · sound " + sound.name);
  if (track(t).engine != sound.engine) setEngine(t, sound.engine);
  if (sound.voice) setVoice(t, *sound.voice, sound.user() ? "Studio" : "ion");
  if (sound.engine == EngineType::Plaits && sound.patches != track(t).plaitsPatches) setPlaitsPatches(t, sound.patches);
  for (std::size_t i = 0; i < sound.values.size(); ++i)
    setIfDifferent(engineParamRef(t, static_cast<int>(i)), sound.values[i]);
}
std::unique_ptr<SoundPreview> prepareSound(const SynthSound& sound, int track, std::span<const int> keys,
                                           int velocity) {
  checkTrack(track);
  sound.check();
  require(keys.size() <= 16 && velocity >= 1 && velocity <= 127, "Choose at most 16 audition keys and velocity 1–127");
  auto instance = std::make_unique<SoundPreview>();
  instance->track = track;
  for (auto k : keys) {
    require(k >= 0 && k <= 127, "Invalid audition key");
    instance->strike[k] = static_cast<uint8_t>(velocity);
  }
  instance->synth = createEngine(sound.engine);
  auto& engine = *instance->synth;
  if (sound.voice) static_cast<FmEngine&>(engine).loadVoice(*sound.voice);
  if (!sound.patches.empty()) {
    auto bank = std::make_unique<PlaitsBank>();
    for (std::size_t slot = 0; slot < 32; ++slot) {
      auto packed = syx::pack(sound.patches[slot * sound.patches.size() / 32]);
      std::copy(packed.begin(), packed.end(),
                bank->data.begin() + static_cast<std::ptrdiff_t>(slot * syx::kPackedVoiceSize));
    }
    delete static_cast<PlaitsEngine&>(engine).setBank(bank.release());
  }
  for (std::size_t i = 0; i < sound.values.size(); ++i) engine.setParam(static_cast<int>(i), sound.values[i]);
  return instance;
}
json describeSound(const SynthSound& sound, bool detail) {
  json j = {{"id", sound.id},
            {"name", sound.name},
            {"family", sound.family},
            {"engine", engineKey(sound.engine)},
            {"model", sound.model()},
            {"voices", sound.voices()},
            {"description", sound.description},
            {"user", sound.user()}};
  if (detail) {
    j["params"] = parameters(sound);
    j["patch_count"] = sound.patches.size();
    if (sound.voice) j["fm_algorithm"] = 1 + (*sound.voice)[134];
  }
  return j;
}
}  // namespace ion
