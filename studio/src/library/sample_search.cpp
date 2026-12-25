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
  if (token == "ride" || token == "crash" || token == "cymbal" || token == "cymbals" || token == "splash")
    return "cymbal";
  if (token == "tom" || token == "toms") return "tom";
  if (token == "perc" || token == "percussion" || token == "shaker" || token == "sticks" || token == "conga" ||
      token == "tambourine")
    return "percussion";
  if (token == "drum" || token == "drums" || token == "beat" || token == "break" || token == "breaks") return "drums";
  if (token == "sub" || token == "bass" || token == "bassline") return "bass";
  if (token == "keys" || token == "keyboard" || token == "piano" || token == "epiano" || token == "organ")
    return "keys";
  if (token == "synth" || token == "synths" || token == "arp" || token == "lead" || token == "pluck" || token == "pad")
    return "synth";
  if (token == "strings" || token == "string" || token == "violin" || token == "cello") return "strings";
  if (token == "gtr" || token == "guitar" || token == "guitars") return "guitar";
  if (token == "vox" || token == "vocal" || token == "vocals" || token == "voice" || token == "sung" ||
      token == "choir")
    return "vocal";
  if (token == "fx" || token == "sfx" || token == "riser" || token == "sweep" || token == "impact") return "fx";
  if (token == "texture" || token == "textures" || token == "field" || token == "ambience" || token == "atmo" ||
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
void hints(SampleEntry& e, std::string name, bool filename) {
  for (auto& c : name)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '#') c = ' ';
  std::istringstream words(name);
  std::string previous, part;
  sv category;
  while (words >> part) {
    const auto token = lower(part);
    auto type = classify(token);
    if (priority(type) > priority(category)) category = type;
    if (filename && e.key.empty()) e.key = pitch(part, previous == "key");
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
    if (e) e->key = key;
    return true;
  }
  if (term.starts_with("cat:")) {
    const auto c = term.substr(4);
    if (!includes(categories, c)) throw std::invalid_argument("unknown sample category");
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
  e.bpm = 0;
  e.key.clear();
  e.category.clear();
  hints(e, e.path.stem().string(), true);
  if (e.category.empty() || e.category == "loop") hints(e, e.path.parent_path().filename().string(), false);
  if (e.category.empty()) e.category = "other";
  std::istringstream parts(e.tags);
  for (std::string t; parts >> t;) {
    try {
      label(t, &e);
    } catch (const std::invalid_argument&) { /* ignore a damaged label */
    }
  }
  e.searchable = lower(e.path.string() + " " + e.category + " " + e.key + " " + e.tags + " " +
                       (e.bpm ? std::to_string(e.bpm) + "bpm" : ""));
}

namespace {
struct Term {
  enum Kind { Word, Tag, Category, Key, Starred, Channel, Rate, Length, Tempo, Extension, State } kind = Word;
  bool exclude = false;
  std::string value;
  double lo = 0, hi = 0;
  bool matches(const SampleEntry& e) const {
    auto inside = [&](double n) { return n > 0 && lo <= n && n <= hi; };
    switch (kind) {
      case Word:
        return e.searchable.find(value) != std::string::npos;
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
    }
    return false;
  }
};

Term parseTerm(std::string word) {
  Term t;
  t.exclude = word.size() > 1 && word.front() == '-';
  if (t.exclude) word.erase(0, 1);
  const auto split = word.find(':');
  auto field = word.substr(0, split);
  t.value = word.substr(split == std::string::npos ? 0 : split + 1);
  if (word == "*")
    t.kind = Term::Starred;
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
      t.value = pitch(t.value, true);
    } else if (field == "tag")
      t.kind = Term::Tag;
    else if (field == "ext")
      t.kind = Term::Extension;
    else if (field == "state")
      t.kind = Term::State;
    else if (field == "bpm" || field == "len" || field == "rate") {
      t.kind = field == "bpm" ? Term::Tempo : field == "rate" ? Term::Rate : Term::Length;
      const sv v = t.value;
      const auto sep = v.find("..");
      auto parse = [&](sv token) {
        double n;
        if (!number(token, n) || n < 0) throw std::invalid_argument("expected a number or range for " + field);
        return n;
      };
      if (sep == sv::npos)
        t.lo = t.hi = parse(v);
      else {
        t.lo = sep == 0 ? 0 : parse(v.substr(0, sep));
        t.hi = sep + 2 == v.size() ? 1e12 : parse(v.substr(sep + 2));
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
  if (!filter.category.empty() && !includes(categories, filter.category))
    throw std::invalid_argument("unknown sample category");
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
  for (std::size_t pos = 0; pos < entries.size(); ++pos) {
    const auto i = ordering.empty() ? pos : static_cast<std::size_t>(ordering[pos]);
    if (i >= entries.size()) throw std::invalid_argument("stale sample index");
    const auto& row = entries[i];
    if (!statusTerm && filter.status != "any" && row.status() != filter.status) continue;
    if (filter.starred && !row.starred) continue;
    if (!filter.category.empty() && filter.category != row.category) continue;
    if (std::all_of(terms.begin(), terms.end(), [&](const auto& term) { return term.matches(row) != term.exclude; }))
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
