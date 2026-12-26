#pragma once

#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <vector>

namespace ion {
class Session;
struct TimelineQuery {
  enum class Kind { All, Section, Note, Cut, Clip };
  Kind kind = Kind::All;
  int track = -1;  // -1 includes all tracks
  double from = 0;
  std::optional<double> end, at;
  int offset = 0, limit = 128;
  std::vector<std::string> params;
  int overview = 0;  // positive column count for a row-aligned song overview
};
// Offline, on the same compiled timeline used by the sequencer. Queries do
// not load a second project, send transport events, or change the session.
nlohmann::json queryTimeline(const Session& session, const TimelineQuery& query);
}  // namespace ion
