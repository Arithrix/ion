#pragma once

#include "studio/song.h"

namespace ion {
// A lightweight mutable view avoids copying timeline data for a splice.
struct ClipLane {
  std::vector<Clip>& clips;
  int rows, maxLength;
  std::size_t limit;
  ClipLane(Pattern& p) : clips(p.clips), rows(p.rows), maxLength(kMaxRows), limit(kMaxClips) {}
  ClipLane(Song& s) : clips(s.clips), rows(s.totalRows()), maxLength(kMaxSongRows), limit(kMaxSongClips) {}
};
// Bounds are fractional tracker rows. A split preserves the original
// envelope. A trim gives the kept material a new edge fade on each cut.
Clip clipWindow(const Clip& clip, double from, double end, bool inheritFades = false);
void splitClip(ClipLane pattern, int index, double row);
void trimClip(ClipLane pattern, int index, double from, double end);
void revealClip(ClipLane pattern, int index);
void duplicateClip(ClipLane pattern, int index, double row, int track);
void removeClip(ClipLane pattern, int index);
void eraseClipRange(ClipLane pattern, int index, double from, double end);
class Session;
// Match fade endpoints using the audible overlap at the current song tempo.
void crossfadeAudio(const Session& session, Song& song, int a, int b, FadeCurve curve);
// Preserve both remaining edges and all pattern clips for punch and playback.
void clearSongAudio(Song& song, int track, double from, double end);
Song isolatedClip(const Song& source, int order, const Clip& clip);
}  // namespace ion
