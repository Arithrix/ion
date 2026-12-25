#pragma once

#include <array>
#include <bitset>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <span>
#include <string_view>

#include "core/params.h"

namespace ion {
class Session;
struct SynthSound;

// A setup supplies instruments for vacant strips. It owns no song content.
// Mixing and matching setups keeps every role on the same track.
struct StudioSetup {
  std::string_view id, name, description;
  std::array<std::string_view, kTrackCount> source;
};
struct SetupRole {
  std::string_view name;
  int auditionNote;
  float level, pan, delay, reverb;
};
struct SetupSelection {
  int base = 0;
  std::optional<std::bitset<kTrackCount>> tracks;  // absent = every available strip
  std::array<std::optional<int>, kTrackCount> variants{};
  bool balance = true;
  int source(int track) const { return variants.at(track).value_or(base); }
};

enum class Occupied { Free, Instrument, Output, Audio };
std::array<Occupied, kTrackCount> setupOccupancy(const Session& s);
std::span<const StudioSetup> studioSetups();
int setupIndex(std::string_view id);
const SetupRole& setupRole(int track);
const SynthSound* setupSound(int index, int track);  // null for kit
int setupKit(int index);
inline constexpr int kSetupDrums = 2;
SetupSelection readSetup(const nlohmann::json& obj);
nlohmann::json setupCatalog(std::string_view id = {});
}  // namespace ion
