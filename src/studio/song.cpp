#include "studio/song.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <tuple>

#include "studio/chord_play.h"
#include "studio/expression.h"
#include "studio/pads.h"

namespace ion {
namespace {
void check(bool ok, const std::string& error) {
  if (!ok) throw std::invalid_argument(error);
}
bool label(const std::string& value, std::size_t max = 96) {
  return value.size() <= max &&
         std::none_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
// A track that isn't there: the likely slip is a missing "add tracks" step.
void needTrack(int track, int count, const std::string& where) {
  if (track >= count)
    throw std::invalid_argument(where + ": there is no track " + std::to_string(track + 1) + " (the song has " +
                                std::to_string(count) + "). Add tracks first");
}
void validateClips(const std::vector<Clip>& list, int tracks, int rows, int maxLength, std::size_t limit,
                   const std::string& where) {
  auto curve = [](FadeCurve f) { return f == FadeCurve::Linear || f == FadeCurve::Power || f == FadeCurve::Smooth; };
  check(list.size() <= limit, where + ": too many clips");
  for (const auto& c : list) {
    needTrack(c.track, tracks, where);
    if (c.row >= rows && maxLength == kMaxSongRows)
      throw std::invalid_argument("Song clip starts beyond the end · move it first in D G");
    check(c.track >= 0 && c.track < kMaxTracks && label(c.file, 4096) && !c.file.empty() && c.row >= 0 &&
              c.row < rows && c.length > 0 && c.length <= maxLength && c.offset >= 0 && c.offset <= 86400 &&
              c.gain >= -96 && c.gain <= 24 && c.fadeIn >= 0 && c.fadeIn <= 60000 && c.fadeOut >= 0 &&
              c.fadeOut <= 60000 && c.pitch >= -36 && c.pitch <= 36 && c.span >= 0 && c.span <= 86400 &&
              c.trimIn >= 0 && c.trimIn <= maxLength && c.trimOut >= 0 && c.trimOut <= maxLength && c.carryIn >= 0 &&
              c.carryIn <= c.trimIn && c.carryOut >= 0 && c.carryOut <= c.trimOut && curve(c.inCurve) &&
              curve(c.outCurve) && c.mode >= ClipMode::Once && c.mode <= ClipMode::Stretch,
          where + ": invalid clip");
    check(c.beats >= 0 && c.beats <= 4096 && (c.mode != ClipMode::Stretch || c.beats >= 0.25),
          where + ": a stretch clip needs beats, how long its source lasts");
  }
}
void validateLanes(std::vector<Lane>& lanes, int tracks, int rows, const std::string& where) {
  check(lanes.size() <= kMaxLanes, where + ": too many automation lanes");
  std::set<std::string> targets;
  for (auto& lane : lanes) {
    if (const auto dot = lane.target.find('.'); lane.target.starts_with("track") && dot != lane.target.npos)
      needTrack(trackNumber(std::string_view(lane.target).substr(5, dot - 5)) - 1, tracks, where);
    check(label(lane.target) && !lane.target.empty() && targets.insert(lane.target).second,
          where + ": invalid or duplicate lane " + lane.target);
    const auto max = expressionKey(lane.target) ? expressionCapacity(rows) : static_cast<std::size_t>(rows * 8 + 1);
    check(lane.points.size() <= max, where + ": too many points for " + lane.target);
    for (const auto& p : lane.points)
      check(p.row >= 0 && p.row <= rows && std::isfinite(p.value), where + ": invalid point for " + lane.target);
    std::sort(lane.points.begin(), lane.points.end(), [](const Point& a, const Point& b) { return a.row < b.row; });
    for (std::size_t i = 1; i < lane.points.size(); ++i)
      check(lane.points[i].row > lane.points[i - 1].row, where + ": duplicate point for " + lane.target);
  }
}
}  // namespace

void requireTrack(int track, int count) {
  if (track < 0 || track >= count)
    throw std::invalid_argument("There is no track " + std::to_string(track + 1) + ": the song has " +
                                std::to_string(count));
}
FadeCurve fadeCurve(const std::string& name) {
  if (name == "linear") return FadeCurve::Linear;
  if (name == "smooth") return FadeCurve::Smooth;
  if (name == "power") return FadeCurve::Power;
  throw std::invalid_argument("Expected linear, smooth or power fade");
}
int Song::index(const std::string& id) const {
  for (std::size_t i = 0; i < patterns.size(); ++i)
    if (patterns[i].id == id) return static_cast<int>(i);
  return -1;
}
int Song::startRow(int orderIndex, int repeat) const {
  int row = 0;
  for (int i = 0; i <= orderIndex && i < static_cast<int>(order.size()); ++i) {
    const auto& entry = order[i];
    row += patterns.at(index(entry.pattern)).rows * (i == orderIndex ? repeat : entry.repeat);
  }
  return row;
}
int Song::totalRows() const {
  return startRow(static_cast<int>(order.size()));
}

std::string Song::newId() const {
  for (int n = 1;; ++n) {
    std::string id = (n < 10 ? "0" : "") + std::to_string(n);
    if (index(id) < 0) return id;
  }
}

void normalizeSong(Song& s) {
  if (auto error = midiRoutingError(s.midiOut)) throw std::invalid_argument(std::string("song.midi_out: ") + error);
  check(s.bpm >= 20 && s.bpm <= 400, "song.bpm must be 20..400");
  check(s.rowsPerBeat >= 1 && s.rowsPerBeat <= 24, "song.rows_per_beat must be 1..24");
  check(s.beatsPerBar >= 1 && s.beatsPerBar <= 16, "song.beats_per_bar must be 1..16");
  check(s.swing >= 0 && s.swing <= 0.75, "song.swing must be 0..0.75");
  check(!s.patterns.empty() && s.patterns.size() <= kMaxPatterns, "song needs 1..256 patterns");
  check(!s.order.empty() && s.order.size() <= kMaxOrders, "song needs 1..1024 order entries");
  for (const auto& n : s.groupNames) check(label(n, 48), "invalid group name");
  check(!s.names.empty() && s.names.size() <= kMaxTracks, "a song has 1 to 256 tracks");
  for (int t = s.trackCount(); t < kMaxTracks; ++t) s.midiOut.tracks[static_cast<std::size_t>(t)] = {};
  for (const auto& n : s.names) check(label(n, 48), "invalid track name");
  std::set<std::string> ids;
  std::vector<int> hits;
  for (auto& p : s.patterns) {
    check(!p.id.empty() && label(p.id, 32) && ids.insert(p.id).second, "invalid or duplicate pattern id: " + p.id);
    const auto where = "pattern " + p.id;
    check(label(p.name), where + ": invalid name");
    check(p.rows >= 1 && p.rows <= kMaxRows, where + ": length must be 1..512 rows");
    check(p.notes.size() <= static_cast<std::size_t>(p.rows * kMaxTracks * kMaxPoly), where + ": too many notes");
    int hitCount = 0;
    for (const auto& n : p.notes) {
      needTrack(n.track, s.trackCount(), where);
      check(n.track >= 0 && n.track < kMaxTracks && n.row >= 0 && n.row < p.rows && n.note >= -1 && n.note <= 127 &&
                n.velocity > 0 && n.velocity <= 127 && n.gate >= 0.001 && n.gate <= kMaxRows && n.delay >= 0 &&
                n.delay < 1 && n.chance >= 0 && n.chance <= 100 && n.ratchet >= 1 && n.ratchet <= 16,
            where + ": invalid note at row " + std::to_string(n.row) +
                " (check track, pitch, velocity, gate, delay, chance or ratchet)");
      hitCount += n.ratchet;
    }
    hits.push_back(hitCount);
    auto key = [](const Note& n) { return std::tie(n.row, n.track, n.delay, n.note); };
    std::sort(p.notes.begin(), p.notes.end(), [&](const Note& a, const Note& b) { return key(a) < key(b); });
    int poly = 0;
    const Note* last = nullptr;
    for (const auto& n : p.notes) {
      if (!last || last->row != n.row || last->track != n.track) poly = 0;
      check(++poly <= kMaxPoly, where + ": more than 16 notes in a cell");
      check(!last || key(*last) != key(n), where + ": duplicate onset at row " + std::to_string(n.row));
      last = &n;
    }
    validateLanes(p.lanes, s.trackCount(), p.rows, where);
    validateClips(p.clips, s.trackCount(), p.rows, kMaxRows, kMaxClips, where);
  }
  int rows = 0;
  int64_t triggers = 0, clips = static_cast<int64_t>(s.clips.size());
  for (const auto& e : s.order) {
    const int i = s.index(e.pattern);
    check(i >= 0, "order references missing pattern: " + e.pattern);
    check(e.repeat >= 1 && e.repeat <= 64 && e.transpose >= -48 && e.transpose <= 48 &&
              (e.bpm == 0 || (e.bpm >= 20 && e.bpm <= 400)) && label(e.label),
          "invalid order entry: " + e.pattern);
    rows += s.patterns[i].rows * e.repeat;
    triggers += hits[i] * e.repeat;
    clips += static_cast<int64_t>(s.patterns[i].clips.size()) * e.repeat;
    check(rows <= kMaxSongRows && triggers <= 1000000 && clips <= 32768, "expanded arrangement too large");
  }
  validateLanes(s.lanes, s.trackCount(), rows, "song");
  validateClips(s.clips, s.trackCount(), rows, kMaxSongRows, kMaxSongClips, "song");
  for (const auto& cue : s.cues) needTrack(cue.track, s.trackCount(), "cue " + cue.id);
  normalizeCues(s.cues, rows);
  if (!s.harmony.pads.empty()) savePadPage(s.harmony, padPage(s.harmony));
  validateHarmony(s.harmony);
}

float laneValue(const std::vector<Point>& points, double row, float fallback) {
  auto next = std::upper_bound(points.begin(), points.end(), row, [](double x, const Point& p) { return x < p.row; });
  if (next == points.begin()) return fallback;
  const auto& prev = *(next - 1);
  if (next == points.end() || prev.shape == Shape::Hold) return prev.value;
  double t = (row - prev.row) / (next->row - prev.row);
  if (prev.shape == Shape::Smooth) t *= t * (3 - 2 * t);
  return std::lerp(prev.value, next->value, static_cast<float>(t));
}
void putPoint(Lane& lane, Point point) {
  auto it = std::lower_bound(lane.points.begin(), lane.points.end(), point.row,
                             [](const Point& p, double x) { return p.row < x; });
  if (it != lane.points.end() && it->row == point.row)
    *it = point;
  else
    lane.points.insert(it, point);
}

namespace {
void expand(Pattern& p, const Chord& c, const Voiced& v, int track, int row, int transpose) {
  for (const auto& hit : playChord(c, v)) {
    const int note = hit.pitch - transpose;
    check(note >= 0 && note <= 127, "Section transpose would put a note outside MIDI range");
    p.notes.push_back({row + hit.row, track, note, hit.velocity, hit.gate, hit.delay});
  }
}

std::vector<Pattern> expandDraft(const Harmony& h, int track, int first = 0) {
  validateHarmony(h);
  check(track >= 0 && track < kMaxTracks, "Invalid track");
  check(first >= 0 && first < static_cast<int>(h.draft.size()), "Add a chord first");
  const auto voices = voiceDraft(h);
  std::vector<Pattern> result;
  for (std::size_t i = static_cast<std::size_t>(first); i < voices.size(); ++i) {
    const auto& c = h.draft[i];
    if (result.empty() || result.back().rows + c.rows > kMaxRows) {
      auto& p = result.emplace_back();
      p.rows = 0;
      p.name = "Chord draft";
    }
    auto& p = result.back();
    expand(p, c, voices[i], track, p.rows, 0);
    p.rows += c.rows;
  }
  return result;
}
}  // namespace

void writeDraft(Song& song, int pattern, int track, int row, bool replace, int transpose) {
  const auto& h = song.harmony;
  validateHarmony(h);
  check(!h.draft.empty(), "Add a chord first");
  check(track >= 0 && track < kMaxTracks && row >= 0, "Invalid destination");
  auto& p = song.patterns.at(pattern);
  int length = 0;
  for (const auto& c : h.draft) length += c.rows;
  check(row <= kMaxRows - length, "Draft would go past row 511");
  auto inRange = [&](const Note& n) { return n.track == track && n.row >= row && n.row < row + length; };
  check(replace || std::none_of(p.notes.begin(), p.notes.end(), inRange), "Destination contains notes");
  const auto voices = voiceDraft(h);
  Pattern staged;
  int cursor = row;
  for (std::size_t i = 0; i < voices.size(); ++i) {
    expand(staged, h.draft[i], voices[i], track, cursor, transpose);
    cursor += h.draft[i].rows;
  }
  if (replace) std::erase_if(p.notes, inRange);
  p.rows = std::max(p.rows, row + length);
  p.notes.insert(p.notes.end(), staged.notes.begin(), staged.notes.end());
}

int insertDraft(Song& song, int afterOrder, int track) {
  auto expanded = expandDraft(song.harmony, track);
  const auto tempo = song.order.at(afterOrder).bpm;
  check(song.patterns.size() + expanded.size() <= kMaxPatterns, "Pattern limit reached");
  check(song.order.size() + expanded.size() <= kMaxOrders, "Order limit reached");
  int rowCount = song.totalRows();
  for (const auto& p : expanded) rowCount += p.rows;
  check(rowCount <= kMaxSongRows, "Song length limit reached");
  int count = 0;
  for (auto& p : expanded) {
    p.id = song.newId();
    ++count;
    if (expanded.size() > 1) p.name += " " + std::to_string(count);
    song.order.insert(song.order.begin() + afterOrder + count, Order{p.id, "", 1, 0, tempo});
    song.patterns.push_back(std::move(p));
  }
  return count;
}

Song previewDraft(const Song& source, int order, int track, const Chord* choice, int slot) {
  const auto& h = source.harmony;
  const auto tempo = source.order.at(order).bpm;
  auto temp = Song::scratch();
  temp.bpm = tempo > 0 ? tempo : source.bpm;
  temp.rowsPerBeat = source.rowsPerBeat;
  temp.beatsPerBar = source.beatsPerBar;
  temp.swing = source.swing;
  if (choice) {
    const auto voices = voiceDraft(h);
    if (slot < 0) slot = static_cast<int>(voices.size());
    std::span<const int> previous;
    if (slot > 0) previous = voices.at(slot - 1).pitches;
    auto& p = temp.patterns.front();
    p.rows = choice->rows;
    expand(p, *choice, voiceChord(h, *choice, previous), track, 0, 0);
  } else {
    temp.patterns = expandDraft(h, track, slot == -1 ? 0 : slot);
    temp.order.clear();
    int id = 0;
    for (auto& p : temp.patterns) {
      p.id = std::to_string(++id);
      temp.order.push_back(Order{p.id, "", 1, 0, 0});
    }
  }
  normalizeSong(temp);
  return temp;
}
}  // namespace ion
