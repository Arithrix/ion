#include "studio/cue.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <tuple>

#include "studio/song.h"

namespace ion {
namespace {
bool idChar(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}
bool printable(const std::string& str, std::size_t limit, bool required = false) {
  if (required && str.find_first_not_of(' ') == std::string::npos) return false;
  return str.size() <= limit &&
         std::none_of(str.begin(), str.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
bool contains(std::string_view text, std::string_view query) {
  auto lower = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : static_cast<int>(c); };
  return std::search(text.begin(), text.end(), query.begin(), query.end(),
                     [&](char a, char b) { return lower(a) == lower(b); }) != text.end();
}
}  // namespace

void normalizeCues(std::vector<Cue>& cues, int rows) {
  if (cues.size() > kMaxCues) throw std::invalid_argument("Up to 512 project cues");
  std::set<std::string> ids;
  for (const auto& cue : cues) {
    if (cue.id.empty() || cue.id.size() > 48 || !std::all_of(cue.id.begin(), cue.id.end(), idChar) ||
        !ids.insert(cue.id).second)
      throw std::invalid_argument("Cues need distinct IDs of 1..48 ASCII letters, digits, underscores or hyphens");
    const auto prefix = "Cue " + cue.id + " · ";
    if (!printable(cue.title, 96, true) || !printable(cue.owner, 48) || !printable(cue.detail, kCueText))
      throw std::invalid_argument(prefix + "use a title of 1..96 bytes, owner up to 48 and detail up to 512");
    if (cue.status != "marker" && cue.status != "open" && cue.status != "done")
      throw std::invalid_argument(prefix + "status must be marker, open or done");
    if (cue.row < -1 || cue.row >= rows || (cue.end != 0 && (cue.row < 0 || cue.end <= cue.row || cue.end > rows)))
      throw std::invalid_argument(prefix + "outside arrangement. Move or unpin the cue, or enable ripple");
    if (cue.track < -1 || cue.track >= kMaxTracks) throw std::invalid_argument(prefix + "track must be 0..256, 0 for none");
    if (cue.replies.size() > kCueReplies) throw std::invalid_argument(prefix + "up to 16 replies");
    for (const auto& r : cue.replies)
      if (!printable(r.by, 32, true) || !printable(r.text, kCueText, true))
        throw std::invalid_argument(prefix + "replies need an author (1..32 bytes) and text (1..512)");
  }
  std::sort(cues.begin(), cues.end(), [](const auto& a, const auto& b) {
    return std::tuple{a.row < 0, a.row, std::string_view(a.id)} < std::tuple{b.row < 0, b.row, std::string_view(b.id)};
  });
}
std::string newCueId(const Song& song) {
  std::vector<bool> taken(song.cues.size() + 2);
  for (const auto& cue : song.cues) {
    if (!cue.id.starts_with("cue-") || cue.id.size() > 8) continue;
    std::size_t n = 0;
    for (char c : std::string_view(cue.id).substr(4)) {
      if (c < '0' || c > '9') {
        n = 0;
        break;
      }
      n = n * 10 + static_cast<unsigned>(c - '0');
    }
    if (n < taken.size()) taken[n] = true;
  }
  for (std::size_t i = 1; i < taken.size(); ++i)
    if (!taken[i]) return "cue-" + std::to_string(i);
  throw std::logic_error("No available cue ID");
}
bool cueAt(const Cue& cue, int row) {
  return cue.row >= 0 && row >= cue.row && (cue.end ? row < cue.end : row == cue.row);
}
bool matchesCue(const Cue& cue, const CueFilter& f) {
  if (!f.id.empty() && f.id != cue.id) return false;
  if (!f.status.empty() && f.status != cue.status) return false;
  if (!f.owner.empty() && f.owner != cue.owner) return false;
  if (f.track >= 0 && cue.track >= 0 && cue.track != f.track) return false;
  if (f.inbox && cue.row >= 0) return false;
  if (f.from >= 0 || f.end >= 0) {
    if (cue.row < 0 || (f.end >= 0 && cue.row >= f.end)) return false;
    if ((cue.end ? cue.end : cue.row + 1) <= f.from) return false;
  }
  if (f.query.empty()) return true;
  for (const auto* str : {&cue.title, &cue.owner, &cue.detail, &cue.id})
    if (contains(*str, f.query)) return true;
  for (const auto& msg : cue.replies)
    if (contains(msg.by, f.query) || contains(msg.text, f.query)) return true;
  return false;
}
CueLocation locateCue(const Song& song, int row) {
  if (row < 0) throw std::invalid_argument("Inbox items have no position");
  for (int i = 0; i < static_cast<int>(song.order.size()); ++i) {
    const auto& order = song.order[i];
    const auto n = song.patterns.at(song.index(order.pattern)).rows;
    if (row < n * order.repeat) return {i, row / n, row % n};
    row -= n * order.repeat;
  }
  throw std::invalid_argument("Position past arrangement");
}
}  // namespace ion
