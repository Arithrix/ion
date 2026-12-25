#include "studio/next_chord.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <numeric>
#include <stdexcept>

#include "studio/chord_play.h"
#include "studio/voice_leading.h"

namespace ion {
namespace {
using Notes = std::bitset<12>;
constexpr int directions = static_cast<int>(Direction::Count);
int pc(int key) {
  return (key % 12 + 12) % 12;
}
int rootOf(const Harmony& h, const Chord& c) {
  return pc(h.key + scaleFor(h.scale).steps.at(c.degree - 1) + c.accidental);
}
Notes classes(const Voiced& voice) {
  Notes out;
  for (int key : voice.pitches) out.set(key % 12);
  return out;
}

void check(const Harmony& h, const NextRequest& r) {
  const int count = static_cast<int>(h.draft.size());
  if (r.index < 0 || r.index > count || (r.replace && r.index == count))
    throw std::invalid_argument("Choose a draft position");
  if (!r.replace && count >= kMaxDraftSlots) throw std::invalid_argument("Draft full · replace a slot");
  if (r.direction < Direction::Mix || r.direction >= Direction::Count)
    throw std::invalid_argument("Unknown chord direction");
}

struct Marks {
  int root{}, outside{}, voices{}, shared{}, after{}, travel{}, common{}, need{};
  bool home{}, lift{}, minor{}, open{}, third{}, dominant{}, restless{}, rising{}, falling{}, drives{}, sharedTop{};
  std::array<int, directions> scores{};
};

Marks marksFor(const ChordResult& item, const Harmony& h, const NextList& list) {
  Marks m;
  const auto& keys = item.voice.pitches;
  const int root = item.root;
  const auto notes = classes(item.voice);
  m.root = root;
  m.outside = item.outside;
  m.voices = static_cast<int>(keys.size());
  m.need = playPolyphony(item.chord, m.voices);
  auto interval = [&](int n) { return notes[pc(root + n)]; };
  m.home = root == h.key;
  m.minor = interval(3) && !interval(4);
  m.lift = interval(4) && !interval(3);
  m.third = m.minor || m.lift;
  m.open = !interval(3) && !interval(4);
  m.dominant = interval(4) && interval(10);
  m.restless = m.dominant || interval(1) || (interval(6) && !interval(7)) || (interval(8) && !interval(7));
  const bool fifth = interval(7);
  const int goal = list.right < 0 ? h.key : rootOf(h, h.draft[list.right]);
  m.drives = pc(root - goal) == 7;
  int transition = 0;
  int rootMotion = -1;
  if (list.left >= 0) {
    const auto& prev = list.source[list.left];
    const auto motion = movement(prev.pitches, keys);
    m.shared = static_cast<int>((classes(prev) & notes).count());
    m.common = motion.common;
    m.travel = motion.travel;
    m.rising = keys.back() > prev.pitches.back();
    m.falling = keys.back() < prev.pitches.back();
    m.sharedTop = keys.back() == prev.pitches.back();
    rootMotion = pc(root - rootOf(h, h.draft[list.left]));
    // Prefer a small step or a fourth / fifth over repeating the same root.
    transition += rootMotion == 0                       ? -22
                  : rootMotion == 5                     ? 14
                  : rootMotion == 7                     ? 10
                  : rootMotion <= 2 || rootMotion >= 10 ? 9
                                                        : 3;
    transition += std::min(3, m.shared) * 5 + std::min(m.common, 3) * 3 - std::min(m.travel / 3, 12);
  }
  if (list.right >= 0) {
    // The following chord may revoice when the candidate precedes it.
    const auto& after = list.source[list.right];
    m.after = static_cast<int>((notes & classes(after)).count());
    transition += std::min(3, m.after) * 4 + (m.drives ? 14 : 0) - (root == goal ? 18 : 0);
  }

  int core = transition - std::max(m.voices - 4, 0) * 5 - (m.voices == 2 ? 32 : 0);
  int natural = core - m.outside * 19;
  int stable = (m.third ? 16 : 0) + (fifth ? 14 : 0) - (m.restless ? 18 : 0);
  int simple = m.voices == 3 ? 15 : m.voices == 4 ? 10 : 0;
  int first = list.left < 0 && list.right < 0 && m.home ? 47 : 0;
  auto set = [&](Direction d, int score) { m.scores[static_cast<int>(d)] = score; };
  set(Direction::Mix, natural + stable + simple + first + (m.drives ? 6 : 0));
  set(Direction::Settle, natural + stable + simple + (m.home ? 65 : 0) + (interval(11) ? 2 : 0));
  set(Direction::Bright, natural + (m.lift ? 60 : 0) + (m.rising ? 12 : 0) + (fifth ? 13 : 0) +
                             (interval(11) ? 12 : 0) + (interval(2) ? 8 : 0) - (m.restless ? 18 : 0));
  set(Direction::Dark, natural + (m.minor ? 60 : 0) + (m.falling ? 12 : 0) + (fifth ? 11 : 0) +
                           (interval(10) ? 10 : 0) + (interval(2) ? 8 : 0));
  set(Direction::Float, natural + (m.open ? 56 : 0) + (interval(2) ? 17 : 0) + (interval(5) ? 13 : 0) +
                            (fifth ? 14 : 0) + m.shared * 3 - (m.restless ? 10 : 0));
  set(Direction::Tension, core - 8 * m.outside + (m.dominant ? 50 : 0) + (m.restless ? 34 : 0) + (m.drives ? 28 : 0) +
                              (interval(1) ? 12 : 0) + (interval(6) ? 10 : 0));
  set(Direction::Surprise, core + (m.outside > 0 ? 50 : 0) - std::abs(1 - m.outside) * 14 +
                               (rootMotion == 6 || rootMotion == 3 || rootMotion == 8 ? 12 : 0) +
                               (m.voices >= 5 ? 18 : 0) + (m.shared ? 10 : 0));
  return m;
}

std::string reason(const Marks& m, Direction direction) {
  if (direction == Direction::Settle && m.home) return "Returns to the key";
  if (direction == Direction::Bright && m.lift) return m.rising ? "Major with a rising top" : "Major color";
  if (direction == Direction::Dark && m.minor) return m.falling ? "Minor with a falling top" : "Minor color";
  if (direction == Direction::Float && m.open) return "Leaves the third open";
  if (direction == Direction::Tension && m.dominant) return m.drives ? "Points toward resolution" : "Dominant tension";
  if (direction == Direction::Surprise && m.outside)
    return std::to_string(m.outside) + (m.outside == 1 ? " note outside the key" : " notes outside the key");
  if (m.sharedTop) return "Keeps the top note";
  if (m.home) return "Root of the key";
  if (m.shared && m.after) return "Shares notes on both sides";
  if (m.shared) return std::to_string(m.shared) + (m.shared == 1 ? " shared tone" : " shared tones");
  if (m.drives) return "A fifth above the target";
  if (m.open) return "Open harmony";
  if (m.minor) return "Minor color";
  if (m.lift) return "Major color";
  return "Changes the color";
}
}  // namespace

std::string_view directionKey(Direction direction) {
  constexpr std::string_view keys[]{"mix", "settle", "bright", "dark", "float", "tension", "surprise"};
  static_assert(std::size(keys) == directions);
  return direction >= Direction::Mix && direction < Direction::Count ? keys[static_cast<int>(direction)] : "";
}
std::string_view directionName(Direction direction) {
  constexpr std::string_view names[]{"Mix", "Settle", "Bright", "Dark", "Float", "Tension", "Surprise"};
  static_assert(std::size(names) == directions);
  return direction >= Direction::Mix && direction < Direction::Count ? names[static_cast<int>(direction)] : "";
}

NextList nextChords(const Harmony& h, const NextRequest& r, int rowsPerBeat) {
  validateHarmony(h);
  check(h, r);
  if (rowsPerBeat < 1 || rowsPerBeat > 24) throw std::invalid_argument("Choose a valid beat length");
  NextList list;
  list.source = voiceDraft(h);
  const int count = static_cast<int>(h.draft.size());
  if (count > static_cast<int>(r.replace)) {
    list.left = r.index > 0 ? r.index - 1 : r.loop ? count - 1 : -1;
    int following = r.index + static_cast<int>(r.replace);
    list.right = following < count ? following : r.loop ? 0 : -1;
  }
  const int anchor = r.replace ? r.index : r.index > 0 ? r.index - 1 : list.right;
  Chord seed;
  seed.rows = rowsPerBeat;
  ChordFilter filter;
  filter.color = r.color;
  filter.inKey = !r.borrow;
  filter.maxVoices = r.maxVoices;
  if (anchor >= 0) {
    seed = h.draft[anchor];
    const auto& pitches = list.source[anchor].pitches;
    if (r.keepTop) filter.topMidi = pitches.back();
    if (r.keepBass) filter.bass = pc(pitches.front());
  } else if (r.keepTop || r.keepBass)
    throw std::invalid_argument("Keep a chord before locking its top or bass");
  list.rows = seed.rows;
  std::span<const int> previous;
  if (r.index) previous = list.source[r.index - 1].pitches;
  std::vector<ChordResult> pool;
  std::vector<Marks> marks;
  for (auto& item : findChords(h, filter, seed, previous)) {
    const auto mask = classes(item.voice);
    // Avoid equivalent spellings of the chord being replaced or of a
    // neighbor. The ordinary finder is still available for revoicing.
    auto same = [&](int i) { return i >= 0 && classes(list.source[i]) == mask; };
    if (same(list.left) || same(list.right) || (r.replace && same(r.index))) continue;
    marks.push_back(marksFor(item, h, list));
    pool.push_back(std::move(item));
  }

  // On each page rotate through fresh roots and pitch sets. A mixed page
  // offers seven different intents without requiring the player to name one.
  std::array<std::vector<size_t>, directions> ranks;
  std::vector<bool> used(pool.size());
  std::bitset<4096> seen;
  constexpr Direction mix[]{Direction::Mix,     Direction::Bright, Direction::Dark,    Direction::Float,
                            Direction::Tension, Direction::Settle, Direction::Surprise};
  while (list.choices.size() < pool.size()) {
    Notes roots;
    const auto start = list.choices.size();
    for (int pad = 0; pad < 7; ++pad) {
      const auto direction = r.direction == Direction::Mix ? mix[pad] : r.direction;
      const int d = static_cast<int>(direction);
      auto& order = ranks[d];
      if (order.empty()) {
        order.resize(pool.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t a, size_t b) { return marks[a].scores[d] > marks[b].scores[d]; });
      }
      size_t best = pool.size();
      for (size_t i : order) {
        if (used[i]) continue;
        if (seen[classes(pool[i].voice).to_ulong()]) {
          used[i] = true;
          continue;
        }
        if (best == pool.size()) best = i;
        // A strong match to the requested direction beats a fresh root
        // with none of its character.
        if (marks[best].scores[d] - marks[i].scores[d] > 25) break;
        if (!roots[marks[i].root]) {
          best = i;
          break;
        }
      }
      if (best == pool.size()) break;
      const auto& m = marks[best];
      roots.set(m.root);
      used[best] = true;
      seen.set(classes(pool[best].voice).to_ulong());
      list.choices.push_back(
          {std::move(pool[best]), direction, reason(m, direction), m.shared, m.common, m.travel, m.need});
    }
    if (start == list.choices.size()) break;
  }
  return list;
}
void placeChoice(Harmony& h, const NextRequest& request, const NextChoice& choice) {
  check(h, request);
  if (request.replace)
    h.draft[request.index] = choice.result.chord;
  else
    h.draft.insert(h.draft.begin() + request.index, choice.result.chord);
}
}  // namespace ion
