#pragma once

#include <array>
#include <bitset>
#include <string>
#include <vector>

#include "studio/arrange.h"

namespace ion {

using PatternTracks = std::bitset<kTrackCount>;

struct PatternInventory {
  struct Track {
    int notes = 0, cuts = 0, clips = 0, lanes = 0;
    bool used() const { return notes || cuts || clips || lanes; }
  };
  std::array<Track, kTrackCount> tracks{};
  std::vector<int> sections;
  int uses = 0;
};
std::vector<PatternInventory> inventory(const Song& song);

// A pool audition uses the song grid, local curves and base mix. No song
// automation, arrangement tempo overrides or transposition are baked in.
Song soloPattern(const Song& song, const std::string& id, PatternTracks tracks = {});

struct PlacePattern {
  enum Action { Insert, Replace, Layers, RemoveUnused };
  Action action = Insert;
  std::string source;
  // Give a fresh ID to make an independent pattern. Required for Layers.
  std::string copy;
  int index = 0;   // insertion point or destination order index
  int repeat = 0;  // replace a single occurrence, keeping its section controls
  bool ripple = true;
  PatternTracks tracks{};
  bool fit = false;
};
struct PlacedPattern {
  Song song;
  int index = -1;
  RetimeReport automation;
};

// Operate on a private candidate. Shared with the terminal, agent and
// contextual audition so a failed validation leaves the song untouched.
PlacedPattern placePattern(const Song& before, const PlacePattern& spec);

}  // namespace ion
