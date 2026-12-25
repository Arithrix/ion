#pragma once

#include <array>
#include <span>

#include "studio/song.h"

namespace ion {

// The vertical axis maps displayed rows to stored notes. A sounding pitch
// can address several pads, so a kit has one lane per distinct trigger.
enum class GridLayout { Piano, Scale, Used, Kit };
struct GridLane {
  int key;  // stored pitch, before section transposition
  bool inKey;
  std::vector<int> pads;
};
struct GridAxis {
  GridLayout mode;
  std::vector<GridLane> lanes;
  std::array<int, 128> index;
  int hiddenPads = 0;

  int nearest(int key) const;
};
GridAxis gridAxis(const Pattern& p, int track, int transpose, const Harmony& harmony, GridLayout mode,
                  std::span<const int> padKeys = {}, int fallback = 60);

struct GridBox {
  int track, first, end;  // inclusive first row, exclusive end
  int top, bottom;        // inclusive lanes, in display order
  int voice = -1;         // a single attack at this pitch, or all in the box
};
std::vector<int> gridIndices(const Pattern& p, const GridAxis& axis, GridBox box);

// Keep the original timing, dynamics, probability and repeated attacks.
// Stored pitches always travel by semitones on melodic strips. Between drum
// grids they move by pad lane, respecting each kit's own note assignments.
struct GridBlock {
  struct Item {
    Note note;
    int lane;
  };
  int rows = 0;
  int originKey = 0;
  bool kit = false;
  std::vector<Item> notes;
};
GridBlock copyGrid(const Pattern& p, const GridAxis& axis, GridBox box);
void eraseGrid(Pattern& p, const GridAxis& axis, GridBox box);
void pasteGrid(Pattern& p, const GridAxis& axis, const GridBlock& block, int track, int row, int lane);
void moveGrid(Pattern& p, const GridAxis& axis, GridBox box, int rows, int lanes);

}  // namespace ion
