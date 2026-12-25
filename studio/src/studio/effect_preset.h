#pragma once

#include "studio/mix.h"

namespace ion {
struct Paths;

// Settings independent of destination and sidechain routing. An empty id
// denotes a local preset. The project stores the resolved values by key.
struct EffectPreset {
  EffectType type;
  std::string id, name, description;
  std::vector<float> values;
};

std::span<const EffectPreset> factoryEffects(EffectType type);
const EffectPreset& factoryEffect(EffectType type, std::string_view id);
nlohmann::json effectCatalog(EffectType type);
std::vector<EffectPreset> localEffects(const Paths& paths, EffectType type, int& skipped);
void saveEffectPreset(const Session& session, int scope, int slot, const std::string& name);
std::vector<MixDifference> effectDifferences(const Session& session, int scope, int slot, const EffectPreset& preset,
                                             float amount = 1.f);
}  // namespace ion
