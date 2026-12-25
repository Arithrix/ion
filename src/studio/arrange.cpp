#include "studio/arrange.h"

#include "studio/clip_edit.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace ion {
namespace {
void require(bool ok) {
  if (!ok) throw std::invalid_argument("Cannot follow an invalid section edit");
}

struct Section {
  int start, rows, repeat;
};
struct Layout {
  std::vector<Section> sections;
  int length = 0;

  explicit Layout(const Song& song) {
    require(!song.order.empty() && song.order.size() <= kMaxOrders);
    for (const auto& item : song.order) {
      int pattern = song.index(item.pattern);
      require(pattern >= 0);
      int rows = song.patterns[pattern].rows;
      require(rows >= 1 && rows <= kMaxRows && item.repeat >= 1 && item.repeat <= 64);
      sections.push_back({length, rows, item.repeat});
      length += rows * item.repeat;
      require(length <= kMaxSongRows);
    }
  }
};

// Repeated pattern IDs carry no identity between uses. Keep a permutation of
// the original order indices so two neighboring links can be moved separately.
std::vector<int> destinations(int before, int after, SectionEdit edit) {
  std::vector<int> ids(before);
  std::iota(ids.begin(), ids.end(), 0);
  const int i = edit.index, n = edit.count;
  require(i >= 0 && i <= before && n > 0 && n <= kMaxOrders);
  switch (edit.kind) {
    case SectionEdit::Resize:
      break;
    case SectionEdit::Insert:
      ids.insert(ids.begin() + i, n, -1);
      break;
    case SectionEdit::Remove:
      require(i + n <= before);
      ids.erase(ids.begin() + i, ids.begin() + i + n);
      break;
    case SectionEdit::Move: {
      require(i + n <= before && edit.to >= 0 && edit.to <= before - n);
      auto first = ids.begin() + i, at = ids.begin() + edit.to;
      if (i < edit.to) std::rotate(first, first + n, at + n);
      if (i > edit.to) std::rotate(at, first, first + n);
      break;
    }
  }
  require(static_cast<int>(ids.size()) == after);
  std::vector<int> map(before, -1);
  for (int j = 0; j < after; ++j)
    if (ids[j] >= 0) map[ids[j]] = j;
  return map;
}
}  // namespace

std::string RetimeReport::message() const {
  std::string text;
  if (moved || removed) text = "Song automation · " + std::to_string(moved) + " moved";
  if (removed) text += " · " + std::to_string(removed) + " removed · Ctrl+Z undoes";
  if (cuesMoved || cuesUnpinned) {
    if (!text.empty()) text += " · ";
    text += "Cues · " + std::to_string(cuesMoved) + " moved";
    if (cuesUnpinned) text += " · " + std::to_string(cuesUnpinned) + " to inbox";
  }
  if (clipsMoved || clipsRemoved) {
    if (!text.empty()) text += " · ";
    text += "Song clips · " + std::to_string(clipsMoved) + " moved";
    if (clipsRemoved) text += " · " + std::to_string(clipsRemoved) + " removed";
  }
  return text;
}

RetimeReport followSections(const Song& before, Song& after, SectionEdit edit) {
  RetimeReport report;
  if (before.lanes.empty() && before.cues.empty() && before.clips.empty()) return report;
  const Layout src(before), dst(after);
  const auto where = destinations(static_cast<int>(src.sections.size()), static_cast<int>(dst.sections.size()), edit);
  // Cues are anchored by their first row. Keep their duration through moves
  // and never silently erase a thread when its pattern or repeat disappears.
  auto cues = before.cues;
  for (auto& cue : cues) {
    if (cue.row < 0) continue;
    require(cue.row < src.length);
    auto end = std::upper_bound(src.sections.begin(), src.sections.end(), cue.row,
                                [](int row, const Section& item) { return row < item.start; });
    const auto& a = *(end - 1);
    const int to = where[static_cast<std::size_t>(end - src.sections.begin() - 1)];
    const int repeat = (cue.row - a.start) / a.rows;
    const int offset = (cue.row - a.start) % a.rows;
    if (to < 0 || repeat >= dst.sections[to].repeat || offset >= dst.sections[to].rows) {
      cue.row = -1;
      cue.end = 0;
      ++report.cuesUnpinned;
      continue;
    }
    const auto& b = dst.sections[to];
    const int start = b.start + repeat * b.rows + offset;
    const int until = cue.end ? std::min(dst.length, start + cue.end - cue.row) : 0;
    if (start != cue.row || until != cue.end) ++report.cuesMoved;
    cue.row = start;
    cue.end = until;
  }
  auto lanes = before.lanes;
  for (auto& lane : lanes) {
    std::erase_if(lane.points, [&](Point& p) {
      const double old = p.row;
      require(std::isfinite(old) && old >= 0 && old <= src.length);
      if (old == src.length) {
        p.row = dst.length;
      } else {
        auto end = std::upper_bound(src.sections.begin(), src.sections.end(), old,
                                    [](double x, const Section& item) { return x < item.start; });
        const auto& a = *(end - 1);
        const auto to = where[static_cast<std::size_t>(end - src.sections.begin() - 1)];
        if (to < 0) {
          ++report.removed;
          return true;
        }
        const auto& b = dst.sections[to];
        const int repeat = (static_cast<int>(old) - a.start) / a.rows;
        const int origin = a.start + repeat * a.rows;
        const double offset = old - origin;
        if (repeat >= b.repeat || offset >= b.rows) {
          ++report.removed;
          return true;
        }
        const int dest = b.start + repeat * b.rows;
        // Keep a point infinitesimally before a boundary on the same side
        // even when the added integer part needs more significant bits.
        p.row = std::min(dest + offset, std::nextafter(static_cast<double>(dest + b.rows), 0.));
      }
      if (p.row != old) ++report.moved;
      return false;
    });
    if (edit.kind == SectionEdit::Move)
      std::sort(lane.points.begin(), lane.points.end(), [](const auto& a, const auto& b) { return a.row < b.row; });
    for (std::size_t i = 1; i < lane.points.size(); ++i)
      if (lane.points[i - 1].row >= lane.points[i].row)
        throw std::invalid_argument("Automation points would coincide on " + lane.target);
  }
  // Recordings laid across the song stay with the section they start in.
  auto clips = before.clips;
  std::erase_if(clips, [&](Clip& clip) {
    if (clip.row < 0 || clip.row >= src.length) return false;
    auto end = std::upper_bound(src.sections.begin(), src.sections.end(), clip.row,
                                [](double row, const Section& item) { return row < item.start; });
    const auto& a = *(end - 1);
    const int to = where[static_cast<std::size_t>(end - src.sections.begin() - 1)];
    const int repeat = (static_cast<int>(clip.row) - a.start) / a.rows;
    const double offset = clip.row - (a.start + repeat * a.rows);
    if (to < 0 || repeat >= dst.sections[to].repeat || offset >= dst.sections[to].rows) {
      // One that plays on into a section that stays keeps that part, in time.
      const double last = clip.row + clip.length;
      for (std::size_t next = static_cast<std::size_t>(end - src.sections.begin()); next < src.sections.size(); ++next) {
        const double start = src.sections[next].start;
        if (start >= last) break;
        if (where[next] < 0) continue;
        clip = clipWindow(clip, start, last);
        clip.row = dst.sections[where[next]].start;
        ++report.clipsMoved;
        return false;
      }
      ++report.clipsRemoved;
      return true;
    }
    const auto& b = dst.sections[to];
    const double row = b.start + repeat * b.rows + offset;
    if (row != clip.row) ++report.clipsMoved;
    clip.row = row;
    return false;
  });
  after.lanes = std::move(lanes);
  after.cues = std::move(cues);
  if (!before.clips.empty()) after.clips = std::move(clips);
  return report;
}
}  // namespace ion

namespace ion {
namespace {
void pasteAutomation(const Song& src, int index, int count, Song& dest, int to) {
  const int first = src.startRow(index), end = src.startRow(index + count);
  const int at = dest.startRow(to);
  for (const auto& lane : src.lanes) {
    auto begin = std::lower_bound(lane.points.begin(), lane.points.end(), first,
                                  [](const Point& p, int row) { return p.row < row; });
    if (begin == lane.points.end() || begin->row >= end) continue;
    auto match =
        std::find_if(dest.lanes.begin(), dest.lanes.end(), [&](const auto& l) { return lane.target == l.target; });
    if (match == dest.lanes.end()) {
      dest.lanes.push_back({lane.target, {}, lane.enabled});
      match = dest.lanes.end() - 1;
    }
    for (auto p = begin; p != lane.points.end() && p->row < end; ++p) {
      auto point = *p;
      point.row = std::min(at + (p->row - first), std::nextafter(static_cast<double>(at + end - first), 0.));
      match->points.push_back(point);
    }
  }
  // Recordings that belong wholly to the copied sections come along.
  for (auto clip : src.clips)
    if (clip.row >= first && clip.row + clip.length <= end && dest.clips.size() < kMaxSongClips) {
      clip.row += at - first;
      dest.clips.push_back(std::move(clip));
    }
}
}  // namespace

SectionResult editSections(const Song& song, SectionAction action, int index, int count, int to, bool ripple,
                           const Song* clipboard) {
  const auto& src = clipboard ? *clipboard : song;
  const int length = static_cast<int>(song.order.size());
  const int available = static_cast<int>(src.order.size());
  if (index < 0 || index >= available || count < 1 || count > available - index)
    throw std::invalid_argument("Select a valid section range");
  const bool insert = action == SectionAction::Copy || action == SectionAction::Clone;
  if (clipboard && !insert) throw std::invalid_argument("Clipboard is only valid for paste");
  if (insert && length + count > kMaxOrders) throw std::invalid_argument("Order limit reached");
  if (action == SectionAction::Remove && count == length) throw std::invalid_argument("One section must remain");
  if (action == SectionAction::Unlink) to = index;
  if ((insert || action == SectionAction::Move) && (to < 0 || to > length - (insert ? 0 : count)))
    throw std::invalid_argument("Section destination out of range");

  SectionResult result{song, {}};
  auto& next = result.song;
  if (action == SectionAction::Remove || action == SectionAction::Move || action == SectionAction::Unlink) {
    next.order.erase(next.order.begin() + index, next.order.begin() + index + count);
  }
  if (action != SectionAction::Remove) {
    auto it = src.order.begin() + index;
    std::vector<Order> entries(it, it + count);
    std::vector<std::string> copies(src.patterns.size());
    for (auto& entry : entries) {
      const int from = src.index(entry.pattern);
      const auto& pat = src.patterns.at(from);
      if (action == SectionAction::Clone || action == SectionAction::Unlink) {
        if (copies[from].empty()) {
          if (next.patterns.size() >= kMaxPatterns) throw std::invalid_argument("Pattern limit reached");
          copies[from] = next.newId();
          auto copy = pat;
          copy.id = copies[from];
          if (copy.name.size() <= 91) copy.name += " copy";
          next.patterns.push_back(std::move(copy));
        }
        entry.pattern = copies[from];
      } else if (clipboard) {
        const int target = next.index(entry.pattern);
        if (target < 0 || (ripple && next.patterns[target].rows != pat.rows))
          throw std::invalid_argument("The linked pattern changed length or was removed · K pastes a fresh copy");
      }
    }
    next.order.insert(next.order.begin() + to, entries.begin(), entries.end());
  }
  if (ripple && action != SectionAction::Unlink) {
    const auto kind = insert                          ? SectionEdit::Insert
                      : action == SectionAction::Move ? SectionEdit::Move
                                                      : SectionEdit::Remove;
    result.automation = followSections(song, next, {kind, insert ? to : index, count, to});
    if (insert) pasteAutomation(src, index, count, next, to);
  }
  normalizeSong(next);
  return result;
}

int isolateRepeat(Song& song, int index, int occurrence) {
  if (index < 0 || index >= static_cast<int>(song.order.size())) throw std::invalid_argument("Unknown section");
  const auto entry = song.order[index];
  if (occurrence < 0 || occurrence >= entry.repeat) throw std::invalid_argument("Repetition out of range");
  if (entry.repeat == 1 && std::count_if(song.order.begin(), song.order.end(),
                                         [&](const Order& o) { return o.pattern == entry.pattern; }) == 1)
    return index;
  const int rest = entry.repeat - occurrence - 1;
  const int added = (occurrence > 0) + (rest > 0);
  if (song.order.size() + added > kMaxOrders) throw std::invalid_argument("Order limit reached");
  if (song.patterns.size() >= kMaxPatterns) throw std::invalid_argument("Pattern limit reached");

  auto copy = song.patterns.at(song.index(entry.pattern));
  copy.id = song.newId();
  if (copy.name.size() <= 91) copy.name += " copy";
  std::vector<Order> parts;
  if (occurrence > 0) {
    parts.push_back(entry);
    parts.back().repeat = occurrence;
  }
  parts.push_back(entry);
  parts.back().pattern = copy.id;
  parts.back().repeat = 1;
  if (rest > 0) {
    parts.push_back(entry);
    parts.back().repeat = rest;
  }
  song.patterns.push_back(std::move(copy));
  auto pos = song.order.erase(song.order.begin() + index);
  song.order.insert(pos, parts.begin(), parts.end());
  return index + (occurrence > 0);
}
}  // namespace ion
