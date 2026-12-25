#pragma once

#include <array>

#include "engine/engine.h"

namespace ion::ui {
struct InstrumentOption {
  EngineType engine;
  char key;
  const char* name;
  const char* description;
};

// The same entries drive the picker, empty instrument page and sampler links.
inline constexpr std::array<InstrumentOption, 7> kInstruments{{
    {EngineType::Fm, 'f', "FM", "6-operator DX7 synth"},
    {EngineType::Drum, 'd', "Drum Sampler", "16 pads for one-shots and kits"},
    {EngineType::Sampler, 's', "Sampler", "Play a sample across the keys"},
    {EngineType::Plaits, 'p', "Plaits", "24 synthesis models"},
    {EngineType::Acid, 'a', "Acid", "303-style bass"},
    {EngineType::Chip, 'c', "Chip", "Lo-fi wave synth"},
    {EngineType::None, '0', "Empty", "Remove the instrument"},
}};

constexpr int instrumentIndex(EngineType engine) {
  for (int i = 0; i < static_cast<int>(kInstruments.size()); ++i)
    if (kInstruments[i].engine == engine) return i;
  return 0;
}

constexpr const InstrumentOption& instrumentOption(EngineType engine) {
  return kInstruments[instrumentIndex(engine)];
}
}  // namespace ion::ui
