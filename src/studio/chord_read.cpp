#include "studio/chord_read.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>

namespace ion {
namespace {
void require(bool condition, const std::string& what) {
  if (!condition) throw std::invalid_argument(what);
}

std::size_t limit(std::size_t size, int from, int count) {
  require(from >= 0 && static_cast<std::size_t>(from) < size, "Select a chord in the reading");
  require(count == -1 || (count > 0 && static_cast<std::size_t>(count) <= size - from),
          "Selected slots are outside this reading");
  return count == -1 ? size : static_cast<std::size_t>(from + count);
}

struct Cluster {
  int row;
  std::vector<const Note*> notes;
  std::set<int> pitches;
  double release = 0;
};

std::vector<int> foldPitches(const std::vector<int>& pitches) {
  std::vector<int> out;
  std::array<bool, 12> seen{};
  for (int pitch : pitches) {
    if (seen[pitch % 12]) continue;
    seen[pitch % 12] = true;
    while (pitch - pitches.front() > 36) pitch -= 12;
    out.push_back(pitch);
  }
  std::sort(out.begin(), out.end());
  return out;
}

double median(std::vector<double>& a) {
  std::sort(a.begin(), a.end());
  return .5 * (a[(a.size() - 1) / 2] + a[a.size() / 2]);
}

ReadStack interpret(const Harmony& h, const Cluster& cluster, const ChordSource& source, int end) {
  ReadStack result;
  result.row = cluster.row;
  result.pitches.assign(cluster.pitches.begin(), cluster.pitches.end());
  auto pitches = result.pitches;
  auto& issues = result.differences;
  const std::string where = "Row " + std::to_string(cluster.row) + " · ";
  if (pitches.size() > 12 || pitches.back() - pitches.front() > 36) {
    require(source.fold, where + "above 12 keys or three octaves · enable octave folding");
    pitches = foldPitches(pitches);
    issues.emplace_back("Folded octaves");
  }
  auto& c = result.slot;
  c = captureChord(h, pitches);
  c.rows = end - cluster.row;
  c.velocity = 1;
  bool chance = false, roll = false, timing = false, velocity = false, gate = false;
  std::vector<double> ratios;
  ratios.reserve(cluster.notes.size());
  // Detect the original direction of a tracker strum. Out-of-order
  // attacks or wider timing windows are explicitly marked approximate.
  const auto& first = *cluster.notes.front();
  const auto& last = *cluster.notes.back();
  if (first.row == last.row && pitches.size() > 1) {
    const auto span = std::clamp(last.delay - first.delay, 0., .95);
    c.strum = last.note >= first.note ? span : -span;
  }
  const double denominator = static_cast<double>(std::max<std::size_t>(1, pitches.size() - 1));
  for (const Note* n : cluster.notes) {
    chance |= n->chance != 100;
    roll |= n->ratchet != 1;
    velocity |= n->velocity != first.velocity;
    c.velocity = std::max(c.velocity, n->velocity);
    const int note = n->note + source.transpose;
    const auto it = std::lower_bound(pitches.begin(), pitches.end(), note);
    const auto index = static_cast<std::size_t>(it - pitches.begin());
    double delay = 0;
    if (index < pitches.size() && pitches[index] == note) {
      const auto step = c.strum < 0 ? pitches.size() - 1 - index : index;
      delay = std::abs(c.strum) * static_cast<double>(step) / denominator;
    }
    const double start = n->row - cluster.row + n->delay;
    timing |= std::abs(start - delay) > 1e-8;
    ratios.push_back((start + n->gate - delay) / (c.rows - delay));
  }
  c.gate = std::clamp(median(ratios), .05, 1.);
  for (double ratio : ratios) gate |= std::abs(ratio - c.gate) > 1e-8;
  if (cluster.notes.size() != cluster.pitches.size()) issues.emplace_back("Combined repeated keys");
  if (chance) issues.emplace_back("Removed probability");
  if (roll) issues.emplace_back("Removed ratchets");
  if (velocity) issues.emplace_back("Used highest velocity");
  if (timing) issues.emplace_back("Aligned attacks");
  if (gate) issues.emplace_back("Fitted gate lengths");
  result.voice = voiceChord(h, c);
  require(result.voice.pitches == pitches, where + "cannot preserve this voicing");
  result.name = result.voice.name;
  // Named shapes already use the active key's spelling. A custom voicing
  // may still have a recognizable name even when it needs exact intervals.
  if (c.quality == "custom") {
    auto names = identifyChord(pitches);
    if (!names.empty()) result.name = names.front().name;
  }
  return result;
}
}  // namespace

ChordReading readChords(const Song& song, const ChordSource& source) {
  const int index = song.index(source.pattern);
  require(index >= 0, "Choose an existing pattern");
  const auto& p = song.patterns[index];
  const int end = source.end ? source.end : p.rows;
  require(source.track >= 0 && source.track < kTrackCount, "Choose a track from 1 to 8");
  require(source.from >= 0 && source.from < end && end <= p.rows, "Choose a nonempty range inside the pattern");
  require(source.window >= 1 && source.window <= 64, "The grouping window must be 1 to 64 rows");
  require(source.minimum >= 1 && source.minimum <= 12, "Choose 1 to 12 minimum keys");
  require(source.transpose >= -48 && source.transpose <= 48, "Section transpose outside range");
  ChordReading result;
  std::array<double, 128> until{};
  std::vector<Cluster> clusters;
  for (const auto& n : p.notes) {
    if (n.track != source.track || n.row >= end) continue;
    if (n.row < source.from) {
      if (n.note < 0)
        until.fill(0);
      else
        until[n.note] = n.row + (n.ratchet > 1 ? 1. : n.delay + n.gate);
      continue;
    }
    if (n.note < 0) {
      ++result.cuts;
      continue;
    }
    const int pitch = n.note + source.transpose;
    require(pitch >= 0 && pitch <= 127,
            "Row " + std::to_string(n.row) + " · section transpose moves a key outside MIDI");
    if (clusters.empty() || n.row - clusters.back().row >= source.window) clusters.push_back({n.row, {}, {}, 0});
    auto& c = clusters.back();
    c.notes.push_back(&n);
    c.pitches.insert(pitch);
    c.release = std::max(c.release, n.row + (n.ratchet > 1 ? 1. : n.delay + n.gate));
  }
  result.sustained =
      static_cast<int>(std::count_if(until.begin(), until.end(), [&](double off) { return off > source.from; }));
  std::erase_if(clusters, [&](const Cluster& cluster) {
    if (static_cast<int>(cluster.pitches.size()) >= source.minimum) return false;
    result.ignored += static_cast<int>(cluster.notes.size());
    return true;
  });
  require(!clusters.empty(), "No matching stacks · try fewer keys or more rows");
  require(clusters.size() <= kMaxDraftSlots, "Over 128 stacks · shorten the range or group more rows");
  result.first = clusters.front().row;
  result.end = end;
  if (source.trim) {
    const auto& last = clusters.back();
    const double finish = std::min(static_cast<double>(end), last.release);
    result.end = std::clamp(static_cast<int>(std::ceil(finish - 1e-8)), last.row + 1, end);
  }
  for (std::size_t i = 0; i < clusters.size(); ++i) {
    const int next = i + 1 < clusters.size() ? clusters[i + 1].row : result.end;
    result.stacks.push_back(interpret(song.harmony, clusters[i], source, next));
  }
  return result;
}

bool ChordReading::exact(int from, int count) const {
  if (stacks.empty() || ignored || cuts || sustained) return false;
  const auto last = limit(stacks.size(), from, count);
  for (auto i = static_cast<std::size_t>(from); i < last; ++i)
    if (!stacks[i].differences.empty()) return false;
  return true;
}

std::vector<Chord> ChordReading::slots(int from, int count) const {
  const auto last = limit(stacks.size(), from, count);
  std::vector<Chord> out;
  for (auto i = static_cast<std::size_t>(from); i < last; ++i) out.push_back(stacks[i].slot);
  return out;
}

void keepReading(Harmony& h, const ChordReading& reading, ChordDestination dest, int from, int count,
                 const std::string& name) {
  auto next = h;
  auto slots = reading.slots(from, count);
  if (dest == ChordDestination::Idea) {
    Harmony temporary = h;
    temporary.draft = std::move(slots);
    next.ideas.push_back(saveIdea(temporary, name));
  } else {
    require(name.empty(), "Only a saved draft uses a name");
    if (dest == ChordDestination::Replace) next.draft.clear();
    require(next.draft.size() + slots.size() <= kMaxDraftSlots,
            "Draft full · keep fewer slots or save a separate draft");
    next.draft.insert(next.draft.end(), slots.begin(), slots.end());
  }
  validateHarmony(next);
  h = std::move(next);
}
}  // namespace ion
