#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <sstream>
#include <stdexcept>

#include "core/natural.h"
#include "library/sample_index.h"

namespace ion {
namespace {
using sv = std::string_view;
constexpr sv categories[] = {"kick", "snare", "clap",    "hat",    "cymbal", "tom", "percussion", "drums", "bass",
                             "keys", "synth", "strings", "guitar", "vocal",  "fx",  "texture",    "loop",  "other"};
constexpr sv sortNames[] = {"name", "shortest", "longest", "recent", "tempo", "folder"};

std::string lower(std::string str) {
  for (char& c : str) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return str;
}

// "perc", "hats" and "vox" are what people type.
sv categoryNamed(sv name) {
  const sv usual = name == "vox" || name == "vocals" ? "vocal" : name == "perc" ? "percussion" : name == "ambience" || name == "noise" ? "texture" : name;
  for (const auto c : categories)
    if (usual == c || (usual.size() > 1 && usual.back() == 's' && usual.substr(0, usual.size() - 1) == c)) return c;
  std::string all;
  for (const auto c : categories) all += (all.empty() ? "" : ", ") + std::string(c);
  throw std::invalid_argument("Unknown category " + std::string(name) + ". Choose " + all);
}
constexpr sv soundNames[] = {"dark", "bright", "short", "long",  "punchy", "soft",
                             "noisy", "tonal", "sub",   "busy", "sparse"};
bool includes(std::span<const sv> items, sv name) {
  return std::find(items.begin(), items.end(), name) != items.end();
}
bool digit(char c) {
  return c >= '0' && c <= '9';
}
template <typename T>
bool number(sv s, T& value) {
  const auto end = s.data() + s.size();
  const auto [p, ec] = std::from_chars(s.data(), end, value);
  return p == end && ec == std::errc{} && std::isfinite(value);
}

int tempo(sv token) {
  int value;
  return number(token, value) && value >= 20 && value <= 400 ? value : 0;
}
// Names a key one way: flats become the sharp below.
std::string sharp(std::string key) {
  if (key.size() < 2 || key[1] != 'b') return key;
  static constexpr sv flats = "DEGAB", sharps = "CDFGA";
  if (const auto at = flats.find(key[0]); at != sv::npos) return std::string(1, sharps[at]) + "#" + key.substr(2);
  return key[0] == 'C' ? "B" + key.substr(2) : "E" + key.substr(2);
}
std::string pitch(std::string token, bool explicitKey) {
  if (token.empty()) return {};
  const auto first = static_cast<char>(std::toupper(static_cast<unsigned char>(token.front())));
  if (first < 'A' || first > 'G') return {};
  const auto word = lower(token);
  std::string key(1, first);
  std::size_t i = 1;
  if (i < word.size() && (word[i] == 'b' || word[i] == '#')) key += word[i++];
  const sv end = sv(word).substr(i);
  if (end == "m" || end == "min" || end == "minor")
    key += "m";
  else if (end == "maj" || end == "major") {
  } else if (!end.empty() || (!explicitKey && token.front() != first))
    return {};
  return key;
}

sv classify(sv token) {
  // Prefer the most specific percussion terms, even for names with numbers.
  while (!token.empty() && digit(token.back())) token.remove_suffix(1);
  if (token == "kick" || token == "kicks" || token == "bd" || token == "bassdrum" || token == "kik") return "kick";
  if (token == "snare" || token == "snares" || token == "sd" || token == "rim" || token == "rimshot") return "snare";
  if (token == "clap" || token == "claps" || token == "snap" || token == "handclap") return "clap";
  if (token == "hat" || token == "hats" || token == "hh" || token == "hihat" || token == "hihats" ||
      token == "openhat" || token == "closedhat" || token == "ohh" || token == "chh")
    return "hat";
  if (token == "ride" || token == "crash" || token == "cymbal" || token == "cymbals" || token == "splash" ||
      token == "crashes" || token == "rides")
    return "cymbal";
  if (token == "tom" || token == "toms") return "tom";
  if (token == "perc" || token == "percussion" || token == "shaker" || token == "sticks" || token == "conga" ||
      token == "tambourine" || token == "bongo" || token == "bongos" || token == "congas" || token == "shakers" ||
      token == "cabasa" || token == "cowbell" || token == "woodblock" || token == "clave" || token == "triangle" ||
      token == "tabla" || token == "dholak" || token == "daf" || token == "ghatam" || token == "kanjira" ||
      token == "mridangam" || token == "thavil" || token == "khamak" || token == "djembe")
    return "percussion";
  if (token == "drum" || token == "drums" || token == "beat" || token == "break" || token == "breaks" ||
      token == "top" || token == "tops" || token == "drumloop" || token == "breakbeat")
    return "drums";
  if (token == "sub" || token == "bass" || token == "bassline" || token == "basses" || token == "reese") return "bass";
  if (token == "keys" || token == "keyboard" || token == "piano" || token == "epiano" || token == "organ" ||
      token == "rhodes" || token == "wurli" || token == "clav" || token == "clavi")
    return "keys";
  if (token == "synth" || token == "synths" || token == "arp" || token == "lead" || token == "pluck" || token == "pad" ||
      token == "chord" || token == "chords" || token == "stab" || token == "stabs" || token == "leads" ||
      token == "arps" || token == "plucks" || token == "pads")
    return "synth";
  if (token == "strings" || token == "string" || token == "violin" || token == "cello") return "strings";
  if (token == "gtr" || token == "guitar" || token == "guitars") return "guitar";
  if (token == "vox" || token == "vocal" || token == "vocals" || token == "voice" || token == "sung" ||
      token == "choir" || token == "adlib" || token == "adlibs" || token == "acapella")
    return "vocal";
  if (token == "fx" || token == "sfx" || token == "riser" || token == "sweep" || token == "impact" ||
      token == "risers" || token == "sweeps" || token == "impacts" || token == "downer" || token == "downlifter" ||
      token == "uplifter")
    return "fx";
  if (token == "texture" || token == "textures" || token == "field" || token == "ambience" || token == "atmo" ||
      token == "atmosphere" || token == "atmospheres" || token == "drone" || token == "drones" || token == "foley" ||
      token == "noise")
    return "texture";
  if (token == "loop" || token == "loops") return "loop";
  return {};
}
int priority(sv category) {
  if (category == "kick" || category == "snare" || category == "clap" || category == "hat" || category == "tom" ||
      category == "cymbal")
    return 4;
  if (category == "drums" || category == "percussion") return 2;
  if (category == "loop") return 1;
  return category.empty() ? 0 : 3;
}
// The type a folder path names: the most specific word, the deepest when they tie.
std::string folderCategory(std::string path) {
  for (auto& c : path)
    if (!std::isalnum(static_cast<unsigned char>(c))) c = ' ';
  std::istringstream words(lower(path));
  sv best;
  for (std::string word; words >> word;)
    if (const auto type = classify(word); !type.empty() && priority(type) >= std::max(1, priority(best))) best = type;
  return std::string(best);
}
void hints(SampleEntry& e, std::string name, bool filename) {
  for (auto& c : name)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '#') c = ' ';
  std::istringstream words(name);
  std::string previous, part;
  sv category;
  bool first = true;
  while (words >> part) {
    const auto token = lower(part);
    auto type = classify(token);
    if (priority(type) > priority(category)) category = type;
    if (filename && e.key.empty()) e.key = pitch(part, previous == "key");
    if (filename && !e.bpm && first && token.size() >= 2 && token.size() <= 3 && !words.eof()) {
      // "124_top_anyways": packs put a loop's tempo first.
      if (const int n = tempo(token); n >= 60 && n <= 200 && e.info.seconds >= 60. / n * 3.9) e.bpm = n;
    }
    first = false;
    if (filename && !e.bpm) {
      if (token == "bpm")
        e.bpm = tempo(previous);
      else if (previous == "bpm")
        e.bpm = tempo(token);
      else if (token.ends_with("bpm"))
        e.bpm = tempo(sv(token).substr(0, token.size() - 3));
      else if (token.starts_with("bpm"))
        e.bpm = tempo(sv(token).substr(3));
    }
    previous = token;
  }
  if (e.category.empty() || (e.category == "loop" && !category.empty())) e.category = category;
}

bool label(sv term, SampleEntry* e) {
  if (term.starts_with("bpm:")) {
    const int value = tempo(term.substr(4));
    if (!value) throw std::invalid_argument("bpm tag expects 20–400");
    if (e) e->bpm = value;
    return true;
  }
  if (term.starts_with("key:")) {
    const auto key = pitch(std::string(term.substr(4)), true);
    if (key.empty()) throw std::invalid_argument("key tag expects a key such as Eb or F#m");
    if (e) e->key = sharp(key);
    return true;
  }
  if (term.starts_with("cat:")) {
    const auto c = categoryNamed(term.substr(4));
    if (e) e->category = c;
    return true;
  }
  return false;
}
}  // namespace

std::span<const std::string_view> sampleCategories() {
  return categories;
}
std::string_view sampleSortName(SampleOrder order) {
  auto i = static_cast<std::size_t>(order);
  if (i >= std::size(sortNames)) throw std::invalid_argument("unknown sample sort");
  return sortNames[i];
}

std::string sampleKey(const std::string& text) {
  return sharp(pitch(text, true));
}
int keyShift(const std::string& from, const std::string& to) {
  static constexpr int tones[] = {9, 11, 0, 2, 4, 5, 7};
  const auto root = [](const std::string& key) { return tones[key[0] - 'A'] + (key.size() > 1 && key[1] == '#'); };
  const bool a = from.ends_with('m'), b = to.ends_with('m');
  int shift = root(to) - root(from);
  if (a && !b) shift -= 3;  // Am belongs with C
  if (b && !a) shift += 3;
  return ((shift + 5) % 12 + 12) % 12 - 5;
}
std::optional<LoopLength> loopLength(double seconds, double bpm) {
  if (!(seconds > 0) || !(bpm > 0)) return {};
  const double beats = seconds * bpm / 60, whole = std::round(beats);
  if (whole >= 1 && std::abs(beats - whole) <= std::max(0.06, 0.01 * whole)) return LoopLength{whole, 0};
  // Whole bars of four, then a tail.
  if (const double bars = std::floor(beats / 4) * 4; bars >= 4) return LoopLength{bars, bars * 60 / bpm};
  return LoopLength{std::max(0.25, beats), 0};
}
std::span<const std::string_view> sampleSoundWords() {
  return soundNames;
}

std::vector<uint16_t> soundWords(std::span<const SampleEntry> entries) {
  std::vector<uint16_t> words(entries.size());
  std::vector<int> group;
  for (const bool loop : {false, true})
    for (const auto category : categories) {
      group.clear();
      for (std::size_t i = 0; i < entries.size(); ++i)
        if (entries[i].sound && entries[i].loop == loop && entries[i].category == category) group.push_back(static_cast<int>(i));
      if (group.empty()) continue;
      const auto grade = [&](auto&& value, int least, int most) {  // the lowest and highest quarter
        std::vector<float> sorted;
        for (int i : group) sorted.push_back(value(entries[i]));
        std::sort(sorted.begin(), sorted.end());
        const float a = sorted[sorted.size() / 4], b = sorted[sorted.size() - 1 - sorted.size() / 4];
        if (a >= b) return;
        for (int i : group) {
          const float v = value(entries[i]);
          if (least >= 0 && v <= a) words[i] |= static_cast<uint16_t>(1u << least);
          if (most >= 0 && v >= b) words[i] |= static_cast<uint16_t>(1u << most);
        }
      };
      grade([](const SampleEntry& e) { return e.sound->brightHz; }, 0, 1);
      if (loop)
        grade([](const SampleEntry& e) { return e.sound->hits; }, 10, 9);
      else
        grade([](const SampleEntry& e) { return e.sound->decayMs; }, 2, 3);
      grade([](const SampleEntry& e) { return e.sound->punchDb; }, -1, 4);
      grade([](const SampleEntry& e) { return e.sound->attackMs; }, -1, 5);
      grade([](const SampleEntry& e) { return e.sound->noise; }, -1, 6);
      for (int i : group) {
        if (entries[i].sound->clarity >= 0.85f && !loop) words[i] |= 1u << 7;
        if (entries[i].sound->sub >= 0.6f) words[i] |= 1u << 8;
        if (entries[i].sound->attackMs < 12) words[i] &= static_cast<uint16_t>(~(1u << 5));
      }
    }
  return words;
}

std::vector<int> alikeSamples(std::span<const SampleEntry> entries, const SampleEntry& target, std::vector<int> hits) {
  if (!target.sound) throw std::invalid_argument("not listened to yet: scan its folder");
  constexpr int kTraits = 10;
  const auto traits = [](const SampleEntry& e) {
    const auto& s = *e.sound;
    const auto lg = [](double v) { return std::log2(std::max(v, 1.0)); };
    return std::array<double, kTraits>{lg(s.brightHz), lg(s.brightHz) * 0.5, lg(s.decayMs), lg(s.attackMs) * 0.7, s.punchDb * 0.7,
                                       s.noise,        s.sub,                s.low * 0.7,   s.mid * 0.7,           s.high};
  };
  std::erase_if(hits, [&](int i) { return !entries[i].sound || entries[i].loop != target.loop || entries[i].path == target.path; });
  std::array<double, kTraits> mean{}, spread{};
  std::vector<std::array<double, kTraits>> all;
  for (int i : hits) all.push_back(traits(entries[i]));
  for (const auto& t : all)
    for (int k = 0; k < kTraits; ++k) mean[k] += t[k] / static_cast<double>(all.size());
  for (const auto& t : all)
    for (int k = 0; k < kTraits; ++k) spread[k] += (t[k] - mean[k]) * (t[k] - mean[k]) / static_cast<double>(all.size());
  const auto wanted = traits(target);
  std::vector<std::pair<double, int>> order;
  for (std::size_t n = 0; n < hits.size(); ++n) {
    double distance = 0;
    for (int k = 0; k < kTraits; ++k) distance += (all[n][k] - wanted[k]) * (all[n][k] - wanted[k]) / (spread[k] + 1e-6);
    order.emplace_back(distance, hits[n]);
  }
  std::sort(order.begin(), order.end());
  for (std::size_t n = 0; n < hits.size(); ++n) hits[n] = order[n].second;
  return hits;
}

std::string normalizeSampleTags(const std::string& text) {
  if (text.size() > 256 || std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; }))
    throw std::invalid_argument("tags must be at most 256 printable bytes");
  auto value = lower(text);
  for (char& c : value)
    if (c == ',') c = ' ';
  std::istringstream parts(value);
  std::string word, result;
  std::vector<std::string> seen;
  while (parts >> word) {
    if (word.front() == '#') word.erase(0, 1);
    if (word.empty()) continue;
    if (std::find(seen.begin(), seen.end(), word) != seen.end()) continue;
    if (word.size() > 48 || seen.size() >= 16) throw std::invalid_argument("up to 16 tags of 48 bytes each");
    if (label(word, nullptr)) {
      const auto prefix = word.substr(0, word.find(':') + 1);
      if (std::any_of(seen.begin(), seen.end(), [&](const auto& t) { return t.starts_with(prefix); }))
        throw std::invalid_argument("use a single " + prefix + " tag");
    }
    if (!result.empty()) result += ' ';
    result += word;
    seen.push_back(std::move(word));
  }
  return result;
}

void describeSample(SampleEntry& e) {
  e.name = e.path.filename().string();
  e.category = folderCategory(e.about.folder);
  if (e.about.folder.empty()) {
    e.bpm = 0;
    e.key.clear();
    e.category.clear();
  }
  const auto placed = e.category;
  hints(e, e.path.stem().string(), true);
  e.key = sharp(e.key);
  if (!placed.empty() && placed != "loop") e.category = placed;
  auto folder = e.path.parent_path();
  for (int up = 0; up < 3 && folder.has_filename() && (e.category.empty() || e.category == "loop"); ++up, folder = folder.parent_path())
    hints(e, folder.filename().string(), false);
  if (e.category.empty()) e.category = "other";
  // A loop says so, or its length is a whole number of beats at its tempo.
  const auto place = lower(e.about.folder.empty() ? e.path.string() : e.about.folder + "/" + e.name);
  const double beats = e.bpm ? e.info.seconds * e.bpm / 60 : 0;
  e.loop = place.find("loop") != std::string::npos || (beats > 3.9 && std::abs(beats - std::round(beats)) < 0.05);
  if (place.find("one-shot") != std::string::npos || place.find("one shot") != std::string::npos ||
      place.find("oneshot") != std::string::npos || place.find("one_shot") != std::string::npos) {
    e.loop = false;
    if (!placed.empty()) e.bpm = 0;  // a number in a hit's name isn't a tempo
  }
  std::istringstream parts(e.tags);
  for (std::string t; parts >> t;) {
    try {
      label(t, &e);
    } catch (const std::invalid_argument&) { /* ignore a damaged label */
    }
  }
  e.searchable = lower(e.path.string() + " " + e.category + " " + e.key + " " + e.tags + " " + e.about.words + " " +
                       e.about.genres + " " + e.about.pack + " " + e.about.folder + " " +
                       (e.bpm ? std::to_string(e.bpm) + "bpm" : ""));
}

namespace {
struct Term {
  enum Kind { Word, Tag, Category, Key, Starred, Channel, Rate, Length, Tempo, Extension, State, Loop, Genre, Is, Fits, Note } kind = Word;
  bool exclude = false;
  std::string value;
  double lo = 0, hi = 0;
  std::string other, root;  // the relative key, and the key's root with no mode
  // Short words have to begin one: "rim" isn't in "drone rims" twice, nor in "outerrim" at all.
  static bool wordIn(const std::string& text, const std::string& word) {
    if (word.size() > 3) return text.find(word) != std::string::npos;
    for (std::size_t at = 0; (at = text.find(word, at)) != std::string::npos; ++at)
      if (at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1])) || !std::isalpha(static_cast<unsigned char>(word[0]))) return true;
    return false;
  }
  bool matches(const SampleEntry& e, uint16_t words = 0) const {
    auto inside = [&](double n) { return n > 0 && lo <= n && n <= hi; };
    switch (kind) {
      case Word:
        return wordIn(e.searchable, value) || (!other.empty() && wordIn(e.searchable, other));
      case Tag: {
        sv tags = e.tags;
        while (!tags.empty()) {
          const auto n = tags.find(' ');
          if (tags.substr(0, n) == value) return true;
          if (n == sv::npos) break;
          tags.remove_prefix(n + 1);
        }
        return false;
      }
      case Key:
        return e.key == value;
      case Category:
        return e.category == value;
      case Starred:
        return e.starred;
      case Channel:
        return inside(e.info.channels);
      case Rate:
        return inside(e.info.rate);
      case Length:
        return inside(e.info.seconds);
      case Tempo:
        return inside(e.bpm);
      case Extension:
        return lower(e.path.extension().string()) == "." + value;
      case State:
        return e.status() == value;
      case Loop:
        return e.loop;
      case Genre:
        // The library's genres decide where it has them; the words of a pack are looser.
        return lower(e.about.genres.empty() ? e.about.words : e.about.genres).find(value) != std::string::npos;
      case Is:
        return words >> static_cast<int>(lo) & 1;
      case Fits:
        return !e.key.empty() && (e.key == value || e.key == other || e.key == root);
      case Note: {
        if (!e.sound || e.sound->note < 0) return false;
        const double off = std::fmod(e.sound->note - lo + 126, 12) - 6;  // −6…6 around the note
        return std::abs(off) < 0.5;
      }
    }
    return false;
  }
};

Term parseTerm(std::string word) {
  Term t;
  t.exclude = word.size() > 1 && word.front() == '-';
  if (t.exclude) word.erase(0, 1);
  if (word.starts_with("is:loop") || word.starts_with("is:one")) word.erase(0, 3);  // "loop" and "one-shot" are words of their own
  const auto split = word.find(':');
  auto field = word.substr(0, split);
  t.value = word.substr(split == std::string::npos ? 0 : split + 1);
  const auto toneOf = [](const std::string& key) {
    static constexpr int tones[] = {9, 11, 0, 2, 4, 5, 7};
    return tones[key[0] - 'A'] + (key.size() > 1 && key[1] == '#');
  };
  static constexpr sv names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (word == "*")
    t.kind = Term::Starred;
  else if (word == "rimshot" || word == "rimshots")
    t.value = "rimshot", t.other = "rim";
  else if (word == "loop" || word == "loops" || word == "one-shot" || word == "oneshot" || word == "one-shots") {
    t.kind = Term::Loop;
    if (word.starts_with("one")) t.exclude = !t.exclude;
  }
  else if (word == "mono" || word == "stereo") {
    t.kind = Term::Channel;
    t.lo = t.hi = word == "mono" ? 1 : 2;
  } else if (word.front() == '#' && word.size() > 1) {
    t.kind = Term::Tag;
    t.value = word.substr(1);
  } else if (split != std::string::npos) {
    if (field == "cat")
      t.kind = Term::Category;
    else if (field == "key") {
      t.kind = Term::Key;
      t.value = sharp(pitch(t.value, true));
    } else if (field == "fits" || field == "note") {
      t.value = sharp(pitch(t.value, true));
      if (t.value.empty()) throw std::invalid_argument(field + ": expects a key such as Eb or F#m");
      const int tone = toneOf(t.value);
      t.kind = field == "fits" ? Term::Fits : Term::Note;
      t.lo = tone;
      const bool minor = t.value.back() == 'm';
      t.root = names[tone];
      t.other = minor ? std::string(names[(tone + 3) % 12]) : std::string(names[(tone + 9) % 12]) + "m";
    } else if (field == "genre")
      t.kind = Term::Genre;
    else if (field == "is") {
      const auto it = std::find(std::begin(soundNames), std::end(soundNames), t.value);
      if (it == std::end(soundNames))
        throw std::invalid_argument("is: expects dark, bright, short, long, punchy, soft, noisy, tonal, sub, busy, sparse, loop or one-shot");
      t.kind = Term::Is;
      t.lo = static_cast<double>(it - std::begin(soundNames));
    } else if (field == "tag")
      t.kind = Term::Tag;
    else if (field == "ext")
      t.kind = Term::Extension;
    else if (field == "state")
      t.kind = Term::State;
    else if (field == "bpm" || field == "len" || field == "rate") {
      t.kind = field == "bpm" ? Term::Tempo : field == "rate" ? Term::Rate : Term::Length;
      const sv v = t.value;
      // 120..126, and 120-126 as people write it.
      const bool dots = v.find("..") != sv::npos;
      const auto sep = dots ? v.find("..") : v.find('-', 1);
      auto parse = [&](sv token) {
        double n;
        if (!number(token, n) || n < 0) throw std::invalid_argument("expected a number or range for " + field);
        return n;
      };
      if (sep == sv::npos)
        t.lo = t.hi = parse(v);
      else {
        t.lo = sep == 0 ? 0 : parse(v.substr(0, sep));
        t.hi = sep + (dots ? 2 : 1) == v.size() ? 1e12 : parse(v.substr(sep + (dots ? 2 : 1)));
      }
      if (t.lo > t.hi) throw std::invalid_argument("range ends before it begins");
    } else
      t.value = word;
    if (t.value.empty()) throw std::invalid_argument("supply a value for " + field);
  }
  return t;
}
}  // namespace

std::vector<int> sampleOrdering(std::span<const SampleEntry> entries, SampleOrder by) {
  SampleFilter all;
  all.status = "any";
  all.order = by;
  return findSamples(entries, all);
}
std::vector<int> findSamples(std::span<const SampleEntry> entries, const SampleFilter& filter,
                             std::span<const int> ordering) {
  constexpr sv states[] = {"any", "ready", "invalid", "long", "missing"};
  if (!includes(states, filter.status)) throw std::invalid_argument("unknown sample status");
  const std::string category(filter.category.empty() ? sv{} : categoryNamed(filter.category));
  if (filter.query.size() > 512) throw std::invalid_argument("search is limited to 512 bytes");
  std::vector<Term> terms;
  std::istringstream query(lower(filter.query));
  bool statusTerm = false;
  for (std::string w; query >> w;) {
    auto t = parseTerm(w);
    if (t.kind == Term::State) {
      if (!includes(states, t.value) || t.value == "any") throw std::invalid_argument("unknown sample status");
      statusTerm = true;
    }
    terms.push_back(std::move(t));
  }
  std::vector<int> hits;
  if (!ordering.empty() && ordering.size() != entries.size()) throw std::invalid_argument("stale sample ordering");
  hits.reserve(entries.size());
  std::vector<uint16_t> words;
  if (std::any_of(terms.begin(), terms.end(), [](const Term& t) { return t.kind == Term::Is; })) words = soundWords(entries);
  for (std::size_t pos = 0; pos < entries.size(); ++pos) {
    const auto i = ordering.empty() ? pos : static_cast<std::size_t>(ordering[pos]);
    if (i >= entries.size()) throw std::invalid_argument("stale sample index");
    const auto& row = entries[i];
    if (!statusTerm && filter.status != "any" && row.status() != filter.status) continue;
    if (filter.starred && !row.starred) continue;
    if (!category.empty() && category != row.category) continue;
    if (std::all_of(terms.begin(), terms.end(), [&](const auto& term) { return term.matches(row, words.empty() ? 0 : words[i]) != term.exclude; }))
      hits.push_back(static_cast<int>(i));
  }
  if (!ordering.empty()) return hits;
  std::sort(hits.begin(), hits.end(), [&](int x, int y) {
    const auto& a = entries[x];
    const auto& b = entries[y];
    switch (filter.order) {
      case SampleOrder::Shortest:
        if (a.info.seconds != b.info.seconds) return a.info.seconds < b.info.seconds;
        break;
      case SampleOrder::Longest:
        if (a.info.seconds != b.info.seconds) return a.info.seconds > b.info.seconds;
        break;
      case SampleOrder::Recent:
        if (a.modified != b.modified) return a.modified > b.modified;
        break;
      case SampleOrder::Tempo:
        if (a.bpm != b.bpm) return b.bpm == 0 || (a.bpm && a.bpm < b.bpm);
        break;
      case SampleOrder::Folder:
        return a.path < b.path;
      default:
        break;
    }
    if (naturalLess(a.name, b.name)) return true;
    if (naturalLess(b.name, a.name)) return false;
    return a.path < b.path;
  });
  return hits;
}
}  // namespace ion
