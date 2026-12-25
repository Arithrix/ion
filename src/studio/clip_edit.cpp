#include "studio/clip_edit.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "project/session.h"
#include "studio/timing.h"

namespace ion {
namespace {
Clip& getClip(ClipLane p, int index) {
  if (index < 0 || index >= static_cast<int>(p.clips.size())) throw std::invalid_argument("Clip index out of range");
  return p.clips[index];
}
void room(ClipLane p) {
  if (p.clips.size() >= p.limit)
    throw std::invalid_argument(p.limit == kMaxClips ? "Pattern already has 128 clips" : "Song already has 1024 clips");
}
}  // namespace

Clip clipWindow(const Clip& c, double from, double end, bool inheritFades) {
  if (!(from >= c.row - 1e-9 && end <= c.row + c.length + 1e-9 && end > from))
    throw std::invalid_argument("Select a non-empty range inside the clip");
  auto result = c;
  const double left = std::max(0., from - c.row);
  const double right = std::max(0., c.row + c.length - end);
  result.row = from;
  result.length = end - from;
  result.trimIn += left;
  result.trimOut += right;
  if (left > 0) result.carryIn = inheritFades ? c.carryIn + left : 0;
  if (right > 0) result.carryOut = inheritFades ? c.carryOut + right : 0;
  return result;
}

void splitClip(ClipLane p, int index, double row) {
  auto& clip = getClip(p, index);
  room(p);
  if (!(row > clip.row && row < std::min<double>(clip.row + clip.length, p.rows)))
    throw std::invalid_argument("Place the split strictly inside the visible clip");
  auto head = clipWindow(clip, clip.row, row, true);
  auto tail = clipWindow(clip, row, clip.row + clip.length, true);
  clip = std::move(head);
  p.clips.insert(p.clips.begin() + index + 1, std::move(tail));
}

void trimClip(ClipLane p, int index, double from, double end) {
  auto& clip = getClip(p, index);
  if (!(from >= 0 && end <= p.rows)) throw std::invalid_argument("Clip trim is outside the timeline");
  clip = clipWindow(clip, from, end);
}

void revealClip(ClipLane p, int index) {
  auto& c = getClip(p, index);
  if (c.row - c.trimIn < -1e-9 || c.length + c.trimIn + c.trimOut > p.maxLength + 1e-9)
    throw std::invalid_argument("Move the clip later or shorten it before revealing the hidden material");
  c.row = std::max(0., c.row - c.trimIn);
  c.length = std::min<double>(p.maxLength, c.length + c.trimIn + c.trimOut);
  c.trimIn = c.trimOut = c.carryIn = c.carryOut = 0;
}

void duplicateClip(ClipLane p, int index, double row, int track) {
  auto c = getClip(p, index);
  room(p);
  if (!(row >= 0 && row < p.rows && track >= 0 && track < kTrackCount))
    throw std::invalid_argument("Clip destination is outside the timeline");
  c.row = row;
  c.track = track;
  p.clips.push_back(std::move(c));
}

void removeClip(ClipLane p, int index) {
  getClip(p, index);
  p.clips.erase(p.clips.begin() + index);
}
void eraseClipRange(ClipLane p, int index, double from, double end) {
  const auto a = getClip(p, index);
  if (!(from >= a.row && end > from && end <= std::min<double>(p.rows, a.row + a.length)))
    throw std::invalid_argument("Select a non-empty range inside the clip");
  const bool left = from > a.row;
  const bool right = end < std::min<double>(p.rows, a.row + a.length);
  if (left && right) room(p);
  if (!left && !right) return removeClip(p, index);
  if (left) p.clips[index] = clipWindow(a, a.row, from);
  if (right) {
    auto tail = clipWindow(a, end, a.row + a.length);
    if (left)
      p.clips.insert(p.clips.begin() + index + 1, std::move(tail));
    else
      p.clips[index] = std::move(tail);
  }
}

void crossfadeAudio(const Session& s, Song& song, int a, int b, FadeCurve curve) {
  auto& clips = song.clips;
  if (a < 0 || b < 0 || a == b || std::max(a, b) >= static_cast<int>(clips.size()))
    throw std::invalid_argument("Select two different song clips");
  if (clips[a].row > clips[b].row) std::swap(a, b);
  auto& left = clips[a];
  auto& right = clips[b];
  if (left.track != right.track || left.row >= right.row || left.row + left.length <= right.row)
    throw std::invalid_argument("Crossfade two overlapping song clips on the same track");
  auto grid = compileTiming(song);
  auto region = [&](const Clip& c) {
    auto source = s.clipSample(c.file);
    if (!source) {
      // A newly referenced file in an agent batch may not have been
      // decoded yet. Only its duration is needed to locate the fade.
      const auto file = s.resolveSample(c.file);
      std::error_code ec;
      if (!std::filesystem::is_regular_file(file, ec)) throw std::invalid_argument("Crossfade needs both source files");
      const auto info = probeAudioFile(file);
      if (!info.ok || !info.rate || !(info.seconds > 0 && info.seconds <= SampleLoader::kMaxSeconds))
        throw std::invalid_argument("Crossfade needs both source files");
      auto meta = std::make_shared<Sample>();
      meta->frames = std::llround(info.seconds * kSampleRate);
      source = std::move(meta);
    }
    auto item = clipRegion(*grid, -1, c, std::move(source));
    if (!item) throw std::invalid_argument("No playable audio in a selected clip");
    return *item;
  };
  auto first = region(left);
  auto second = region(right);
  const auto samples = first.end - second.start;
  if (samples < 2 || first.start >= second.start || second.end <= first.end)
    throw std::invalid_argument("The first recording must play into the second, then end before it");
  if (samples > 60LL * kSampleRate) throw std::invalid_argument("Shorten the overlap to 60 seconds or less");
  // Both ramps share endpoints. The last audible sample of the first clip
  // coincides with the first full-level sample of the second.
  left.fadeOut = right.fadeIn = static_cast<float>(samples - 1) / 48.f;
  left.outCurve = right.inCurve = curve;
  left.carryOut = right.carryIn = 0;
}

void clearSongAudio(Song& song, int track, double from, double end) {
  if (!(track >= 0 && track < kTrackCount && from >= 0 && end > from && end <= song.totalRows()))
    throw std::invalid_argument("Choose a valid song range");
  std::vector<Clip> next;
  for (const auto& clip : song.clips) {
    const auto last = clip.row + clip.length;
    if (clip.track != track || last <= from || clip.row >= end) {
      next.push_back(clip);
      continue;
    }
    if (clip.row < from) next.push_back(clipWindow(clip, clip.row, from));
    if (last > end && end < song.totalRows()) next.push_back(clipWindow(clip, end, last));
  }
  if (next.size() > kMaxSongClips) throw std::invalid_argument("Splitting would exceed the song clip limit");
  song.clips = std::move(next);
}

Song isolatedClip(const Song& source, int order, const Clip& clip) {
  if (order < 0) {
    Song preview;
    preview.bpm = source.bpm;
    preview.swing = source.swing;
    preview.rowsPerBeat = source.rowsPerBeat;
    preview.beatsPerBar = source.beatsPerBar;
    preview.order = source.order;
    preview.patterns.clear();
    for (const auto& p : source.patterns) preview.patterns.push_back({p.id, p.name, p.rows, {}, {}, {}});
    preview.clips.push_back(clip);
    return preview;
  }
  const auto& section = source.order.at(order);
  const auto& p = source.patterns.at(source.index(section.pattern));
  Song preview;
  preview.bpm = section.bpm > 0 ? section.bpm : source.bpm;
  preview.swing = source.swing;
  preview.rowsPerBeat = source.rowsPerBeat;
  preview.beatsPerBar = source.beatsPerBar;
  preview.patterns.front().rows = p.rows;
  preview.patterns.front().clips.push_back(clip);
  return preview;
}
}  // namespace ion
