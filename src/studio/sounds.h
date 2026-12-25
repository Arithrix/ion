#pragma once

#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "library/syx.h"
#include "project/paths.h"
#include "studio/sound_audition.h"

namespace ion {
class Session;
struct FmPatch;

// The saved project holds the resolved instrument and its full state. A
// preset is never required to replay the result, including for an FM patch.
struct SynthSound {
  std::string id, name, family, description;
  EngineType engine = EngineType::None;
  std::vector<float> values;
  std::optional<syx::Voice> voice;
  std::vector<syx::Voice> patches;
  bool user() const { return id.starts_with("user:"); }
  int voices() const;
  float get(std::string_view key) const;
  void set(std::string_view key, float value);
  void check() const;
  std::string model() const;
};
SynthSound makeSound(EngineType engine, std::string id, std::string name, std::string family, std::string description);
std::span<const SynthSound> factorySounds();
std::vector<SynthSound> soundLibrary(const Paths& paths, int* badFiles = nullptr);
// A DX7 voice of the library as a sound, "dx7:NUMBER".
SynthSound voiceSound(const FmPatch& patch);
SynthSound resolveSound(const Paths& paths, const std::string& id);
SynthSound captureSound(const Session& session, int track, const std::string& name);
void saveSound(const Paths& paths, const SynthSound& sound);
bool sameSound(const Session& session, int track, const SynthSound& sound);
bool matchesSoundText(std::string text, std::string_view search);
bool matchesSound(const SynthSound& sound, std::string_view search);
std::unique_ptr<SoundPreview> prepareSound(const SynthSound& sound, int track, std::span<const int> keys = {},
                                           int velocity = 86);
nlohmann::json describeSound(const SynthSound& sound, bool detail = false);
}  // namespace ion
