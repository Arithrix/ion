#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace ion {
struct Sample;

struct DrumKitInfo {
  std::string_view id, name, description;
};
inline constexpr std::array<DrumKitInfo, 6> kDrumKits{{
    {"arc", "Arc", "Round low end, short snare and close metallic hats"},
    {"sub", "Sub", "Long tuned sub, broad clap and bright ticking hats"},
    {"dust", "Dust", "Warm saturation, low snare and dark, soft cymbals"},
    {"wire", "Wire", "Hard attack, ringing metal and clipped toms"},
    {"room", "Room", "Live shell overtones, snare wires and short reflections"},
    {"glass", "Glass", "Tight bass, pitched percussion and airy high end"},
}};

struct DrumPiece {
  std::string_view id, name;
  float pan;
};
inline constexpr std::array<DrumPiece, 16> kDrumPieces{{
    {"kick", "Kick", 0},
    {"rim", "Rim", -.06f},
    {"snare", "Snare", 0},
    {"clap", "Clap", .05f},
    {"snap", "Snap", -.12f},
    {"low_tom", "Low tom", .21f},
    {"hat", "Closed hat", -.17f},
    {"mid_tom", "Mid tom", .03f},
    {"pedal", "Pedal hat", -.17f},
    {"high_tom", "High tom", -.18f},
    {"open", "Open hat", -.17f},
    {"block", "Block", .12f},
    {"bell", "Bell", .19f},
    {"crash", "Crash", -.26f},
    {"shaker", "Shaker", .23f},
    {"ride", "Ride", .26f},
}};
struct DrumKey {
  int kit = 0, piece = 0;
  bool operator==(const DrumKey&) const = default;
};

int kitIndex(std::string_view name);
std::string drumId(DrumKey key);  // arc.kick in edits
DrumKey drumKey(std::string_view id);
std::string drumReference(DrumKey key);  // versioned in the saved pad
std::optional<DrumKey> builtinDrum(std::string_view ref);
std::string drumName(DrumKey key);
double drumSeconds(DrumKey key);
bool hatGroup(int piece);
// Synthesized once on a loader thread or preview worker. Every returned
// buffer has the same guard samples, overview and rate as an imported file.
std::shared_ptr<const Sample> drumSample(DrumKey key);
}  // namespace ion
