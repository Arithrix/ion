#include <algorithm>
#include <bitset>
#include <stdexcept>
#include <utility>

#include "studio/pads.h"

namespace ion {
namespace {
int position(int pad) {
  if (pad < 1 || pad > kChordPadCount) throw std::invalid_argument("Choose pad 1..16");
  return pad - 1;
}
}  // namespace

void validatePadPage(const PadLayout& layout) {
  std::bitset<128> notes;
  for (int i = 0; i < kChordPadCount; ++i) {
    const auto& slot = layout[i];
    if (slot.pad != i + 1) throw std::invalid_argument("Invalid chord pad number");
    if (slot.trigger < 0 || slot.trigger > 127 || notes[slot.trigger])
      throw std::invalid_argument("Chord pads need distinct trigger notes in 0..127");
    notes.set(slot.trigger);
    if (slot.label.size() > 32 ||
        std::any_of(slot.label.begin(), slot.label.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }))
      throw std::invalid_argument("Chord pad labels allow 32 bytes of plain text");
  }
}
int padPages(const Harmony& h, PadSource source) {
  const auto count = source == PadSource::Draft       ? h.draft.size()
                     : source == PadSource::Favorites ? h.favorites.size()
                                                      : 0;
  return std::max(1, static_cast<int>((count + kChordPadCount - 1) / kChordPadCount));
}

PadLayout padPage(const Harmony& h, PadSource source, int page, const Chord& shape) {
  if (page < 0 || page >= padPages(h, source)) throw std::invalid_argument("Chord pad page is unavailable");
  PadLayout result{};
  for (int i = 0; i < kChordPadCount; ++i) {
    result[i].pad = i + 1;
    result[i].trigger = kChordPadBase + i;
  }
  std::bitset<kChordPadCount> seen;
  for (const auto& entry : h.pads) {
    int i = position(entry.pad);
    if (seen[i]) throw std::invalid_argument("Duplicate pad assignment");
    seen.set(i);
    result[i] = entry;
  }
  validatePadPage(result);
  if (source == PadSource::Personal) return result;
  for (int i = 0; i < kChordPadCount; ++i) {
    auto& slot = result[i];
    slot.label.clear();
    slot.chord.reset();
    if (source == PadSource::Degrees) {
      if (i < 7) {
        slot.chord = shape;
        slot.chord->degree = i + 1;
      }
      continue;
    }
    const auto& list = source == PadSource::Draft ? h.draft : h.favorites;
    auto pos = static_cast<std::size_t>(page * kChordPadCount + i);
    if (pos < list.size()) slot.chord = list[pos];
  }
  return result;
}
void savePadPage(Harmony& h, const PadLayout& layout) {
  validatePadPage(layout);
  h.pads.clear();
  for (const auto& slot : layout) {
    if (slot.chord || !slot.label.empty() || slot.trigger != kChordPadBase + slot.pad - 1) h.pads.push_back(slot);
  }
}
void assignTrigger(PadLayout& layout, int pad, int note) {
  auto& slot = layout[position(pad)];
  if (note < 0 || note > 127) throw std::invalid_argument("Choose a MIDI note 0..127");
  for (auto& other : layout)
    if (other.trigger == note) {
      std::swap(slot.trigger, other.trigger);
      return;
    }
  slot.trigger = note;
}
void mapTriggers(PadLayout& layout, std::span<const int> notes) {
  if (notes.size() != kChordPadCount) throw std::invalid_argument("Map exactly 16 trigger notes");
  auto copy = layout;
  for (int i = 0; i < kChordPadCount; ++i) copy[i].trigger = notes[i];
  validatePadPage(copy);
  layout = std::move(copy);
}

int ChordPads::slot(int midi) const noexcept {
  if (!mapped) return padDegree(midi) - 1;
  if (midi < 0 || midi > 127) return -1;
  for (int i = 0; i < kChordPadCount; ++i)
    if (triggers[i] == midi) return keys[i].count ? i : -1;
  return -1;
}

ChordPads mappedPads(const Harmony& h, const PadLayout& layout, std::span<const int> previous) {
  validatePadPage(layout);
  ChordPads bank{};
  bank.mapped = true;
  bank.thru = h.padThru;
  for (int i = 0; i < kChordPadCount; ++i) {
    const auto& data = layout[i];
    bank.triggers[i] = static_cast<uint8_t>(data.trigger);
    if (!data.chord) continue;
    auto& pad = bank.keys[i];
    const auto v = voiceChord(h, *data.chord, previous);
    if (v.pitches.size() > pad.pitches.size()) throw std::invalid_argument("Too many pitches for a chord pad");
    pad.count = static_cast<uint8_t>(v.pitches.size());
    std::copy(v.pitches.begin(), v.pitches.end(), pad.pitches.begin());
  }
  return bank;
}
}  // namespace ion
