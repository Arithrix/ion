#pragma once

#include <array>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>

#include "engine/drum/drum_engine.h"
#include "library/drum_sounds.h"
#include "studio/sound_audition.h"

namespace ion {
class Session;

enum class KitLoad { Kit, Sounds, Fill, One };
struct KitSelection {
  int kit = 0;
  KitLoad mode = KitLoad::Kit;
  int piece = 0, pad = 0;
  bool resetKeys = false;
  bool operator==(const KitSelection&) const = default;
};

struct KitPlan {
  int track = 0, replacing = 0, assigned = 0;
  bool newDevice = false;
  std::array<std::string, DrumEngine::kPads> files;
  std::array<std::shared_ptr<const Sample>, DrumEngine::kPads> ready;
  std::array<float, DrumEngine::kParamCount> controls;
  std::array<bool, DrumEngine::kPads> load{};
  int trigger(int pad) const;
};
KitPlan planKit(const Session& session, int track, const KitSelection& selection);
std::unique_ptr<SoundPreview> previewKit(const KitPlan& layout, int pad = -1, int velocity = 100);
std::string kitModeKey(KitLoad mode);
KitLoad kitMode(std::string_view mode);
nlohmann::json kitCatalog(std::string_view id = {});
}  // namespace ion
