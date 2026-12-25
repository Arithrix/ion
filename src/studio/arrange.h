#pragma once

#include "studio/song.h"

namespace ion {

// For a move, 'to' is the index of the first moved section in the resulting
// order. Replacing a pattern or changing its row/repeat count uses Resize.
struct SectionEdit {
  enum Kind { Resize, Insert, Remove, Move };
  Kind kind = Resize;
  int index = 0;
  int count = 1;
  int to = 0;
};

struct RetimeReport {
  int moved = 0, removed = 0;
  int cuesMoved = 0, cuesUnpinned = 0;
  int clipsMoved = 0, clipsRemoved = 0;
  std::string message() const;
};

// Map global points by section, repeat and fractional row. New repeats and
// inserted sections get no new points. This leaves the local lanes untouched.
RetimeReport followSections(const Song& before, Song& after, SectionEdit edit = {});

enum class SectionAction { Copy, Clone, Unlink, Move, Remove };
struct SectionResult {
  Song song;
  RetimeReport automation;
};
// Copy links the original patterns. Clone and Unlink allocate one independent
// pattern per distinct ID, keeping any links internal to the selected group.
// A paste can read a prior immutable project version, including its curves.
SectionResult editSections(const Song& song, SectionAction action, int index, int count, int to, bool ripple,
                           const Song* clipboard = nullptr);

// Make one repetition independently editable. All absolute rows stay put.
// Returns the new index of the selected occurrence.
int isolateRepeat(Song& song, int index, int occurrence);

}  // namespace ion
