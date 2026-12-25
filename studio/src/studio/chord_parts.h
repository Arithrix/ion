#pragma once

#include <array>
#include <bitset>
#include <string>
#include <string_view>
#include <vector>

#include "studio/song.h"

namespace ion {
class Session;

inline constexpr std::array<std::string_view, 11> kPartPicks{"off",   "all",   "low", "bass", "upper", "high",
                                                             "inner", "edges", "odd", "even", "voices"};
inline constexpr std::array<std::string_view, 9> kPartStyles{"draft",  "stack",   "pulse",  "up",        "down",
                                                             "bounce", "outside", "inside", "bass_upper"};
inline constexpr std::array<std::string_view, 7> kPartLayouts{"single", "split", "trio",  "layers",
                                                              "roll",   "weave", "divide"};
struct ChordPart {
  std::string pick = "off";
  std::string play = "draft";
  int octave = 0;
  int accent = 0;
  int step = 1;
  std::vector<int> voices{};
  bool operator==(const ChordPart&) const = default;
};

enum class PartDestination { Insert, Cursor, Replace, Start };
struct PartPlan {
  std::array<ChordPart, kTrackCount> parts{};
  int order = 0, row = 0;  // insert after this order or write at this row of its pattern
  PartDestination destination = PartDestination::Insert;
  int first = 0, end = -1;  // half-open draft slot selection, -1 through the end
  bool ripple = false;
  bool operator==(const PartPlan&) const = default;
};
struct PartStats {
  int low = 128, high = -1, notes = 0, peak = 0, slots = 0;
};
struct PartSlot {
  int index = 0, row = 0, rows = 0;
  std::string name;
  std::array<std::vector<int>, kTrackCount> keys;
};
struct PartScore {
  Song isolated;
  std::array<PartStats, kTrackCount> stats;
  std::vector<PartSlot> slots;
  int notes = 0;
  std::bitset<kTrackCount> active;
};
struct PartWrite {
  Song song;
  int order = 0, row = 0, added = 0, uses = 1, replaced = 0;
};

std::string_view partLabel(std::string_view pick);
std::string_view layoutLabel(std::string_view id);
PartPlan presetParts(const Session& s, int track, std::string_view layout);
PartScore scoreParts(const Song& source, const PartPlan& plan);
// First loop reuses the arrangement's sole empty section. Leave the
// player's pattern pool, inbox, instruments, tempo and draft in place.
bool canStartParts(const Song& source);
PartWrite placeParts(const Song& source, const PartPlan& plan, const PartScore& score);

PartPlan readParts(const nlohmann::json& op);
nlohmann::json writeParts(const PartPlan& plan);
nlohmann::json partReport(const Session& s, const nlohmann::json& fields);
}  // namespace ion
