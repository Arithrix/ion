#include "studio/note_grid.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <stdexcept>
#include <tuple>

namespace ion {
namespace {
void check(bool condition, const char* message) {
  if (!condition) throw std::invalid_argument(message);
}
bool midi(int key) {
  return key >= 0 && key < 128;
}
bool validLane(const GridAxis& axis, int lane) {
  return lane >= 0 && lane < static_cast<int>(axis.lanes.size());
}

void place(Pattern& p, const GridAxis& axis, const GridBlock& block, int track, int row, int top,
           std::span<const int> removed) {
  check(!block.notes.empty(), "No attacks selected");
  check(track >= 0 && track < kTrackCount && validLane(axis, top), "Pitch outside this grid");
  check(row >= 0 && row < p.rows && block.rows >= 1 && block.rows <= p.rows - row, "Move would cross pattern edge");
  std::vector<Note> out;
  out.reserve(p.notes.size() + block.notes.size() - removed.size());
  auto it = removed.begin();
  for (int i = 0; i < static_cast<int>(p.notes.size()); ++i) {
    if (it != removed.end() && *it == i)
      ++it;
    else
      out.push_back(p.notes[i]);
  }
  for (const auto& item : block.notes) {
    auto n = item.note;
    check(n.row >= 0 && n.row < block.rows && midi(n.note) && midi(block.originKey), "Invalid grid clipboard");
    n.row += row;
    n.track = track;
    if (block.kit && axis.mode == GridLayout::Kit) {
      check(item.lane >= 0 && item.lane < static_cast<int>(axis.lanes.size()) - top, "Move would cross the kit edge");
      n.note = axis.lanes[top + item.lane].key;
    } else {
      n.note += axis.lanes[top].key - block.originKey;
      check(midi(n.note), "Move would leave MIDI range");
    }
    out.push_back(n);
  }
  auto key = [](const Note& n) { return std::tie(n.row, n.track, n.delay, n.note); };
  std::sort(out.begin(), out.end(), [&](auto& a, auto& b) { return key(a) < key(b); });
  int count = 0;
  const Note* prev = nullptr;
  for (const auto& n : out) {
    if (!prev || n.row != prev->row || n.track != prev->track) count = 0;
    check(++count <= kMaxPoly, "More than 16 notes on this row");
    check(!prev || key(n) != key(*prev), "Position already occupied · no notes moved");
    prev = &n;
  }
  p.notes = std::move(out);
}
}  // namespace

int GridAxis::nearest(int key) const {
  if (midi(key) && index[key] >= 0) return index[key];
  key = std::clamp(key, 0, 127);
  int best = 0;
  for (int i = 1; i < static_cast<int>(lanes.size()); ++i)
    if (std::abs(key - lanes[i].key) < std::abs(key - lanes[best].key)) best = i;
  return best;
}

GridAxis gridAxis(const Pattern& p, int track, int transpose, const Harmony& h, GridLayout mode,
                  std::span<const int> padKeys, int fallback) {
  check(track >= 0 && track < kTrackCount && transpose >= -48 && transpose <= 48, "Invalid grid source");
  GridAxis axis{};
  axis.mode = mode;
  axis.index.fill(-1);
  std::bitset<128> notes;
  std::bitset<12> key;
  for (const auto& n : p.notes)
    if (n.track == track && midi(n.note)) notes.set(n.note);
  for (int step : scaleFor(h.scale).steps) key.set((h.key + step) % 12);
  auto inKey = [&](int pitch) { return key.test((pitch + transpose + 48) % 12); };
  auto add = [&](int pitch) -> GridLane& {
    auto& lane = axis.index[pitch];
    if (lane < 0) {
      lane = static_cast<int>(axis.lanes.size());
      axis.lanes.push_back({pitch, inKey(pitch), {}});
    }
    return axis.lanes[lane];
  };
  if (mode == GridLayout::Kit) {
    for (int i = 0; i < static_cast<int>(padKeys.size()); ++i) {
      check(midi(padKeys[i]), "Invalid drum trigger");
      int pitch = padKeys[i] - transpose;
      if (!midi(pitch)) {
        ++axis.hiddenPads;
        continue;
      }
      add(pitch).pads.push_back(i);
    }
  }
  // Never hide an existing note just because it is out of scale or it
  // currently has no pad assigned.
  for (int n = 127; n >= 0; --n)
    if (mode == GridLayout::Piano || notes.test(n) || (mode == GridLayout::Scale && inKey(n))) add(n);
  if (axis.lanes.empty()) add(std::clamp(fallback, 0, 127));
  return axis;
}

std::vector<int> gridIndices(const Pattern& p, const GridAxis& axis, GridBox box) {
  check(box.first >= 0 && box.first < box.end && box.end <= p.rows && box.track >= 0 && box.track < kTrackCount,
        "Selection outside this pattern");
  check(validLane(axis, box.top) && box.top <= box.bottom && validLane(axis, box.bottom), "Invalid pitch range");
  check(box.voice == -1 || (box.voice >= 0 && box.top == box.bottom && box.end == box.first + 1),
        "Choose a single cell to select an attack");
  std::vector<int> out;
  auto first =
      std::lower_bound(p.notes.begin(), p.notes.end(), box.first, [](const Note& n, int r) { return n.row < r; });
  for (auto it = first; it != p.notes.end() && it->row < box.end; ++it) {
    if (it->track != box.track || !midi(it->note)) continue;
    const int i = axis.index[it->note];
    if (i >= box.top && i <= box.bottom) out.push_back(static_cast<int>(it - p.notes.begin()));
  }
  if (box.voice >= 0 && !out.empty()) return {out[static_cast<std::size_t>(box.voice) % out.size()]};
  return out;
}

GridBlock copyGrid(const Pattern& p, const GridAxis& axis, GridBox box) {
  const auto ids = gridIndices(p, axis, box);
  GridBlock result{box.end - box.first, axis.lanes[box.top].key, axis.mode == GridLayout::Kit, {}};
  result.notes.reserve(ids.size());
  for (int i : ids) {
    auto n = p.notes[i];
    n.row -= box.first;
    result.notes.push_back({n, axis.index[n.note] - box.top});
  }
  return result;
}

void eraseGrid(Pattern& p, const GridAxis& axis, GridBox box) {
  const auto ids = gridIndices(p, axis, box);
  if (ids.empty()) return;
  std::size_t removed = 0;
  for (int i = ids.front(); i < static_cast<int>(p.notes.size()); ++i) {
    if (removed < ids.size() && ids[removed] == i)
      ++removed;
    else
      p.notes[static_cast<std::size_t>(i) - removed] = p.notes[i];
  }
  p.notes.resize(p.notes.size() - removed);
}

void pasteGrid(Pattern& p, const GridAxis& axis, const GridBlock& block, int track, int row, int lane) {
  place(p, axis, block, track, row, lane, {});
}

void moveGrid(Pattern& p, const GridAxis& axis, GridBox box, int rows, int lanes) {
  const auto ids = gridIndices(p, axis, box);
  check(rows >= -box.first && rows <= p.rows - box.end, "Move would cross pattern edge");
  check(lanes >= -box.top && lanes < static_cast<int>(axis.lanes.size()) - box.bottom, "Move would cross grid edge");
  const auto block = copyGrid(p, axis, box);
  place(p, axis, block, box.track, box.first + rows, box.top + lanes, ids);
}

}  // namespace ion
