#include "studio/pattern_pool.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

#include "studio/scenes.h"

namespace ion {
namespace {
int strip(const Lane& lane) {
  for (int i = 0; i < kTrackCount; ++i)
    if (lane.target.starts_with(scopeKey(i) + ".")) return i;
  return -1;
}

const Pattern& find(const Song& song, const std::string& id) {
  int index = song.index(id);
  if (index < 0) throw std::invalid_argument("Unknown pattern " + id);
  return song.patterns[index];
}

void remove(Pattern& p, PatternTracks tracks) {
  std::erase_if(p.notes, [&](const auto& n) { return tracks[n.track]; });
  std::erase_if(p.clips, [&](const auto& c) { return tracks[c.track]; });
  std::erase_if(p.lanes, [&](const auto& lane) {
    const int tr = strip(lane);
    return tr >= 0 && tracks[tr];
  });
}

// Each selected track is replaced as a unit, including cuts and its own
// pattern automation. A group, return or master curve belongs to the
// destination even when every instrument track is marked.
void layers(Pattern& target, const Pattern& source, PatternTracks tracks, bool fit) {
  if (tracks.none()) throw std::invalid_argument("Mark at least one track");
  if (!fit && source.rows > target.rows)
    throw std::invalid_argument("Source is longer than the destination · choose Fit or a longer pattern");
  remove(target, tracks);
  const bool scale = fit && source.rows != target.rows;
  auto rows = [&](double row) {
    if (!scale) return row;
    return row * target.rows / source.rows;
  };
  for (auto n : source.notes) {
    if (!tracks[n.track]) continue;
    if (scale) {
      // A ratchet spans its original cell, not the entire note gate. Keep
      // the subdivision count attached to the mapped attack's new cell.
      double at = std::min(rows(n.row + n.delay), std::nextafter(static_cast<double>(target.rows), 0.));
      n.row = static_cast<int>(at);
      n.delay = at - n.row;
      n.gate = rows(n.gate);
      if (n.gate < .001 || n.gate > kMaxRows)
        throw std::invalid_argument("Scaled gate outside tracker range · shorten or lengthen the source gate");
    }
    target.notes.push_back(n);
  }
  for (auto c : source.clips) {
    if (!tracks[c.track]) continue;
    if (source.rows != target.rows) {
      // A source pattern boundary implicitly crops playback, even when
      // data extends past the last row. Moving it must not reveal that tail.
      c.length = std::min(c.length, source.rows - c.row);
      c.trimOut = std::clamp(source.rows - c.row - c.length, 0., c.trimOut);
      c.carryOut = std::min(c.carryOut, c.trimOut);
    }
    if (scale) {
      c.row = std::min(rows(c.row), std::nextafter(static_cast<double>(target.rows), 0.));
      c.length = rows(c.length);
      c.trimIn = rows(c.trimIn);
      c.trimOut = rows(c.trimOut);
      c.carryIn = rows(c.carryIn);
      c.carryOut = rows(c.carryOut);
    }
    target.clips.push_back(std::move(c));
  }
  for (const auto& lane : source.lanes) {
    const int tr = strip(lane);
    if (tr < 0 || !tracks[tr]) continue;
    auto& added = target.lanes.emplace_back(lane);
    if (scale)
      for (auto& p : added.points) p.row = rows(p.row);
  }
}

// Split the target order without allocating a spare pattern. A link change
// is still possible when all 256 pattern slots are occupied.
int split(Song& song, int index, int repeat) {
  const auto section = song.order[index];
  if (repeat < 0 || repeat >= section.repeat) throw std::invalid_argument("Repetition outside destination section");
  int rest = section.repeat - repeat - 1;
  if (section.repeat == 1) return index;
  int extra = (repeat > 0) + (rest > 0);
  if (static_cast<int>(song.order.size()) + extra > kMaxOrders)
    throw std::invalid_argument("Order limit reached while splitting repetition");
  std::vector<Order> parts;
  auto add = [&](int count) {
    if (!count) return;
    parts.push_back(section);
    parts.back().repeat = count;
  };
  add(repeat);
  add(1);
  add(rest);
  auto pos = song.order.erase(song.order.begin() + index);
  song.order.insert(pos, parts.begin(), parts.end());
  return index + (repeat > 0);
}

void retime(Song& next, int index, const std::string& id, RetimeReport& result, bool ripple) {
  const int prior = find(next, next.order[index].pattern).rows;
  const int after = find(next, id).rows;
  if (ripple && prior != after && (!next.lanes.empty() || !next.cues.empty() || !next.clips.empty())) {
    // followSections needs only order, pattern lengths and global points.
    // Avoid duplicating every note and clip of a large arrangement.
    Song grid;
    grid.order = next.order;
    grid.lanes = std::move(next.lanes);
    grid.cues = std::move(next.cues);
    grid.clips = std::move(next.clips);
    grid.patterns.clear();
    for (const auto& p : next.patterns) grid.patterns.push_back({p.id, p.name, p.rows, {}, {}, {}});
    next.order[index].pattern = id;
    result = followSections(grid, next);
  } else
    next.order[index].pattern = id;
}
}  // namespace

std::vector<PatternInventory> inventory(const Song& song) {
  std::vector<PatternInventory> result(song.patterns.size());
  for (int i = 0; i < static_cast<int>(song.order.size()); ++i) {
    auto& item = result.at(song.index(song.order[i].pattern));
    item.sections.push_back(i);
    item.uses += song.order[i].repeat;
  }
  for (std::size_t i = 0; i < song.patterns.size(); ++i) {
    const auto& p = song.patterns[i];
    auto& t = result[i].tracks;
    for (const auto& n : p.notes) ++(n.note < 0 ? t[n.track].cuts : t[n.track].notes);
    for (const auto& c : p.clips) ++t[c.track].clips;
    for (const auto& l : p.lanes)
      if (auto tr = strip(l); tr >= 0) ++t[tr].lanes;
  }
  return result;
}

Song soloPattern(const Song& song, const std::string& id, PatternTracks tracks) {
  Song preview;
  preview.bpm = song.bpm;
  preview.rowsPerBeat = song.rowsPerBeat;
  preview.beatsPerBar = song.beatsPerBar;
  preview.swing = song.swing;
  preview.seed = song.seed;
  preview.chase = song.chase;
  preview.names = song.names;
  preview.groupNames = song.groupNames;
  preview.patterns[0] = find(song, id);
  if (tracks.any()) remove(preview.patterns[0], ~tracks);
  preview.order[0].pattern = id;
  normalizeSong(preview);
  return preview;
}

PlacedPattern placePattern(const Song& before, const PlacePattern& spec) {
  const auto& source = find(before, spec.source);
  if (spec.action != PlacePattern::Layers && (spec.tracks.any() || spec.fit))
    throw std::invalid_argument("Track selection and fit require a layer replacement");
  if (spec.action == PlacePattern::RemoveUnused) {
    if (!spec.copy.empty() || spec.index || spec.repeat)
      throw std::invalid_argument("Remove unused takes only a source pattern");
    for (const auto& entry : before.order)
      if (entry.pattern == spec.source) throw std::invalid_argument("This pattern is still in the arrangement");
    PlacedPattern result{before, -1, {}};
    result.song.patterns.erase(result.song.patterns.begin() + before.index(spec.source));
    normalizeSong(result.song);
    return result;
  }
  const int orders = static_cast<int>(before.order.size());
  if (spec.action == PlacePattern::Insert) {
    if (spec.index < 0 || spec.index > orders || spec.repeat != 0)
      throw std::invalid_argument("Choose a valid insertion point");
    if (orders >= kMaxOrders) throw std::invalid_argument("Order limit reached");
  } else if (spec.index < 0 || spec.index >= orders || spec.repeat < 0 ||
             spec.repeat >= before.order[spec.index].repeat)
    throw std::invalid_argument("Choose a valid destination section and repetition");
  if (spec.action == PlacePattern::Layers && spec.copy.empty())
    throw std::invalid_argument("Choose a fresh pattern ID for the combined tracks");
  const auto& id = spec.copy.empty() ? spec.source : spec.copy;
  PlacedPattern result{before, spec.index, {}};
  auto& next = result.song;
  if (!spec.copy.empty()) {
    if (before.patterns.size() >= kMaxPatterns) throw std::invalid_argument("Pattern limit reached");
    if (before.index(spec.copy) >= 0) throw std::invalid_argument("Pattern ID already in use");
    bool combine = spec.action == PlacePattern::Layers;
    auto p = combine ? find(before, before.order[spec.index].pattern) : source;
    if (combine) layers(p, source, spec.tracks, spec.fit);
    p.id = spec.copy;
    if (p.name.size() <= 91) p.name += combine ? " mix" : " copy";
    next.patterns.push_back(std::move(p));
  }
  if (spec.action == PlacePattern::Insert) {
    next.order.insert(next.order.begin() + spec.index, Order{id, {}});
    if (spec.ripple) result.automation = followSections(before, next, {SectionEdit::Insert, spec.index, 1});
  } else if (id != before.order[spec.index].pattern) {
    result.index = split(next, spec.index, spec.repeat);
    retime(next, result.index, id, result.automation, spec.ripple);
  }
  normalizeSong(next);
  return result;
}

PlacedPattern buildScenes(const Song& before, const ScenePlan& plan) {
  if (plan.order < 0 || plan.order >= static_cast<int>(before.order.size()))
    throw std::invalid_argument("Choose a source section");
  if (plan.items.empty() || plan.items.size() > kMaxScenes) throw std::invalid_argument("Choose 1..32 scenes");
  const auto& sourceOrder = before.order[plan.order];
  if (plan.after && plan.occurrence != 0) throw std::invalid_argument("An insertion follows the entire section");
  const auto& source = find(before, sourceOrder.pattern);
  PlacedPattern result;
  auto& song = result.song;
  song = before;
  result.index = plan.after ? plan.order + 1 : split(song, plan.order, plan.occurrence);
  const int insert = result.index + (plan.after ? 0 : 1);
  const int extra = static_cast<int>(plan.items.size()) - (plan.after ? 0 : 1);
  if (static_cast<int>(song.order.size()) + extra > kMaxOrders)
    throw std::invalid_argument("Too many sections for this arrangement");

  // Splitting the order does not change absolute time. Use this equivalent
  // grid to map points after the selected pass to the end of the new run.
  Song grid;
  const bool follow = plan.ripple && (!song.lanes.empty() || !song.cues.empty() || !song.clips.empty());
  if (follow) {
    grid.order = song.order;
    grid.lanes = std::move(song.lanes);
    grid.cues = std::move(song.cues);
    grid.clips = std::move(song.clips);
    grid.patterns.clear();
    for (const auto& p : song.patterns) grid.patterns.push_back({p.id, p.name, p.rows, {}, {}, {}});
  }
  PatternTracks used;
  for (const auto& n : source.notes) used.set(n.track);
  for (const auto& clip : source.clips) used.set(clip.track);
  for (const auto& lane : source.lanes)
    if (int track = strip(lane); track >= 0) used.set(track);

  std::map<unsigned long, std::string> links = {{used.to_ulong(), source.id}};
  auto material = [&](const Scene& item) {
    const auto selection = (item.tracks & used).to_ulong();
    const bool reuse = plan.link && item.copy.empty();
    if (reuse && links.contains(selection)) return links.at(selection);
    if (song.patterns.size() >= kMaxPatterns)
      throw std::invalid_argument("Pattern pool is full · link matching scenes or free some patterns");
    const auto id = item.copy.empty() ? song.newId() : item.copy;
    if (song.index(id) >= 0) throw std::invalid_argument("Pattern already exists: " + id);
    auto& pattern = song.patterns.emplace_back(source);
    pattern.id = id;
    pattern.name = item.label.empty() ? "Pattern " + id : item.label;
    remove(pattern, ~item.tracks);
    if (reuse) links.emplace(selection, id);
    return id;
  };
  std::vector<Order> added;
  for (const auto& item : plan.items) {
    if (item.repeat < 1 || item.repeat > 64) throw std::invalid_argument("Choose 1..64 repeats per scene");
    added.push_back({material(item), item.label, item.repeat, sourceOrder.transpose, sourceOrder.bpm});
  }
  if (!plan.after) song.order.erase(song.order.begin() + result.index);
  song.order.insert(song.order.begin() + result.index, added.begin(), added.end());
  if (follow) {
    const auto edit = extra ? SectionEdit{SectionEdit::Insert, insert, extra} : SectionEdit{};
    result.automation = followSections(grid, song, edit);
  }
  normalizeSong(song);
  return result;
}
}  // namespace ion
