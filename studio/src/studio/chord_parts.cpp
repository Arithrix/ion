#include "studio/chord_parts.h"

#include <algorithm>
#include <stdexcept>

#include "project/session.h"
#include "studio/arrange.h"
#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "studio/setup.h"

namespace ion {
namespace {
void check(bool ok, const std::string& why) {
  if (!ok) throw std::invalid_argument(why);
}
template <class List>
int position(const List& list, std::string_view value) {
  const auto it = std::find(list.begin(), list.end(), value);
  check(it != list.end(), "Unknown part option: " + std::string(value));
  return static_cast<int>(it - list.begin());
}
void validate(const ChordPart& p) {
  position(kPartPicks, p.pick);
  position(kPartStyles, p.play);
  check(p.octave >= -3 && p.octave <= 3, "Part octave must be -3..3");
  check(p.accent >= -126 && p.accent <= 126, "Part accent must be -126..126");
  check(p.step >= 1 && p.step <= 32, "Part step must be 1..32 rows");
  check((p.pick == "voices") == !p.voices.empty(), "Choose voice positions only for pick voices");
  int last = 0;
  for (auto n : p.voices) {
    check(n > last && n <= kMaxPlayVoices, "Use increasing distinct voice positions 1..13");
    last = n;
  }
}
bool accepts(const ChordPart& p, int index, int count) {
  if (p.pick == "all") return true;
  if (p.pick == "bass" || p.pick == "low") return index == 0;
  if (p.pick == "upper") return index > 0;
  if (p.pick == "high") return index + 1 == count;
  if (p.pick == "inner") return index > 0 && index + 1 < count;
  if (p.pick == "edges") return index == 0 || index + 1 == count;
  if (p.pick == "odd") return index % 2 == 0;
  if (p.pick == "even") return index % 2 == 1;
  return p.pick == "voices" && std::binary_search(p.voices.begin(), p.voices.end(), index + 1);
}
int shift(const ChordPart& part, int pitch, int track, int slot) {
  if (part.pick == "bass") pitch = 36 + pitch % 12;
  int result = pitch + part.octave * 12;
  if (result < 0 || result > 127)
    throw std::invalid_argument("Track " + std::to_string(track + 1) + " · slot " + std::to_string(slot + 1) +
                                " outside MIDI range · adjust octave");
  return result;
}
void appendPart(PartScore& score, int t, const Chord& chord, const Voiced& voice, const std::vector<ChordHit>& original,
                const ChordPart& part) {
  auto& slot = score.slots.back();
  auto& p = score.isolated.patterns.back();
  auto& stats = score.stats[t];
  auto& chosen = slot.keys[t];
  for (int i = 0; i < static_cast<int>(voice.pitches.size()); ++i)
    if (accepts(part, i, static_cast<int>(voice.pitches.size())))
      chosen.push_back(shift(part, voice.pitches[i], t, slot.index));
  if (chosen.empty()) return;  // Inner voices or a numbered voice may be absent.
  int last = -1, simultaneous = 0;
  auto emit = [&](const ChordHit& hit, int pitch) {
    if (++score.notes > 1000000)
      throw std::invalid_argument("Too many attacks · increase the step or select fewer slots");
    int level = std::clamp(hit.velocity + part.accent, 1, 127);
    p.notes.push_back({p.rows + hit.row, t, pitch, level, hit.gate, hit.delay});
    if (last != hit.row) {
      simultaneous = 0;
      last = hit.row;
    }
    ++stats.notes;
    stats.low = std::min(stats.low, pitch);
    stats.high = std::max(stats.high, pitch);
    stats.peak = std::max(stats.peak, ++simultaneous);
  };
  if (part.play == "draft") {
    // Filter the completed performance, preserving timing and ties. In
    // particular, splitting and rejoining a strummed chord changes nothing.
    for (const auto& hit : original) {
      auto i = std::find(voice.pitches.begin(), voice.pitches.end(), hit.pitch);
      if (i != voice.pitches.end() &&
          accepts(part, static_cast<int>(i - voice.pitches.begin()), static_cast<int>(voice.pitches.size())))
        emit(hit, shift(part, hit.pitch, t, slot.index));
    }
  } else {
    Chord local = chord;
    local.play = {part.play, part.step, {}};
    Voiced notes;
    notes.pitches = chosen;
    for (const auto& hit : playChord(local, notes)) emit(hit, hit.pitch);
  }
  if (last >= 0)
    ++stats.slots;
  else
    chosen.clear();
}
}  // namespace

std::string_view partLabel(std::string_view pick) {
  constexpr std::array<std::string_view, kPartPicks.size()> names{
      "Off", "All", "Lowest", "Bass C1", "Upper", "Highest", "Inner", "Edges", "Odd", "Even", "Voices"};
  return names.at(position(kPartPicks, pick));
}
std::string_view layoutLabel(std::string_view id) {
  constexpr std::array<std::string_view, kPartLayouts.size()> names{"Single", "Split", "Trio",  "Layers",
                                                                    "Roll",   "Weave", "Divide"};
  return names.at(position(kPartLayouts, id));
}
PartPlan presetParts(const Session& s, int track, std::string_view layout) {
  position(kPartLayouts, layout);
  check(track >= 0 && track < kTrackCount, "Choose a primary track");
  const auto state = setupOccupancy(s);
  auto eligible = [&](int t) { return s.track(t).engine != EngineType::Drum && state[t] != Occupied::Audio; };
  // Prefer existing instruments and avoid adding a part to a dedicated
  // hardware output unless the user selected it or assigns it explicitly.
  if (!eligible(track)) {
    track = 0;
    while (track < kTrackCount && (!eligible(track) || state[track] == Occupied::Output)) ++track;
    check(track < kTrackCount, "Choose a pitched instrument for the draft");
  }
  PartPlan plan;
  auto put = [&](int t, std::string pick, std::string style = "draft", int octave = 0, int accent = 0) {
    plan.parts[t] = {std::move(pick), std::move(style), octave, accent, 1, {}};
  };
  auto next = [&](int preferred, bool poly) {
    int best = -1, score = -1000;
    for (int t = 0; t < kTrackCount; ++t) {
      if (plan.parts[t].pick != "off" || !eligible(t) || state[t] == Occupied::Output ||
          s.song().midiOut.tracks[t].channel)
        continue;
      const auto type = s.track(t).engine;
      int v = polyphony(s, t).current;
      int cost = type == EngineType::None ? 0 : poly && v == 1 ? -40 : 30;
      if (t == preferred) cost += 20;
      if (!poly && v == 1) cost += 4;
      if (type == EngineType::Sampler) cost -= 24;
      if (cost > score) {
        best = t;
        score = cost;
      }
    }
    check(best >= 0, "No free destination for this layout");
    return best;
  };
  put(track, "all");
  if (layout == "single") return plan;
  if (layout == "divide") {
    put(track, "odd");
    put(next(3, true), "even");
  } else if (layout == "layers") {
    put(next(3, true), "all", "stack", 0, -22);
  } else {
    put(track, layout == "trio" ? "inner" : "upper");
    put(next(1, false), layout == "split" ? "low" : "bass", layout == "split" ? "draft" : "stack");
    if (layout == "trio") put(next(4, false), "high");
    if (layout == "roll" || layout == "weave") put(next(5, true), "upper", layout == "roll" ? "up" : "inside", 0, -23);
  }
  return plan;
}

PartScore scoreParts(const Song& source, const PartPlan& plan) {
  check(plan.order >= 0 && plan.order < static_cast<int>(source.order.size()), "Choose a valid order entry");
  const auto& h = source.harmony;
  validateHarmony(h);
  check(!h.draft.empty(), "Keep a chord in your draft first");
  const int end = plan.end < 0 ? static_cast<int>(h.draft.size()) : plan.end;
  check(plan.first >= 0 && plan.first < end && end <= static_cast<int>(h.draft.size()),
        "Choose a non-empty range of draft slots");
  PartScore score;
  for (int t = 0; t < kTrackCount; ++t) {
    validate(plan.parts[t]);
    score.active[t] = plan.parts[t].pick != "off";
  }
  check(score.active.any(), "Choose at least one part");
  auto& temp = score.isolated;
  temp.bpm = source.order[plan.order].bpm > 0 ? source.order[plan.order].bpm : source.bpm;
  temp.swing = source.swing;
  temp.rowsPerBeat = source.rowsPerBeat;
  temp.beatsPerBar = source.beatsPerBar;
  temp.patterns.clear();
  temp.order.clear();
  const auto voices = voiceDraft(h);
  int row = 0;
  for (int i = plan.first; i < end; ++i) {
    const auto& ch = h.draft[i];
    if (temp.patterns.empty() || temp.patterns.back().rows + ch.rows > kMaxRows) {
      auto& p = temp.patterns.emplace_back();
      p.rows = 0;
      p.name = "Chord parts";
      p.id = std::to_string(temp.patterns.size());
      temp.order.push_back({p.id, "", 1, 0, 0});
    }
    score.slots.push_back({i, row, ch.rows, voices[i].name, {}});
    const auto hits = playChord(ch, voices[i]);
    for (int t = 0; t < kTrackCount; ++t)
      if (score.active[t]) appendPart(score, t, ch, voices[i], hits, plan.parts[t]);
    row += ch.rows;
    temp.patterns.back().rows += ch.rows;
  }
  for (int t = 0; t < kTrackCount; ++t)
    if (score.active[t] && !score.stats[t].notes)
      throw std::invalid_argument("No hits on track " + std::to_string(t + 1) + " · try Stack or other voices");
  normalizeSong(temp);
  return score;
}

bool canStartParts(const Song& source) {
  if (source.order.size() != 1 || source.order[0].repeat != 1 || source.order[0].transpose != 0 ||
      !source.lanes.empty() || !source.clips.empty())
    return false;
  if (std::any_of(source.cues.begin(), source.cues.end(), [](const Cue& c) { return c.row >= 0; })) return false;
  const int index = source.index(source.order[0].pattern);
  if (index < 0) return false;
  const auto& p = source.patterns[index];
  return p.lanes.empty() && p.clips.empty() && p.notes.empty();
}
PartWrite placeParts(const Song& source, const PartPlan& plan, const PartScore& score) {
  PartWrite result;
  result.song = source;
  auto& next = result.song;
  result.order = plan.order;
  auto order = source.order.at(plan.order);
  const auto& temp = score.isolated;
  if (plan.destination == PartDestination::Start) {
    check(canStartParts(source),
          "First loop needs one empty, untransposed pass without lanes, clips or pinned cues · N adds patterns");
    check(!temp.patterns.empty() && source.patterns.size() + temp.patterns.size() - 1 <= kMaxPatterns,
          "Pattern limit reached");
    // Keep the initial pattern's ID, display name and order metadata.
    // Subsequent patterns split only at slot boundaries, exactly as Insert.
    auto& target = next.patterns.at(next.index(order.pattern));
    target.rows = temp.patterns.front().rows;
    target.notes = temp.patterns.front().notes;
    for (size_t i = 1; i < temp.patterns.size(); ++i) {
      auto p = temp.patterns[i];
      p.id = next.newId();
      p.name += " " + std::to_string(i + 1);
      next.order.push_back({p.id, "", 1, 0, order.bpm});
      next.patterns.push_back(std::move(p));
      ++result.added;
    }
  } else if (plan.destination == PartDestination::Insert) {
    ++result.order;
    check(source.patterns.size() + temp.patterns.size() <= kMaxPatterns, "Pattern limit reached");
    check(source.order.size() + temp.order.size() <= kMaxOrders, "Order limit reached");
    check(source.totalRows() + temp.totalRows() <= kMaxSongRows, "Song length limit reached");
    for (auto p : temp.patterns) {
      p.id = next.newId();
      if (temp.patterns.size() > 1) p.name += " " + std::to_string(result.added + 1);
      next.order.insert(next.order.begin() + result.order + result.added, {p.id, "", 1, 0, order.bpm});
      next.patterns.push_back(std::move(p));
      ++result.added;
    }
  } else {
    int length = temp.totalRows();
    check(plan.row >= 0 && plan.row <= kMaxRows - length, "Draft extends beyond row 511 · use new patterns");
    auto& p = next.patterns.at(next.index(order.pattern));
    check(plan.row < p.rows, "Start within the current pattern");
    result.uses = 0;
    for (const auto& section : next.order)
      if (section.pattern == order.pattern) result.uses += section.repeat;
    auto inRange = [&](const Note& n) {
      return score.active[n.track] && n.row >= plan.row && n.row < plan.row + length;
    };
    if (plan.destination == PartDestination::Replace)
      result.replaced = static_cast<int>(std::erase_if(p.notes, inRange));
    else
      check(std::none_of(p.notes.begin(), p.notes.end(), inRange),
            "Destination has notes · N for new patterns or X to replace");
    p.rows = std::max(p.rows, plan.row + length);
    result.row = plan.row;
    for (auto n : temp.patterns.front().notes) {
      n.row += plan.row;
      n.note -= order.transpose;
      check(n.note >= 0 && n.note <= 127, "Transpose moves a part outside MIDI range");
      p.notes.push_back(n);
    }
  }
  if (plan.ripple && plan.destination != PartDestination::Start) {
    const SectionEdit edit =
        result.added ? SectionEdit{SectionEdit::Insert, result.order, result.added} : SectionEdit{};
    followSections(source, next, edit);
  }
  normalizeSong(next);
  return result;
}
}  // namespace ion
