#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "engine/sample.h"
#include "studio/song.h"

namespace ion {

struct PlaybackRow {
  int64_t frame;
  int order, repeat, pattern, row, first, end;  // [first, end) global rows in this occurrence
  double bpm;
  double tick = 0;  // 24 clocks per quarter, independent of tempo changes
};

enum class ReleaseCause : uint8_t { Gate, Cut, Retrigger, End };
struct Trigger {
  int64_t frame, onset;
  int track, note, velocity;  // 0 velocity = off. note -1 = release entire track
  int64_t until = 0;          // effective release frame, including cuts and retriggers
  int source = -1;            // note index within the normalized pattern
  int hit = 0;                // zero-based subdivision of a ratchet
  ReleaseCause release = ReleaseCause::Gate;
};
struct PlaybackLane {
  ParamRef ref;
  const ParamInfo* info;
  std::vector<Point> points;
};
struct ClipKernel;
struct AudioRegion {
  int64_t start, end;
  int track;
  std::shared_ptr<const Sample> sample;
  int64_t crop;            // visible end on the tracker grid
  int64_t origin, limit;   // full audible window before the trim
  int64_t first, samples;  // input window in the source file
  int64_t fadeStart, fadeEnd;
  double speed;
  bool loop, reverse, fit;
  float gain, fadeIn, fadeOut;
  const ClipKernel* kernel;
  bool songClip = false;
  FadeCurve inCurve = FadeCurve::Linear, outCurve = FadeCurve::Linear;
  int index = -1;                                // index in song.clips or the owning pattern, before sorting
  double position(double frame) const noexcept;  // relative source frame in [0, samples)
  float level(double frame) const noexcept;
  void add(float* left, float* right, int64_t frame, int frames) const noexcept;
};

class ClipClock;
struct ClockRegion {
  AudioRegion source;
  // Grid positions in MIDI ticks, independent of the nominal pattern tempo.
  double start, crop, origin, limit, fadeStart, fadeEnd;
  int originPin = -1, fadePin = -1;  // absolute clips can outlive the recent pulse history
  void add(float* left, float* right, const ClipClock& clock, double pulse, int64_t frame, int frames) const noexcept;
};

// Immutable after publication. Only the control thread builds and reclaims these.
// One extra row sentinel at duration lets gates and curves end at the last boundary.
struct Timeline {
  std::vector<PlaybackRow> rows;
  std::vector<Trigger> events;
  std::vector<PlaybackLane> lanes;
  std::vector<std::vector<PlaybackLane>> local;
  std::vector<AudioRegion> regions;
  std::vector<ClockRegion> clockRegions;
  // Song audio spanning a seek may have started many sections back.
  std::vector<uint32_t> songRegions, songClockRegions;
  std::vector<double> clockPins;
  std::vector<std::string> warnings;
  std::vector<int> frozen;  // tracks that play a recording of themselves
  int rowsPerBeat = 4, beatsPerBar = 4;
  ChaseMode chase = ChaseMode::Pitched;
  // Contiguous attack indices grouped by strip and pitch. At most one
  // gate per pitch can span a seek. Built off the real-time thread.
  struct GateRun {
    uint32_t begin, end;
  };
  using HeldAttacks = std::array<uint32_t, kMaxTracks * 128>;
  std::vector<uint32_t> attacks;
  std::vector<GateRun> gateRuns;
  std::size_t heldBefore(int64_t frame, HeldAttacks& out) const noexcept;
  Timeline* retiredNext = nullptr;
  int count() const { return static_cast<int>(rows.size()) - 1; }
  int64_t duration() const { return rows.back().frame; }
  int64_t frameAt(double row) const noexcept;
  double rowAt(int64_t frame) const noexcept;
  double tickAt(int64_t frame) const noexcept;
  int64_t frameAtTick(double tick) const noexcept;
  double ticks() const noexcept { return rows.back().tick; }
  int rowIndex(int64_t frame) const noexcept;
  std::size_t eventIndex(int64_t frame) const noexcept;
  // Replace only tracker triggers on a temporary copy of the backing plan.
  // 'draft' is the normalized result of previewDraft, with no section transpose.
  void overlayDraft(const Song& draft, int first, int track);
};

// Prepare the same source window for tracker playback and the clip editor.
std::optional<AudioRegion> clipRegion(const Timeline& timeline, int first, const Clip& clip,
                                      std::shared_ptr<const Sample> sample,
                                      std::vector<ClockRegion>* clockRegions = nullptr);
// What a Stretch clip plays at `bpm`: a copy of its source, remade to last its
// beats exactly. None when the source is within 0.1% of that already, or can't
// be stretched that far; it then plays at a slightly different speed.
struct StretchCopy {
  std::string name;  // asked of ClipLookup
  int64_t first = 0, samples = 0, frames = 0;
  double pitch = 0;
};
std::optional<StretchCopy> stretchCopy(const Clip& clip, double bpm, const Sample& source);
using TargetLookup = std::function<std::optional<std::pair<ParamRef, const ParamInfo*>>(const std::string&)>;
using ClipLookup = std::function<std::shared_ptr<const Sample>(const std::string&)>;
struct FrozenTrack {
  int track;
  std::string file;  // asked of ClipLookup
};
std::unique_ptr<Timeline> compileTimeline(const Song& song, const TargetLookup& target = {},
                                          const ClipLookup& clip = {}, const std::vector<FrozenTrack>& frozen = {});

}  // namespace ion
