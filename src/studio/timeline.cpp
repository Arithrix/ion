#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>

#include "engine/engine.h"
#include "studio/note_chance.h"
#include "studio/timing.h"

namespace ion {
int64_t Timeline::frameAt(double row) const noexcept {
  if (row <= 0) return 0;
  if (row >= count()) return duration();
  const int i = static_cast<int>(row);
  return rows[i].frame + std::llround((row - i) * static_cast<double>(rows[i + 1].frame - rows[i].frame));
}
int Timeline::rowIndex(int64_t frame) const noexcept {
  auto it = std::upper_bound(rows.begin(), rows.end(), frame, [](int64_t f, const auto& r) { return f < r.frame; });
  return std::clamp(static_cast<int>(it - rows.begin()) - 1, 0, count() - 1);
}
double Timeline::rowAt(int64_t frame) const noexcept {
  const int i = rowIndex(frame);
  return i +
         std::clamp(static_cast<double>(frame - rows[i].frame) / static_cast<double>(rows[i + 1].frame - rows[i].frame),
                    0., 1.);
}
double Timeline::tickAt(int64_t frame) const noexcept {
  if (frame <= 0) return 0;
  if (frame >= duration()) return ticks();
  const int i = rowIndex(frame);
  const auto& a = rows[i];
  const auto& b = rows[i + 1];
  const double perFrame = (b.tick - a.tick) / static_cast<double>(b.frame - a.frame);
  const double tick = a.tick + static_cast<double>(frame - a.frame) * perFrame;
  // Round-trip a.clock -> integer audio frame -> a.clock. Without this, an
  // event intended for a pulse might slide into the previous pulse's window.
  const double integral = std::round(tick);
  return std::abs(integral - tick) <= 0.50001 * perFrame ? integral : tick;
}

int64_t Timeline::frameAtTick(double tick) const noexcept {
  if (tick <= 0) return 0;
  if (tick >= ticks()) return duration();
  const auto it = std::upper_bound(rows.begin(), rows.end(), tick, [](double x, const auto& r) { return x < r.tick; });
  const auto& a = *(it - 1);
  const auto& b = *it;
  const double f = (tick - a.tick) / (b.tick - a.tick);
  return a.frame + std::llround(f * static_cast<double>(b.frame - a.frame));
}

std::size_t Timeline::eventIndex(int64_t frame) const noexcept {
  return static_cast<std::size_t>(
      std::lower_bound(events.begin(), events.end(), frame, [](const Trigger& e, int64_t f) { return e.frame < f; }) -
      events.begin());
}

std::size_t Timeline::heldBefore(int64_t frame, HeldAttacks& out) const noexcept {
  if (frame <= 0 || frame >= duration()) return 0;
  std::size_t count = 0;
  for (const auto& run : gateRuns) {
    auto begin = attacks.begin() + run.begin;
    auto it = std::lower_bound(begin, attacks.begin() + run.end, frame,
                               [&](uint32_t index, int64_t pos) { return events[index].frame < pos; });
    if (it == begin) continue;
    auto prior = *--it;
    if (events[prior].until > frame) out[count++] = prior;
  }
  // Preserve chronological attack order (also breaks ties for mono,
  // voice stealing and per-track envelopes).
  std::sort(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(count));
  return count;
}

namespace {
bool eventOrder(const Trigger& a, const Trigger& b) {
  return std::tie(a.frame, a.velocity) < std::tie(b.frame, b.velocity);
}
void emitNote(Timeline& t, const Note& n, int first, int pitch, int index = -1) {
  const double at = first + n.row + n.delay;
  // A late fractional onset can round onto the next row, even across a
  // pattern boundary. Keep it in its own cell at the final sample.
  const auto last = t.rows[first + n.row + 1].frame - 1;
  if (pitch < 0) {
    t.events.push_back({std::min(t.frameAt(at), last), -1, n.track, -1, 0, 0, index});
    return;
  }
  const double step = (1. - n.delay) / n.ratchet;
  int64_t previous = -1;
  for (int r = 0; r < n.ratchet; ++r) {
    const double pos = at + r * step;
    const auto on = std::min(t.frameAt(pos), last);
    if (on == previous) continue;  // two ratchet hits collapsed to one sample
    previous = on;
    const auto off = std::max(on + 1, t.frameAt(pos + (n.ratchet == 1 ? n.gate : std::min(n.gate, step))));
    t.events.push_back({on, on, n.track, pitch, n.velocity, off, index, r});
    t.events.push_back({off, on, n.track, pitch, 0});
  }
}

// Resolve actual key ownership once on the control thread. An earlier cut
// or retrigger ends the old attack even when its explicit gate was longer.
// These bounds are shared by live edit reconciliation and timeline queries.
void endGates(Timeline& t) {
  std::array<std::array<Trigger*, 128>, kMaxTracks> held{};
  auto close = [](Trigger*& active, int64_t frame, ReleaseCause reason) {
    if (active && frame < active->until) {
      active->until = frame;
      active->release = reason;
    }
    active = nullptr;
  };
  for (auto& event : t.events) {
    auto& track = held[event.track];
    if (event.note < 0) {
      for (auto& key : track) close(key, event.frame, ReleaseCause::Cut);
    } else if (event.velocity) {
      auto& key = track[event.note];
      close(key, event.frame, ReleaseCause::Retrigger);
      if (event.until >= t.duration()) {
        event.until = t.duration();
        event.release = ReleaseCause::End;
      }
      key = &event;
    } else {
      auto& key = track[event.note];
      if (key && key->frame == event.onset) key = nullptr;
    }
  }
  std::array<uint32_t, kMaxTracks * 128> size{}, offset{};
  auto key = [](const Trigger& e) { return e.track * 128 + e.note; };
  for (const auto& e : t.events)
    if (e.velocity && e.until > e.frame + 1) ++size[key(e)];
  uint32_t total = 0;
  t.gateRuns.clear();
  for (std::size_t i = 0; i < size.size(); ++i) {
    if (!size[i]) continue;
    offset[i] = total;
    t.gateRuns.push_back({total, total + size[i]});
    total += size[i];
  }
  t.attacks.resize(total);
  for (uint32_t i = 0; i < t.events.size(); ++i) {
    const auto& e = t.events[i];
    if (e.velocity && e.until > e.frame + 1) t.attacks[offset[key(e)]++] = i;
  }
}
}  // namespace

void Timeline::overlayDraft(const Song& draft, int first, int track) {
  if (first < 0 || first >= count() || track < 0 || track >= kMaxTracks)
    throw std::invalid_argument("Invalid preview position");
  const int last = first + draft.totalRows();
  if (last > count()) {
    // Let a long draft finish at the last tempo without repeating an unrelated
    // section or carrying its local automation beyond the end of the song.
    const int start = count();
    const auto sentinel = rows.back();
    const double unit = 60. * kSampleRate / (sentinel.bpm * rowsPerBeat);
    const int blank = static_cast<int>(local.size());
    local.emplace_back();
    rows.pop_back();
    for (int i = start; i <= last; ++i) {
      const double phase = i - start + ((i - start) % 2 && i < last ? draft.swing : 0.);
      double tick = sentinel.tick + 24. * phase / rowsPerBeat;
      rows.push_back({sentinel.frame + std::llround(unit * phase), sentinel.order, sentinel.repeat, blank, i - start,
                      start, last, sentinel.bpm, tick});
    }
  }
  // Keep held attacks on other strips for note chase into a draft audition.
  // The entire audition strip is replaced, including prior releases.
  const auto lo = frameAt(first), hi = frameAt(last);
  std::erase_if(events, [&](const Trigger& e) {
    return e.track == track || (e.frame < lo && (!e.velocity || e.until <= lo)) || e.frame >= hi;
  });
  // The draft takes the place of a frozen track's recording, too.
  if (std::find(frozen.begin(), frozen.end(), track) != frozen.end())
    for (auto& region : regions)
      if (region.track == track && region.index < 0) region.gain = 0;
  const auto existing = events.size();
  int at = first;
  for (const auto& o : draft.order) {
    const auto& pattern = draft.patterns.at(draft.index(o.pattern));
    for (int repeat = 0; repeat < o.repeat; ++repeat) {
      for (const auto& note : pattern.notes) {
        if (note.track != track) throw std::invalid_argument("Mismatched preview strip");
        emitNote(*this, note, at, note.note);
      }
      at += pattern.rows;
    }
  }
  const auto split = events.begin() + static_cast<std::ptrdiff_t>(existing);
  std::stable_sort(split, events.end(), eventOrder);
  std::inplace_merge(events.begin(), split, events.end(), eventOrder);
  endGates(*this);
}

std::unique_ptr<Timeline> compileTiming(const Song& song) {
  auto result = std::make_unique<Timeline>();
  auto& t = *result;
  t.rowsPerBeat = song.rowsPerBeat;
  t.beatsPerBar = song.beatsPerBar;
  t.chase = song.chase;
  double cursor = 0;
  int global = 0;
  for (int i = 0; i < static_cast<int>(song.order.size()); ++i) {
    const auto& entry = song.order[i];
    const int index = song.index(entry.pattern);
    const auto& p = song.patterns.at(index);
    const double bpm = entry.bpm > 0 ? entry.bpm : song.bpm;
    const double unit = 60. * kSampleRate / (bpm * song.rowsPerBeat);
    for (int r = 0; r < entry.repeat; ++r) {
      for (int j = 0; j < p.rows; ++j) {
        const double tick = 24.0 * (global + j + (j % 2 ? song.swing : 0.0)) / song.rowsPerBeat;
        t.rows.push_back({std::llround(cursor), i, r, index, j, global, global + p.rows, bpm, tick});
        const double groove = j % 2 ? -song.swing : j + 1 < p.rows ? song.swing : 0.;
        cursor += unit * (1 + groove);
      }
      global += p.rows;
    }
  }
  if (t.rows.empty()) throw std::invalid_argument("An arrangement needs at least one row");
  t.rows.push_back(t.rows.back());
  t.rows.back().frame = std::llround(cursor);
  t.rows.back().tick = 24.0 * global / song.rowsPerBeat;
  return result;
}

std::unique_ptr<Timeline> compileTimeline(const Song& song, const TargetLookup& target, const ClipLookup& clip,
                                          const std::vector<FrozenTrack>& frozen) {
  auto result = compileTiming(song);
  auto& t = *result;
  const int global = t.count();
  auto warn = [&](const std::string& message) {
    if (t.warnings.size() < 128 && std::find(t.warnings.begin(), t.warnings.end(), message) == t.warnings.end())
      t.warnings.push_back(message);
  };
  auto lanes = [&](const std::vector<Lane>& source) {
    std::vector<PlaybackLane> out;
    for (const auto& l : source) {
      if (!l.enabled || l.points.empty()) continue;
      auto resolved = target ? target(l.target) : std::nullopt;
      if (!resolved || !resolved->second) {
        warn("Unresolved automation: " + l.target);
        continue;
      }
      const auto* pi = resolved->second;
      auto& lane = out.emplace_back(PlaybackLane{resolved->first, pi, l.points});
      for (auto& p : lane.points) {
        const auto value = clampValue(*pi, p.value);
        if (value != p.value) warn("Automation outside range: " + l.target);
        p.value = value;
        if (pi->curve == Curve::Toggle || pi->curve == Curve::Choice) p.shape = Shape::Hold;
      }
    }
    return out;
  };
  // The clip and the audio it plays: a Stretch clip loops its remade copy, once that's ready.
  auto audible = [&](const Clip& c, double bpm) {
    std::pair<Clip, std::shared_ptr<const Sample>> out{c, clip ? clip(c.file) : nullptr};
    if (c.mode != ClipMode::Stretch || !out.second) return out;
    if (const auto copy = stretchCopy(c, bpm, *out.second))
      if (auto remade = clip(copy->name)) {
        out.second = std::move(remade);
        out.first.mode = ClipMode::Loop;
        out.first.offset = out.first.span = 0;
        out.first.pitch = 0;
      }
    return out;
  };
  // A frozen track's notes and clips are in its recording, which plays from the first row to the last.
  std::vector<bool> still(kMaxTracks);
  for (const auto& f : frozen) {
    auto sample = clip ? clip(f.file) : nullptr;
    if (!sample) continue;
    Clip whole;
    whole.file = f.file;
    whole.track = f.track;
    whole.length = global;
    whole.fadeIn = whole.fadeOut = 0;
    auto region = clipRegion(t, -1, whole, std::move(sample), &t.clockRegions);
    if (!region) continue;
    t.regions.push_back(std::move(*region));
    t.frozen.push_back(f.track);
    still[static_cast<std::size_t>(f.track)] = true;
  }
  t.lanes = lanes(song.lanes);
  for (const auto& p : song.patterns) t.local.push_back(lanes(p.lanes));
  for (int first = 0; first < global; first = t.rows[first].end) {
    const auto& row = t.rows[first];
    const auto& entry = song.order[row.order];
    const auto& p = song.patterns[row.pattern];
    for (std::size_t index = 0; index < p.notes.size(); ++index) {
      const auto& n = p.notes[index];
      if (still[static_cast<std::size_t>(n.track)] || !passesChance(song.seed, first, n)) continue;
      const int pitch = n.note < 0 ? -1 : n.note + entry.transpose;
      if (n.note >= 0 && (pitch < 0 || pitch > 127)) {
        warn("Skipped out-of-range transposition in " + p.id);
        continue;
      }
      emitNote(t, n, first, pitch, static_cast<int>(index));
    }
    for (std::size_t index = 0; index < p.clips.size(); ++index) {
      if (still[static_cast<std::size_t>(p.clips[index].track)]) continue;
      auto [c, sample] = audible(p.clips[index], row.bpm);
      if (!sample) {
        warn("Unavailable clip: " + c.file);
        continue;
      }
      if (auto region = clipRegion(t, first, c, std::move(sample), &t.clockRegions)) {
        region->index = static_cast<int>(index);
        t.regions.push_back(std::move(*region));
      } else
        warn("Empty source or clip window: " + c.file);
    }
  }
  for (std::size_t i = 0; i < song.clips.size(); ++i) {
    if (still[static_cast<std::size_t>(song.clips[i].track)]) continue;
    auto [c, sample] = audible(song.clips[i], t.rows[std::clamp(static_cast<int>(song.clips[i].row), 0, global - 1)].bpm);
    if (!sample) {
      warn("Unavailable clip: " + c.file);
      continue;
    }
    if (auto region = clipRegion(t, -1, c, std::move(sample), &t.clockRegions)) {
      region->index = static_cast<int>(i);
      t.regions.push_back(std::move(*region));
    } else
      warn("Empty source or clip window: " + c.file);
  }
  std::stable_sort(t.events.begin(), t.events.end(), eventOrder);
  std::sort(t.clockRegions.begin(), t.clockRegions.end(),
            [](const auto& a, const auto& b) { return a.start < b.start; });
  std::stable_sort(t.regions.begin(), t.regions.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
  for (std::size_t i = 0; i < t.regions.size(); ++i)
    if (t.regions[i].songClip) t.songRegions.push_back(static_cast<uint32_t>(i));
  for (std::size_t i = 0; i < t.clockRegions.size(); ++i) {
    const auto& c = t.clockRegions[i];
    if (!c.source.songClip) continue;
    t.songClockRegions.push_back(static_cast<uint32_t>(i));
    t.clockPins.push_back(c.origin);
    t.clockPins.push_back(c.fadeStart);
  }
  std::sort(t.clockPins.begin(), t.clockPins.end());
  t.clockPins.erase(std::unique(t.clockPins.begin(), t.clockPins.end()), t.clockPins.end());
  auto pin = [&](double pos) {
    return static_cast<int>(std::lower_bound(t.clockPins.begin(), t.clockPins.end(), pos) - t.clockPins.begin());
  };
  for (auto i : t.songClockRegions) {
    auto& c = t.clockRegions[i];
    c.originPin = pin(c.origin);
    c.fadePin = pin(c.fadeStart);
  }
  endGates(t);
  return result;
}
}  // namespace ion
