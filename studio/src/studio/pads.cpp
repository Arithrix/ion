#include "studio/pads.h"

#include <algorithm>
#include <stdexcept>

#include "engine/module.h"

namespace ion {
ChordPads makeChordPads(const Harmony& h, Chord choice, std::span<const int> previous) {
  ChordPads result{};
  for (int d = 1; d <= 7; ++d) {
    choice.degree = d;
    auto& pad = result.keys[d - 1];
    const auto voice = voiceChord(h, choice, previous);
    if (voice.pitches.size() > pad.pitches.size()) throw std::invalid_argument("Too many pitches for a chord pad");
    pad.count = static_cast<uint8_t>(voice.pitches.size());
    std::copy(voice.pitches.begin(), voice.pitches.end(), pad.pitches.begin());
  }
  return result;
}

void Module::releasePad(uint8_t key) noexcept {
  if (pads_.track < 0) return;
  auto& chord = pads_.held[key];
  for (int i = 0; i < chord.count; ++i) {
    const auto n = chord.pitches[i];
    auto& owners = pads_.owners[n];
    if (owners && --owners == 0) dispatchTrack(pads_.track, {0x80, n, 0}, Source::Pad);
  }
  chord.count = 0;
  pads_.latched[key] = false;
}

void Module::releasePads() noexcept {
  if (pads_.track < 0) return;
  for (int k = 0; k < 128; ++k)
    if (pads_.held[k].count) releasePad(static_cast<uint8_t>(k));
  pads_.pedal = false;
}

void Module::setChordPads(const Command& c) noexcept {
  if (!c.token || c.token != seq_.captureToken() || c.track >= kTrackCount || channels_[c.track] != c.slot) return;
  if (pads_.track != c.track || pads_.channel != c.slot) {
    releasePads();
    pads_.track = c.track;
    pads_.channel = c.slot;
    // From here the pedal belongs to the pads. It must not extend gates in
    // the backing track, even when the physical synth also supports sustain.
    if (sustained_[c.track]) {
      dispatchTrack(c.track, {0xb0, 64, 0}, Source::Controller);
      pads_.pedal = true;
    }
  }
  pads_.bank = c.pads;
}

void Module::padKey(const MidiMessage& m) noexcept {
  if (pads_.track < 0 || m.channel() != pads_.channel) return;
  const auto key = m.data1;
  const int index = pads_.bank.slot(key);
  if (m.type() == 0x90 && m.data2) {
    releasePad(key);
    // Releases below always follow the original pitches, even when
    // the hardware trigger has been reassigned or cleared while held.
    if (index < 0 && !pads_.bank.thru) return;
    auto& held = pads_.held[key];
    // Freeze the actual sounding pitches. Subsequent key, scale or shape
    // changes update the next press without invalidating any pending releases.
    PadVoicing single{};
    single.count = 1;
    single.pitches[0] = key;
    const auto& pad = index < 0 ? single : pads_.bank.keys[index];
    for (int i = 0; i < pad.count && i < static_cast<int>(pad.pitches.size()); ++i) {
      const auto note = pad.pitches[i];
      if (note >= 128 ||
          std::find(held.pitches.begin(), held.pitches.begin() + held.count, note) != held.pitches.begin() + held.count)
        continue;
      held.pitches[held.count++] = note;
      if (pads_.owners[note]++ == 0) dispatchTrack(pads_.track, {0x90, note, m.data2}, Source::Pad);
    }
  } else if (m.type() == 0x80 || m.type() == 0x90) {
    if (pads_.pedal && pads_.held[key].count)
      pads_.latched[key] = true;
    else
      releasePad(key);
  }
}

void Module::padPedal(bool down) noexcept {
  pads_.pedal = down;
  if (!down)
    for (int k = 0; k < 128; ++k)
      if (pads_.latched[k]) releasePad(static_cast<uint8_t>(k));
}
}  // namespace ion
