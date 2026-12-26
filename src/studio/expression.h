#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

#include "core/params.h"
#include "engine/midi_types.h"

namespace ion {
// Pitch and pressure often arrive much faster than knob movements.
// Keep the same absolute bound as the JSON contract.
inline constexpr int kGestureDivisions = 32;
inline std::size_t expressionCapacity(int rows) noexcept {
  return static_cast<std::size_t>(std::min(rows * 64, 1048576)) + 1;
}
inline bool expressionKey(std::string_view key) noexcept {
  const auto dot = key.find('.');
  if (!key.starts_with("track") || dot == key.npos || !trackNumber(key.substr(5, dot - 5))) return false;
  key.remove_prefix(dot + 1);
  return key == "midi.bend" || key == "midi.wheel" || key == "midi.pressure";
}

struct Expression {
  ExpressionParam param;
  int value;
};

inline std::optional<Expression> expressionEvent(MidiMessage m) noexcept {
  if (m.data1 > 127 || m.data2 > 127) return std::nullopt;
  switch (m.type()) {
    case 0xe0:
      return Expression{kMidiBend, (m.data2 * 128 + m.data1) - 8192};
    case 0xd0:
      return Expression{kMidiPressure, m.data1};
    case 0xb0:
      if (m.data1 == 1) return Expression{kMidiWheel, m.data2};
      break;
    default:
      break;
  }
  return std::nullopt;
}

inline MidiMessage expressionMessage(int param, int channel, float value) noexcept {
  auto status = [channel](int type) { return static_cast<uint8_t>(type | (channel & 15)); };
  const auto n = static_cast<int>(std::lround(value));
  if (param == kMidiBend) {
    const int wheel = std::clamp(n, -8192, 8191) + 8192;
    return {status(0xe0), static_cast<uint8_t>(wheel & 127), static_cast<uint8_t>(wheel >> 7)};
  }
  const auto v = static_cast<uint8_t>(std::clamp(n, 0, 127));
  if (param == kMidiPressure) return {status(0xd0), v, 0};
  return {status(0xb0), 1, v};
}
}  // namespace ion
