#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "studio/song.h"

namespace ion {
inline constexpr size_t kMaxChartBytes = 32768;
inline constexpr std::array<std::string_view, 4> kChartModes{"append", "insert", "slot", "replace"};
inline constexpr std::array<int, 5> kChartColors{3, 7, 9, 11, 13};

// Plain symbols are absolute. Numbers 1–7 use the current scale. A barline
// makes each group one bar, with explicit durations reserved before sharing.
struct Chart {
  std::string line;
  std::string mode = "append";
  int at = -1, rows = 0, color = 3;  // no rows override = one beat outside bars
  bool operator==(const Chart&) const = default;
};
struct ChartResult {
  Harmony harmony;
  int start = 0, count = 0, removed = 0, rows = 0, bars = 0;
  std::vector<size_t> tokens;  // byte offset in the source for each new slot
};
ChartResult applyChart(const Song& song, const Chart& request);
std::string chartLine(const Harmony& harmony, bool& references);
Chart readChart(const nlohmann::json& op);
nlohmann::json chartOperation(const Chart& chart);
nlohmann::json chartReport(const Song& song, const nlohmann::json& fields);
}  // namespace ion
