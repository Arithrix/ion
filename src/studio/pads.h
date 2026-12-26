#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "studio/harmony.h"

namespace ion {
// Fixed-size chord assignments cross the command queue by value. Pitch choice
// and voice leading stay off the audio thread, as with ordinary tracker clips.
struct PadVoicing {
  uint8_t count;
  std::array<uint8_t, 16> pitches;
  bool operator==(const PadVoicing&) const = default;
};
struct ChordPads {
  std::array<PadVoicing, kChordPadCount> keys;
  std::array<uint8_t, kChordPadCount> triggers;
  bool mapped, thru;
  // A negative result selects no chord. A through note is handled
  // separately so it can never become a chord in the recorded draft.
  int slot(int midi) const noexcept;
  bool operator==(const ChordPads&) const = default;
};
inline int padDegree(int midi) {
  static constexpr int degrees[] = {1, 0, 2, 0, 3, 4, 0, 5, 0, 6, 0, 7};
  return midi >= 0 && midi < 128 ? degrees[midi % 12] : 0;
}
ChordPads makeChordPads(const Harmony& h, Chord choice, std::span<const int> previous = {});

enum class PadSource { Personal, Draft, Favorites, Degrees };
using PadLayout = std::array<ChordPad, kChordPadCount>;
int padPages(const Harmony& h, PadSource source);
PadLayout padPage(const Harmony& h, PadSource source = PadSource::Personal, int page = 0, const Chord& shape = {});
ChordPads mappedPads(const Harmony& h, const PadLayout& layout, std::span<const int> previous = {});
void savePadPage(Harmony& h, const PadLayout& layout);
void assignTrigger(PadLayout& layout, int pad, int note);
void mapTriggers(PadLayout& layout, std::span<const int> notes);
void validatePadPage(const PadLayout& layout);
}  // namespace ion
