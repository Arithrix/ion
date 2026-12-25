#include "studio/chord_search.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <tuple>

#include "project/session.h"
#include "studio/chord_play.h"

namespace ion {
namespace {
using Notes = std::bitset<12>;
int pc(int note) {
  return (note % 12 + 12) % 12;
}

std::string plain(std::string_view s) {
  std::string result;
  for (std::size_t i = 0; i < s.size();) {
    if (s.substr(i).starts_with("♭")) {
      result += "b";
      i += 3;
    } else if (s.substr(i).starts_with("♯")) {
      result += "#";
      i += 3;
    } else {
      const auto ch = static_cast<unsigned char>(s[i++]);
      if (ch != '(' && ch != ')') result.push_back(static_cast<char>(std::tolower(ch)));
    }
  }
  return result;
}

std::vector<std::string> words(const std::string& text) {
  std::istringstream in(plain(text));
  std::vector<std::string> result;
  for (std::string word; in >> word;) result.push_back(std::move(word));
  return result;
}

bool filterText(const std::vector<std::string>& terms, const Quality& q, const Voiced& v, int outside) {
  if (terms.empty()) return true;
  auto haystack = plain(v.name + " " + std::string(q.id) + " " + v.feel + " " + std::string(qualityFamily(q)));
  if (!outside) haystack += " in key";
  if (q.id.starts_with("m") && !q.id.starts_with("maj")) haystack += " minor";
  if (q.id.starts_with("maj")) haystack += " major";
  for (const auto& word : terms)
    if (haystack.find(word) == std::string::npos) return false;
  return true;
}

bool filterColor(ChordColor group, const Quality& q, int voices) {
  switch (group) {
    case ChordColor::Any:
      return true;
    case ChordColor::Simple:
      return voices <= 3;
    case ChordColor::Color:
      return voices == 4;
    case ChordColor::Rich:
      return voices >= 5;
    case ChordColor::Airy:
      return q.id.find("sus") != std::string_view::npos || q.id.starts_with("quartal") || q.id == "quintal";
    case ChordColor::Tense:
      return qualityFamily(q) == "Altered" || q.id.starts_with("dim") || q.id.starts_with("aug") || q.id == "cluster";
    default:
      return false;
  }
}

void check(const Harmony& h, const ChordFilter& f, const Chord& seed, std::span<const int> previous) {
  scaleFor(h.scale);
  if (h.key < 0 || h.key > 11 || h.octave < 0 || h.octave > 6) throw std::invalid_argument("Key 0..11, octave 0..6");
  if (f.root < -1 || f.root > 11 || f.top < -1 || f.top > 11 || f.bass < -1 || f.bass > 11 || f.topMidi < -1 ||
      f.topMidi > 127 || (f.topMidi != -1 && f.top != -1 && pc(f.topMidi) != f.top))
    throw std::invalid_argument("Check the root, top and bass pitches");
  if (f.color < ChordColor::Any || f.color >= ChordColor::Count) throw std::invalid_argument("Invalid color");
  if (f.maxVoices < 0 || f.maxVoices > 16) throw std::invalid_argument("Voice limit must be 0..16");
  if (f.text.size() > 128) throw std::invalid_argument("Search needs at most 128 bytes");
  if (f.spacing != "auto" && std::find(voicings().begin(), voicings().end(), f.spacing) == voicings().end())
    throw std::invalid_argument("Unknown voicing " + f.spacing);
  if (seed.octave < -10 || seed.octave > 10) throw std::invalid_argument("Invalid octave shift");
  if (!std::is_sorted(previous.begin(), previous.end()) ||
      (!previous.empty() && (previous.front() < 0 || previous.back() > 127)))
    throw std::invalid_argument("Previous voices must be ascending MIDI notes");
}

// Try natural inversions before adding a separate bass. Auto preserves every
// tone, so a missing root or guide tone requires an explicit spacing choice.
constexpr std::string_view full[]{"close", "open", "drop2", "drop3", "drop24", "wide"};

std::optional<ChordResult> shapeFor(const Harmony& h, const ChordFilter& f, const Quality& q, Chord c, int root,
                                    std::vector<int> intervals, Notes scale, const std::vector<std::string>& terms,
                                    std::span<const int> previous) {
  const int top = f.topMidi < 0 ? f.top : pc(f.topMidi);
  if (f.spacing == "shell" && intervals.size() >= 4) intervals = {intervals[0], intervals[1], intervals[3]};
  if (f.spacing == "rootless" && intervals.size() > 1 && intervals.front() == 0) intervals.erase(intervals.begin());
  Notes classes;
  for (int n : intervals) classes.set(pc(n + root));
  if (top >= 0 && !classes[top]) return std::nullopt;
  if ((classes & f.avoid).any() || (f.inKey && (classes & ~scale).any())) return std::nullopt;
  const int count = static_cast<int>(intervals.size());
  const int bassTries = f.bass < 0 ? 1 : 2;
  for (int extra = 0; extra < bassTries; ++extra) {
    if (!extra && f.bass >= 0 && !classes[f.bass]) continue;
    c.bass = extra ? f.bass : -1;
    const int size = count + extra;
    if (size < 2 || (f.maxVoices && playPolyphony(c, size) > f.maxVoices) || !filterColor(f.color, q, size)) continue;
    auto mask = classes;
    if (extra) mask.set(f.bass);
    if ((mask & f.avoid).any() || (mask & f.keep) != f.keep || (f.inKey && (mask & ~scale).any())) continue;
    const int outside = static_cast<int>((mask & ~scale).count());
    const auto spacingCount = f.spacing == "auto" ? std::size(full) : 1;
    for (std::size_t j = 0; j < spacingCount; ++j) {
      c.voicing = f.spacing == "auto" ? full[j] : std::string_view(f.spacing);
      // If neither edge is pinned, every inversion has the same note classes.
      const int variants = top >= 0 || (!extra && f.bass >= 0) ? count : 1;
      for (int k = 0; k < variants; ++k) {
        Chord shape = c;
        shape.inversion = k;
        auto voiced = voiceChord(h, shape, previous);
        if (f.topMidi >= 0 && voiced.pitches.back() != f.topMidi) {
          // Use the unshifted shape when Smooth picked an inversion. Verify
          // the proposed register again through the exact audition path.
          const auto plainVoice = voiceChord(h, shape);
          const int diff = f.topMidi - plainVoice.pitches.back();
          if (diff % 12) continue;
          shape.octave += diff / 12;
          if (shape.octave < -10 || shape.octave > 10) continue;
          voiced = voiceChord(h, shape, previous);
          if (voiced.pitches.back() != f.topMidi) continue;
        }
        if (f.bass >= 0 && pc(voiced.pitches.front()) != f.bass) continue;
        if (top >= 0 && pc(voiced.pitches.back()) != top) continue;
        if (!filterText(terms, q, voiced, outside)) break;
        return ChordResult{std::move(shape), std::move(voiced), root, outside};
      }
      if (variants == 1 && top < 0) break;
    }
  }
  return std::nullopt;
}
}  // namespace

std::vector<int> trackerKeysAt(const Session& session, double row, int track) {
  const auto& song = session.song();
  if (!(row >= 0 && row < song.totalRows()) || track < -1 || track >= song.trackCount())
    throw std::invalid_argument("Choose a row and track in the song");
  const auto plan = session.timeline(song);
  const auto frame = plan->frameAt(row);
  std::bitset<128> active;
  for (const auto& e : plan->events) {
    if (e.frame > frame) break;
    if (e.velocity > 0 && e.note >= 0 && frame < e.until && (track < 0 || track == e.track) &&
        session.track(e.track).engine != EngineType::Drum)
      active.set(e.note);
  }
  std::vector<int> pitches;
  for (int i = 0; i <= 127; ++i)
    if (active.test(i)) pitches.push_back(i);
  return pitches;
}
std::string_view colorKey(ChordColor group) {
  constexpr std::string_view names[]{"any", "simple", "color", "rich", "airy", "tense"};
  static_assert(std::size(names) == static_cast<int>(ChordColor::Count));
  return group >= ChordColor::Any && group < ChordColor::Count ? names[static_cast<int>(group)] : "";
}
std::vector<ChordResult> findChords(const Harmony& h, const ChordFilter& f, const Chord& seed,
                                    std::span<const int> previous) {
  check(h, f, seed, previous);
  Notes scale;
  for (int n : scaleFor(h.scale).steps) scale.set(pc(n + h.key));
  if ((f.keep & f.avoid).any() || (f.inKey && (f.keep & ~scale).any())) return {};
  const auto terms = words(f.text);
  std::vector<ChordResult> result;
  for (int distance = 0; distance < 12; ++distance) {
    int root = pc(h.key + distance);
    if ((f.root >= 0 && f.root != root) || (f.inKey && !scale[root])) continue;
    Chord c = chordFromSymbol(h, pitchClass(root));
    // Use a diatonic spelling when the display's conventional chromatic
    // spelling is enharmonic to one of this scale's natural degrees.
    for (int i = 0; i < 7; ++i)
      if (pc(h.key + scaleFor(h.scale).steps[i]) == root) {
        c.degree = i + 1;
        c.accidental = 0;
        break;
      }
    c.rows = seed.rows;
    c.velocity = seed.velocity;
    c.strum = seed.strum;
    c.play = seed.play;
    c.gate = seed.gate;
    c.octave = seed.octave;
    for (const auto& q : qualities()) {
      if (q.id == "custom") continue;
      c.quality = q.id;
      auto intervals = chordIntervals(h, c);
      // Present a named chord only once when the scale also builds it.
      if (q.stack &&
          std::any_of(qualities().begin(), qualities().end(), [&](const auto& v) { return v.intervals == intervals; }))
        continue;
      if (auto candidate = shapeFor(h, f, q, c, root, std::move(intervals), scale, terms, previous))
        result.push_back(std::move(*candidate));
    }
  }
  auto score = [&](const auto& item) {
    // Start on an ordinary triad. Keep bare fifths available under Simple.
    return std::tuple{item.outside, item.chord.bass >= 0, std::max<std::size_t>(3, item.voice.pitches.size()),
                      pc(item.root - h.key), item.voice.pitches.size() == 2};
  };
  std::stable_sort(result.begin(), result.end(), [&](const auto& a, const auto& b) { return score(a) < score(b); });
  return result;
}
}  // namespace ion
