#pragma once

#include <array>
#include <cstddef>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <vector>

#include "core/params.h"
#include "studio/song.h"

namespace ion {
class Session;

enum class Severity { Error, Warning, Info };
enum class CheckPage { Tracker, Arrange, Chords, Mixer, Instrument, Tracks, Clips, Automation, Library };

// A position may refer to an editor item with no occurrence, such as a
// pattern still waiting to be arranged. A negative index means absent.
struct CheckLocation {
  int track = -1, scope = -1, pad = -1, clip = -1, pitch = -1, source = -1;
  int order = -1, repeat = -1;
  double row = -1, absolute = -1;
  std::string pattern, target, file;
  bool globalLane = false, songClip = false;
};

struct Finding {
  Severity level = Severity::Info;
  std::string code, title, action;
  CheckPage page = CheckPage::Tracker;
  CheckLocation at;
  int count = 1;
  int need = 0, capacity = 0;
  bool canFit = false;
};

struct ProjectCheck {
  std::vector<Finding> findings;
  std::array<int, kMaxTracks> attacks{}, clips{};
  std::array<int, 3> counts{};
  bool loading = false;
};
struct CheckFilter {
  std::string code, pattern;
  int track = -1;
  Severity through = Severity::Info;
  int offset = 0, limit = 64;
};

const char* severityName(Severity level);
const char* checkPageName(CheckPage page);
ProjectCheck checkProject(const Session& session);
nlohmann::json checkReport(const Session& session, const CheckFilter& filter = {});
// How much faster than its own tempo a clip that follows the song plays at that
// tempo, when that's surely a mistake: `beats` has to count the part from its
// offset on, for as long as its span, not the whole file.
std::optional<double> wrongClipSpeed(const Session& session, const Clip& clip);
}  // namespace ion
