#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ion {
struct Song;
inline constexpr int kMaxCues = 512;
inline constexpr int kCueReplies = 16;
inline constexpr int kCueText = 512;

struct CueReply {
  std::string by, text;
  bool operator==(const CueReply&) const = default;
};

struct Cue {
  std::string id;
  std::string title;
  std::string status = "marker";  // marker, open or done
  int row = -1;                   // absolute tracker row. -1 keeps a project-wide note
  int end = 0;                    // exclusive row, 0 is a point
  int track = -1;                 // -1 covers the whole mix
  std::string owner{}, detail{};
  std::vector<CueReply> replies{};
  bool operator==(const Cue&) const = default;
};

struct CueFilter {
  std::string status, id, query, owner;
  int track = -1, from = -1, end = -1;
  bool inbox = false;
};

struct CueLocation {
  int order = 0, repeat = 0, local = 0;
  bool operator==(const CueLocation&) const = default;
};

void normalizeCues(std::vector<Cue>& cues, int rows);
std::string newCueId(const Song& song);
bool cueAt(const Cue& cue, int row);
bool matchesCue(const Cue& cue, const CueFilter& filter);
CueLocation locateCue(const Song& song, int row);
}  // namespace ion
