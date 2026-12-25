#pragma once

#include <array>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "core/params.h"
#include "studio/cue.h"
#include "studio/harmony.h"
#include "studio/midi_routing.h"

namespace ion {

inline constexpr int kMaxPatterns = 256;
inline constexpr int kMaxRows = 512;
inline constexpr int kMaxOrders = 1024;
inline constexpr int kMaxSongRows = 131072;
inline constexpr int kMaxLanes = 256;
inline constexpr int kMaxPoly = 16;
inline constexpr int kMaxClips = 128;
inline constexpr int kMaxSongClips = 1024;

// Rows are zero-based. Track numbers in JSON are one-based, in memory zero-based.
struct Note {
  int row = 0, track = 0, note = 60;  // -1 releases the track's sequenced notes
  int velocity = 96;
  double gate = 0.9, delay = 0;  // in rows, including fractions
  int chance = 100, ratchet = 1;
  bool operator==(const Note&) const = default;
};
enum class Shape { Linear, Hold, Smooth };
struct Point {
  double row = 0;
  float value = 0;              // native units, e.g. Hz, dB
  Shape shape = Shape::Linear;  // outgoing segment
  bool operator==(const Point&) const = default;
};
struct Lane {
  std::string target;
  std::vector<Point> points;
  bool enabled = true;
  bool operator==(const Lane&) const = default;
};
// Stretch loops the source at the song's tempo and its own pitch: `beats` says
// how many beats the source lasts.
enum class ClipMode { Once, Loop, Fit, Stretch };
enum class FadeCurve { Linear, Power, Smooth };
inline const char* fadeName(FadeCurve curve) {
  return curve == FadeCurve::Power ? "power" : curve == FadeCurve::Smooth ? "smooth" : "linear";
}
FadeCurve fadeCurve(const std::string& name);
struct Clip {
  std::string file;
  int track = 0;
  double row = 0, length = 4;                          // crop to this many rows
  double offset = 0;                                   // seconds into source
  float gain = 0, fadeIn = 3, fadeOut = 5, pitch = 0;  // dB, ms, ms, semitones
  bool reverse = false;
  ClipMode mode = ClipMode::Once;
  double span = 0;  // seconds of source after offset, 0 = all remaining
  double beats = 0;  // Stretch only
  // Hidden rows retain the original region's source and speed across edits.
  double trimIn = 0, trimOut = 0;
  // A split inherits its parent's envelope until a fade is edited.
  double carryIn = 0, carryOut = 0;
  FadeCurve inCurve = FadeCurve::Linear, outCurve = FadeCurve::Linear;
  bool operator==(const Clip&) const = default;
};
struct Pattern {
  std::string id = "01", name = "Pattern 01";
  int rows = 64;
  std::vector<Note> notes;
  std::vector<Lane> lanes;
  std::vector<Clip> clips;
  bool operator==(const Pattern&) const = default;
};
struct Order {
  std::string pattern = "01", label;
  int repeat = 1, transpose = 0;
  double bpm = 0;  // 0 uses song tempo
  bool operator==(const Order&) const = default;
};
// On a seek, start notes whose effective gates already span the new
// position. Pitched excludes drum hits, which usually play as one-shots.
enum class ChaseMode { Off, Pitched, All };
inline const char* chaseName(ChaseMode mode) {
  return mode == ChaseMode::Pitched ? "pitched" : mode == ChaseMode::All ? "all" : "off";
}
inline bool chaseEnabled(ChaseMode mode, bool drums) {
  return mode == ChaseMode::All || (mode == ChaseMode::Pitched && !drums);
}
struct Song {
  double bpm = 120;
  int rowsPerBeat = 4, beatsPerBar = 4;
  double swing = 0;  // extra duration of even rows, in rows
  int seed = 1;
  std::vector<std::string> names = std::vector<std::string>(kNewTracks);  // one per track
  std::array<std::string, kGroupCount> groupNames{};
  std::vector<Pattern> patterns{Pattern{}};
  std::vector<Order> order{Order{}};
  std::vector<Lane> lanes;  // absolute song rows
  Harmony harmony;
  ChaseMode chase = ChaseMode::Pitched;
  MidiRouting midiOut{};
  std::vector<Cue> cues{};
  std::vector<Clip> clips{};  // absolute song rows, never repeated by pattern links

  int trackCount() const { return static_cast<int>(names.size()); }
  // An empty song to stage a passage in, with room for any track number.
  static Song scratch() {
    Song song;
    song.names.resize(kMaxTracks);
    return song;
  }
  int index(const std::string& id) const;
  int totalRows() const;
  int startRow(int orderIndex, int repeat = 0) const;
  std::string newId() const;
  bool operator==(const Song&) const = default;
};

// Throws std::invalid_argument on structural errors, with a path for agents.
// Orders of the same pattern remain linked. Note and point lists are canonicalized.
void normalizeSong(Song& song);
Song readSong(const nlohmann::json& j);
nlohmann::json writeSong(const Song& song);
// Throws when the song has no such track (counted from 0).
void requireTrack(int track, int count);
nlohmann::json writeMidiRouting(MidiRouting routing, int tracks);
float laneValue(const std::vector<Point>& points, double row, float fallback);
void putPoint(Lane& lane, Point point);
// The preview and tracker share a single expansion path, including voice
// leading across any pattern boundaries a long draft needs.
void writeDraft(Song& song, int pattern, int track, int row, bool replace, int transpose = 0);
int insertDraft(Song& song, int afterOrder, int track);
// With no single chord, slot skips the introduction while retaining voice leading.
Song previewDraft(const Song& source, int order, int track, const Chord* choice = nullptr, int slot = -1);
}  // namespace ion
