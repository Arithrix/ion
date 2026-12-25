#include "studio/voice_leading.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace ion {
namespace {
using View = std::span<const int>;
constexpr int inf = 1'000'000'000;
constexpr int capacity = 36;
constexpr int voices = kMaxPlayVoices;
void checkKeys(View keys) {
  if (keys.empty() || keys.size() > voices || keys.front() < 0 || keys.back() > 127 ||
      std::adjacent_find(keys.begin(), keys.end(), std::greater_equal<>()) != keys.end())
    throw std::invalid_argument("Use 1–13 distinct MIDI keys in ascending order");
}
int jump(int d) {
  return d * d + 4 * std::abs(d);
}
// Pair low to low and high to high without crossing. Match every key on
// the smaller side exactly once. Unmatched keys can enter or leave anywhere.
int align(View a, View b, Movement* trace = nullptr) {
  bool swap = a.size() > b.size();
  if (swap) std::swap(a, b);
  const auto n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
  auto link = [&](int i, int j) {
    if (!trace) return;
    trace->links.push_back(swap ? VoiceLink{j, i} : VoiceLink{i, j});
    if (i < 0 || j < 0) return;
    const auto d = std::abs(a[i] - b[j]);
    trace->travel += d;
    trace->largest = std::max(trace->largest, d);
  };
  if (n == m) {
    int cost = 0;
    for (int i = 0; i < n; ++i) {
      cost += jump(a[i] - b[i]);
      link(i, i);
    }
    return cost;
  }
  int best[voices + 1][voices + 1];
  for (int j = 0; j <= m; ++j) best[0][j] = 0;
  for (int i = 1; i <= n; ++i) {
    best[i][i - 1] = inf;
    for (int j = i; j <= m; ++j) best[i][j] = std::min(best[i][j - 1], best[i - 1][j - 1] + jump(a[i - 1] - b[j - 1]));
  }
  if (trace) {
    int i = n;
    for (int j = m; j; --j) {
      if (!i || best[i][j] == best[i][j - 1])
        link(-1, j - 1);
      else
        link(--i, j - 1);
    }
    std::reverse(trace->links.begin(), trace->links.end());
  }
  return best[n][m];
}
int cost(View a, View b) {
  return align(a, b) + 2 * std::abs(a.front() - b.front()) + 2 * std::abs(a.back() - b.back());
}
int bias(View keys, View original, LeadStyle profile) {
  int difference = 0;
  for (std::size_t i = 0; i < keys.size(); ++i) difference += std::abs(keys[i] - original[i]);
  int score = (difference + 2) / 3;
  const int span = keys.back() - keys.front();
  if (profile == LeadStyle::Compact) score += 4 * span + jump(std::max(0, span - 12));
  if (profile == LeadStyle::Open && keys.size() > 1) {
    score += jump(std::max(0, 19 - span)) + jump(std::max(0, span - 31));
    const auto bassGap = keys[1] - keys[0];
    score += 2 * jump(std::max(0, 7 - bassGap));
    for (std::size_t i = 1; i < keys.size(); ++i) score += jump(std::max(0, 3 - keys[i] + keys[i - 1]));
  }
  return score;
}

struct Option {
  Keys keys;
  int penalty = 0;
};
using Options = std::vector<Option>;
// Construct a bounded set of alternative registers from these exact keys.
// Include the source, octave moves, rotations and open/drop spacings. No
// chord lookup or pitch-class substitution occurs here.
Options optionsFor(const Keys& source, const Chord& chord, const VoiceSettings& s) {
  std::set<Keys> pool;
  auto offer = [&](Keys shape) {
    std::sort(shape.begin(), shape.end());
    if (std::adjacent_find(shape.begin(), shape.end()) != shape.end()) return;
    if (chord.bass >= 0 && (shape.front() % 12 + 12) % 12 != chord.bass) return;
    for (int delta = s.low - shape.front() <= 0 ? ((s.low - shape.front()) / 12) * 12
                                                : ((s.low - shape.front() + 11) / 12) * 12;
         shape.back() + delta <= s.high; delta += 12) {
      if ((s.keepBass && shape.front() + delta != source.front()) ||
          (s.keepTop && shape.back() + delta != source.back()))
        continue;
      auto moved = shape;
      for (auto& key : moved) key += delta;
      pool.insert(std::move(moved));
    }
  };
  offer(source);
  for (std::size_t i = 0; i < source.size(); ++i)
    for (int delta : {-12, 12}) {
      auto copy = source;
      copy[i] += delta;
      offer(std::move(copy));
    }
  // Starting from each possible bass, lay duplicates in successive octaves.
  for (int root : source) {
    Keys tight;
    for (int key : source) {
      int pc = (key - root + 132) % 12;
      while (std::find(tight.begin(), tight.end(), pc) != tight.end()) pc += 12;
      tight.push_back(pc);
    }
    std::sort(tight.begin(), tight.end());
    for (auto& key : tight) key += root % 12;
    offer(tight);
    if (tight.size() >= 2) {
      auto open = tight;
      open.front() -= 12;
      offer(open);
      open = tight;
      open.back() += 12;
      offer(open);
      for (int n = 2; n <= std::min(4, static_cast<int>(tight.size())); ++n) {
        auto drop = tight;
        drop[drop.size() - n] -= 12;
        offer(std::move(drop));
      }
      open = tight;
      for (std::size_t i = 1; i < open.size(); i += 2) open[i] += 12;
      offer(open);
      if (tight.size() >= 4) {
        auto drop = tight;
        drop[drop.size() - 2] -= 12;
        drop[drop.size() - 4] -= 12;
        offer(std::move(drop));
      }
    }
  }
  Options list;
  for (const auto& keys : pool) list.push_back({keys, bias(keys, source, s.style)});
  const auto baseCenter = source.front() + source.back();
  auto rank = [&](const Option& op) {
    auto center = std::abs(op.keys.front() + op.keys.back() - baseCenter);
    return std::pair(op.keys == source ? -1 : op.penalty + center, center);
  };
  std::stable_sort(list.begin(), list.end(), [&](const Option& a, const Option& b) { return rank(a) < rank(b); });
  if (list.size() > capacity) list.resize(capacity);
  return list;
}
}  // namespace

Movement movement(View before, View after) {
  checkKeys(before);
  checkKeys(after);
  Movement result;
  align(before, after, &result);
  for (int key : before)
    if (std::binary_search(after.begin(), after.end(), key)) ++result.common;
  return result;
}
RegisterPlan soundingKeys(const Harmony& h) {
  RegisterPlan plan;
  for (auto& chord : voiceDraft(h)) plan.push_back(std::move(chord.pitches));
  return plan;
}
Chord setRegisters(const Harmony& h, const Chord& shape, View desired) {
  checkKeys(desired);
  Chord copy = shape;
  copy.octaves.clear();
  auto base = voiceChord(h, copy).pitches;
  if (desired.size() != base.size()) throw std::invalid_argument("Keep the same number of voices");
  if (shape.bass >= 0 && desired.front() % 12 != shape.bass)
    throw std::invalid_argument("Keep the slash bass at the bottom");
  std::array<bool, voices> used{};
  for (int key : base) {
    std::size_t i = 0;
    while (i < desired.size() && (used[i] || desired[i] % 12 != key % 12)) ++i;
    if (i == desired.size())
      throw std::invalid_argument("Only octave changes are allowed here · keep every chord tone");
    copy.octaves.push_back((desired[i] - key) / 12);
    used[i] = true;
  }
  auto actual = voiceChord(h, copy).pitches;
  if (!std::equal(actual.begin(), actual.end(), desired.begin(), desired.end()))
    throw std::invalid_argument("Could not preserve these exact MIDI keys");
  return copy;
}
Harmony withRegisters(const Harmony& h, const RegisterPlan& desired, bool freeze) {
  if (desired.size() != h.draft.size()) throw std::invalid_argument("Expected one voicing per slot");
  auto next = h;
  for (std::size_t i = 0; i < desired.size(); ++i) {
    auto& shape = next.draft[i];
    const View prev = i ? View(desired[i - 1]) : View{};
    if (freeze || voiceChord(next, shape, prev).pitches != desired[i]) shape = setRegisters(next, shape, desired[i]);
  }
  return next;
}
Keys liftKey(const Keys& before, int voice, int steps) {
  checkKeys(before);
  if (voice < 0 || voice >= static_cast<int>(before.size()) || !steps || steps > 10 || steps < -10)
    throw std::invalid_argument("Choose a voice and a nonzero octave shift");
  auto after = before;
  after[voice] += 12 * steps;
  if (after[voice] < 0 || after[voice] > 127) throw std::invalid_argument("Outside the MIDI range");
  std::sort(after.begin(), after.end());
  if (std::adjacent_find(after.begin(), after.end()) != after.end())
    throw std::invalid_argument("That key already sounds · choose another voice or octave");
  return after;
}

RegisterPlan leadVoices(const Harmony& h, const VoiceSettings& s) {
  if (h.draft.empty()) throw std::invalid_argument("Add chords to the working draft first");
  if (s.low < 0 || s.high > 127 || s.high < s.low) throw std::invalid_argument("Choose a MIDI range in 0..127");
  const auto keys = soundingKeys(h);
  const auto n = keys.size();
  if (n > kMaxDraftSlots) throw std::invalid_argument("Too many slots");
  std::array<bool, kMaxDraftSlots> pinned{};
  for (int slot : s.pins) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= n || pinned[slot])
      throw std::invalid_argument("Pin distinct slots in the draft");
    pinned[slot] = true;
  }
  std::vector<Options> choices(n);
  std::size_t start = 0;
  for (std::size_t i = 0; i < n; ++i) {
    if (pinned[i])
      choices[i].push_back({keys[i], 0});
    else
      choices[i] = optionsFor(keys[i], h.draft[i], s);
    if (choices[i].empty())
      throw std::invalid_argument("Slot " + std::to_string(i + 1) + " · widen the range or release a lock");
    if (s.loop && choices[i].size() < choices[start].size()) start = i;
  }
  // Dynamic programming across the candidate sets, including the final
  // transition back to the first if requested. Rotate to a pinned slot
  // when possible. Precompute each edge once even in an unpinned cycle.
  std::rotate(choices.begin(), choices.begin() + static_cast<std::ptrdiff_t>(start), choices.end());
  std::vector<std::vector<int>> edges(n);
  for (std::size_t i = s.loop ? 0 : 1; i < n; ++i) {
    const auto& prev = choices[(i + n - 1) % n];
    for (const auto& left : prev)
      for (const auto& right : choices[i]) edges[i].push_back(cost(left.keys, right.keys));
  }
  using Scores = std::array<int64_t, capacity>;
  using Trace = std::array<int, capacity>;
  std::vector<Trace> path(n);
  RegisterPlan best(n);
  int64_t price = std::numeric_limits<int64_t>::max();
  for (std::size_t first = 0; first < (s.loop ? choices[0].size() : 1); ++first) {
    Scores prev{};
    for (std::size_t j = 0; j < choices[0].size(); ++j)
      prev[j] = s.loop && first != j ? std::numeric_limits<int64_t>::max() / 2 : choices[0][j].penalty;
    for (std::size_t i = 1; i < n; ++i) {
      Scores next{};
      const auto width = choices[i].size();
      for (std::size_t j = 0; j < width; ++j) {
        auto winner = std::numeric_limits<int64_t>::max();
        for (std::size_t k = 0; k < choices[i - 1].size(); ++k) {
          auto score = prev[k] + edges[i][k * width + j];
          if (score < winner) {
            path[i][j] = static_cast<int>(k);
            winner = score;
          }
        }
        next[j] = winner + choices[i][j].penalty;
      }
      prev = next;
    }
    for (std::size_t j = 0; j < choices.back().size(); ++j) {
      auto score = prev[j] + (s.loop ? edges[0][j * choices[0].size() + first] : 0);
      if (score >= price) continue;
      price = score;
      auto index = j;
      for (auto i = n; i > 0; --i) {
        best[(start + i - 1) % n] = choices[i - 1][index].keys;
        if (i > 1) index = static_cast<std::size_t>(path[i - 1][index]);
      }
    }
  }
  return best;
}
}  // namespace ion
