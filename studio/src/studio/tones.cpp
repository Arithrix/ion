#include "studio/tones.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <stdexcept>

namespace ion {
// Derive a readable suffix from the intervals stored in the project. A base
// quality with an omitted fifth or a few added tones is easier to recognize
// than an anonymous custom shape. Never hide an unexplained interval.
std::string customSymbol(std::span<const int> tones) {
  auto mask = [](std::span<const int> notes) {
    uint64_t bits = 0;
    for (int n : notes) {
      if (n < 0 || n > 36) throw std::invalid_argument("custom interval outside 0..36");
      bits |= uint64_t{1} << n;
    }
    return bits;
  };
  struct Base {
    std::string_view suffix;
    uint64_t mask;
  };
  static const auto bases = [&] {
    std::vector<Base> table;
    for (const auto& q : qualities())
      if (!q.stack && !q.intervals.empty()) table.push_back({q.symbol, mask(q.intervals)});
    return table;
  }();
  const auto set = mask(tones);
  const Base* best = nullptr;
  int cost = 1000;
  constexpr uint64_t root = 1, third = 8 | 16, fifth = 128;
  for (auto& base : bases) {
    const auto missing = base.mask & ~set;
    const auto extras = set & ~base.mask;
    if ((missing & ~(root | third | fifth)) || std::popcount(set & base.mask) < 2) continue;
    if ((missing & third) && (set & third)) continue;
    if ((missing & fifth) && (set & (64 | 256))) continue;
    if (std::popcount(missing | extras) > 4) continue;
    const int score = std::popcount(missing) * 12 + std::popcount(extras) * 16 + static_cast<int>(base.suffix.size());
    if (score < cost) {
      best = &base;
      cost = score;
    }
  }
  std::string description;
  auto append = [&](std::string word) {
    if (!description.empty()) description += ",";
    description += word;
  };
  if (!best) {
    for (auto tone : tones) append(std::to_string(tone));
    return "[" + description + "]";
  }
  if ((best->mask & root) && !(set & root)) append("no1");
  if ((best->mask & third) && !(set & third)) append("no3");
  if ((best->mask & fifth) && !(set & fifth)) append("no5");
  for (auto tone : tones) {
    if (best->mask & (uint64_t{1} << tone)) continue;
    append("add" + std::string(toneFor(tone).label));
  }
  return std::string(best->suffix) + (description.empty() ? "" : "(" + description + ")");
}

const Tone& toneFor(int offset) {
  static constexpr std::array<Tone, 37> tones{{{"Root", "Anchor the chord"},
                                               {"♭2", "Close friction above the root"},
                                               {"2", "A close, open sound"},
                                               {"♭3", "Minor · darker"},
                                               {"3", "Major · brighter"},
                                               {"4", "Suspended · hangs in the air"},
                                               {"♭5", "Tense · pulls against the root"},
                                               {"5", "Stable · adds weight"},
                                               {"♯5", "Augmented · unsettled"},
                                               {"6", "Warm · a gentle lift"},
                                               {"♭7", "Loose · bluesy pull"},
                                               {"7", "Major seventh · soft tension"},
                                               {"8", "Double the root above"},
                                               {"♭9", "Strong tension above the root"},
                                               {"9", "Air above the chord"},
                                               {"♯9", "Bluesy · sharp against a major third"},
                                               {"10", "Bright third above the octave"},
                                               {"11", "Suspended · layered"},
                                               {"♯11", "Floating · bright tension"},
                                               {"12", "An open fifth above"},
                                               {"♭13", "Dark · pulls towards the fifth"},
                                               {"13", "Wide · warm lift"},
                                               {"♭14", "Minor seventh above"},
                                               {"14", "Major seventh above"},
                                               {"15", "Root two octaves above"},
                                               {"♭16", "High, close friction"},
                                               {"16", "High second · airy"},
                                               {"♭17", "High minor third"},
                                               {"17", "High major third"},
                                               {"18", "High suspended fourth"},
                                               {"♯18", "High tritone · bright tension"},
                                               {"19", "High open fifth"},
                                               {"♭20", "High minor sixth"},
                                               {"20", "High major sixth"},
                                               {"♭21", "High minor seventh"},
                                               {"21", "High major seventh"},
                                               {"22", "Root three octaves above"}}};
  if (offset < 0 || offset >= static_cast<int>(tones.size())) throw std::invalid_argument("Choose a tone from 0 to 36");
  return tones[offset];
}
int tonePitch(const Harmony& h, const Chord& c, int offset) {
  if (c.degree < 1 || c.degree > 7) throw std::invalid_argument("Degree must be 1 to 7");
  toneFor(offset);
  return (h.key + scaleFor(h.scale).steps[c.degree - 1] + c.accidental + offset + 12) % 12;
}
bool toneInScale(const Harmony& h, const Chord& c, int offset) {
  const auto& sc = scaleFor(h.scale);
  const auto pc = (tonePitch(h, c, offset) - h.key + 12) % 12;
  return std::find(sc.steps.begin(), sc.steps.end(), pc) != sc.steps.end();
}
std::string toneName(const Harmony& h, const Chord& c, int offset) {
  const int pc = tonePitch(h, c, offset);
  const auto& sc = scaleFor(h.scale);
  for (int i = 0; i < 7; ++i)
    if ((h.key + sc.steps[i]) % 12 == pc) return scaleNote(h, i + 1);
  return pitchClass(pc);
}
std::array<int, 7> tonePads(const Harmony& h, const Chord& chord) {
  Chord stack = chord;
  stack.quality = "thirteenth";
  auto intervals = chordIntervals(h, stack);
  std::array<int, 7> result{};
  std::copy_n(intervals.begin(), result.size(), result.begin());
  return result;
}
Chord withTones(const Harmony& h, const Chord& base, std::vector<int> tones) {
  if (tones.empty() || tones.size() > 12) throw std::invalid_argument("Keep 1 to 12 tones");
  std::sort(tones.begin(), tones.end());
  if (std::adjacent_find(tones.begin(), tones.end()) != tones.end())
    throw std::invalid_argument("That tone is already in use");
  toneFor(tones.front());
  toneFor(tones.back());
  if (chordIntervals(h, base) == tones) return base;
  auto result = base;
  result.inversion %= static_cast<int>(tones.size());
  result.custom.clear();
  result.octaves.clear();
  for (const auto& q : qualities())
    if (!q.stack && q.intervals == tones) {
      result.quality = q.id;
      return result;
    }
  result.quality = "custom";
  result.custom = std::move(tones);
  return result;
}
Chord editTone(const Harmony& h, const Chord& c, ToneAction action, int offset, int to) {
  toneFor(offset);
  auto v = chordIntervals(h, c);
  auto it = std::find(v.begin(), v.end(), offset);
  bool have = it != v.end();
  if (action == ToneAction::Toggle) action = have ? ToneAction::Remove : ToneAction::Add;
  if (action == ToneAction::Add) {
    if (have) throw std::invalid_argument("This tone is already in the chord");
    v.push_back(offset);
  } else {
    if (!have) throw std::invalid_argument("Select a filled cell first · Tab skips to the next");
    if (action == ToneAction::Move) {
      toneFor(to);
      *it = to;
    } else
      v.erase(it);
  }
  return withTones(h, c, std::move(v));
}
}  // namespace ion
