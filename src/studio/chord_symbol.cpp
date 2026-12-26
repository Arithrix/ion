#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

#include "studio/harmony.h"
#include "studio/tones.h"

namespace ion {
ChordIdea saveIdea(const Harmony& h, std::string name) {
  return {std::move(name), h.key, h.octave, h.scale, h.smooth, h.draft};
}

void recallIdea(Harmony& h, const ChordIdea& idea) {
  h.key = idea.key;
  h.octave = idea.octave;
  h.scale = idea.scale;
  h.smooth = idea.smooth;
  h.draft = idea.draft;
}

namespace {
void substitute(std::string& s, std::string_view before, std::string_view after) {
  std::size_t i = 0;
  while ((i = s.find(before, i)) != std::string::npos) {
    s.replace(i, before.size(), after);
    i += after.size();
  }
}
std::string plain(std::string_view text) {
  if (text.size() > 96) throw std::invalid_argument("Chord symbol is too long");
  std::string s(text);
  substitute(s, "♭", "b");
  substitute(s, "♯", "#");
  substitute(s, "Δ", "maj");
  substitute(s, "△", "maj");
  substitute(s, "−", "-");
  std::erase_if(s, [](unsigned char c) { return std::isspace(c); });
  return s;
}

int pitch(std::string_view& s) {
  constexpr std::string_view letters = "CDEFGAB";
  static constexpr int notes[] = {0, 2, 4, 5, 7, 9, 11};
  auto i = s.empty() ? std::string::npos
                     : letters.find(static_cast<char>(std::toupper(static_cast<unsigned char>(s.front()))));
  if (i == std::string::npos) throw std::invalid_argument("Expected a note name from A to G");
  s.remove_prefix(1);
  int pc = notes[i];
  if (s.starts_with('#') || s.starts_with('b')) {
    pc += s.front() == 'b' ? -1 : 1;
    s.remove_prefix(1);
  }
  return (pc + 12) % 12;
}

std::string canonical(std::string s) {
  if (s == "M" || s == "M7" || s == "M9" || s == "M11" || s == "M13" || s.starts_with("M7#") || s.starts_with("M9#") ||
      s.starts_with("M13#"))
    s.replace(0, 1, "maj");
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (s == "-" || s.starts_with("-")) s.replace(0, 1, "m");
  if (s.starts_with("+")) s.replace(0, 1, "aug");
  if (s == "ø" || s == "ø7") s = "m7b5";
  if (s == "°" || s == "o") s = "dim";
  if (s == "°7" || s == "o7") s = "dim7";
  if (s == "sus") s = "sus4";
  substitute(s, "major", "maj");
  substitute(s, "minor", "m");
  substitute(s, "min", "m");
  std::erase_if(s, [](char c) { return c == '(' || c == ')' || c == ','; });
  if (s == "maj") s.clear();
  if (s == "69") s = "6/9";
  if (s == "m69") s = "m6/9";
  return s;
}
std::optional<std::string> knownQuality(std::string_view text) {
  const auto key = canonical(std::string(text));
  if (key.empty()) return std::string("major");
  // Canonical aliases never change. Avoid scanning the whole catalog for
  // every modifier in a batch of edits.
  static const auto aliases = [] {
    std::map<std::string, std::string> result;
    for (const auto& q : qualities()) {
      if (q.stack || q.id == "custom") continue;
      result.emplace(canonical(plain(q.id)), q.id);
      result.emplace(canonical(plain(q.symbol)), q.id);
    }
    return result;
  }();
  if (auto it = aliases.find(key); it != aliases.end()) return it->second;
  return std::nullopt;
}

void modifiers(std::vector<int>& tones, std::string_view text) {
  constexpr int steps[] = {0, 2, 4, 5, 7, 9, 11};
  std::set<std::string> seen;
  while (!text.empty()) {
    auto token = text;
    auto take = [&](std::string_view prefix) {
      if (!text.starts_with(prefix)) return false;
      text.remove_prefix(prefix.size());
      return true;
    };
    const bool add = take("add");
    const bool omit = !add && (take("no") || take("omit"));
    int shift = take("b") ? -1 : take("#") ? 1 : 0;
    if (text.empty() || text.front() < '1' || text.front() > '9')
      throw std::invalid_argument("Missing interval in chord modifier");
    int degree = 0;
    while (!text.empty() && text.front() >= '0' && text.front() <= '9') {
      degree = degree * 10 + text.front() - '0';
      if (degree > 22) throw std::invalid_argument("Use interval numbers 1 to 22");
      text.remove_prefix(1);
    }
    if (!seen.emplace(token.substr(0, token.size() - text.size())).second)
      throw std::invalid_argument("Duplicate chord modifier");
    const int natural = (degree - 1) / 7 * 12 + steps[(degree - 1) % 7];
    const int pitch = natural + shift;
    if (pitch < 0 || pitch > 36) throw std::invalid_argument("Tone outside 0 to 36 semitones");
    if (omit) {
      auto count = std::erase_if(tones, [&](int v) {
        if (v == pitch) return true;
        if (shift != 0) return false;
        return (degree == 3 && v == 3) || (degree == 5 && (v == 6 || v == 8)) || (degree == 7 && v == 10);
      });
      if (!count) throw std::invalid_argument("Omitted tone is absent from this chord");
    } else {
      // A bare accidental replaces the natural extension. Explicit add keeps
      // the existing natural tone as well, e.g. add-flat-nine on a ninth.
      if (!add && shift) std::erase(tones, natural);
      if (std::find(tones.begin(), tones.end(), pitch) == tones.end()) tones.push_back(pitch);
    }
    if (take(",") && text.empty()) throw std::invalid_argument("Missing chord modifier");
  }
}

Chord resolveQuality(const Harmony& h, Chord c, std::string_view shape) {
  if (shape.starts_with(',') || shape.ends_with(',') || shape.find(",,") != std::string_view::npos ||
      shape.find("(,") != std::string_view::npos || shape.find(",)") != std::string_view::npos)
    throw std::invalid_argument("Empty chord modifier");
  if (auto q = knownQuality(shape)) {
    c.quality = *q;
    return c;
  }
  // Fallback for combinations outside the catalog. Split a final modifier
  // group, or find the longest recognized base in a compact symbol.
  std::string tail;
  std::optional<std::string> base;
  if (shape.ends_with(')')) {
    const auto start = shape.rfind('(');
    if (start != std::string_view::npos) {
      base = knownQuality(shape.substr(0, start));
      tail = shape.substr(start + 1, shape.size() - start - 2);
    }
  } else {
    for (std::size_t cut = shape.size(); cut > 0;) {
      --cut;
      auto suffix = shape.substr(cut);
      if (suffix.starts_with('#') || suffix.starts_with('b') || suffix.starts_with("add") || suffix.starts_with("no") ||
          suffix.starts_with("omit")) {
        base = knownQuality(shape.substr(0, cut));
        if (base) {
          tail = suffix;
          break;
        }
      }
    }
  }
  if (!base || tail.empty())
    throw std::invalid_argument("Unknown chord suffix " + std::string(shape) + " · f opens the catalog");
  c.quality = *base;
  auto tones = chordIntervals(h, c);
  for (auto& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  modifiers(tones, tail);
  return withTones(h, c, std::move(tones));
}
}  // namespace

int parsePitchClass(std::string_view name) {
  auto text = plain(name);
  std::string_view s(text);
  int pc = pitch(s);
  if (!s.empty()) throw std::invalid_argument("Invalid note name " + text);
  return pc;
}

Chord chordFromSymbol(const Harmony& h, std::string_view symbol) {
  if (h.key < 0 || h.key > 11) throw std::invalid_argument("Invalid key");
  const auto& sc = scaleFor(h.scale);
  auto text = plain(symbol);
  std::string_view shape(text);
  const int root = pitch(shape);
  auto spelling = text.substr(0, text.size() - shape.size());
  spelling.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(spelling.front())));
  Chord c;
  // A slash followed by a pitch is a bass. A slash followed by a number
  // belongs to the quality, as in a six-nine chord.
  auto slash = shape.rfind('/');
  if (slash != std::string::npos && slash + 1 < shape.size() &&
      std::isalpha(static_cast<unsigned char>(shape[slash + 1]))) {
    c.bass = parsePitchClass(shape.substr(slash + 1));
    shape = shape.substr(0, slash);
  }
  int depth = 0;
  for (auto ch : shape) {
    if (ch == '(') ++depth;
    if (ch == ')') --depth;
    if (depth < 0 || depth > 1) throw std::invalid_argument("Unbalanced chord parentheses");
  }
  if (depth || shape.find("()") != std::string::npos) throw std::invalid_argument("Unbalanced chord parentheses");
  // Prefer the requested enharmonic spelling, then an unaltered degree.
  int best = 4;
  for (int degree = 1; degree <= 7; ++degree) {
    int offset = (root - h.key - sc.steps[degree - 1] + 30) % 12 - 6;
    if (std::abs(offset) > 1) continue;
    int score = std::abs(offset) + (plain(scaleNote(h, degree, offset)) == spelling ? 0 : 2);
    if (score < best) {
      c.accidental = offset;
      c.degree = degree;
      best = score;
    }
  }
  if (best == 4) throw std::invalid_argument("Cannot express this root in the current scale");
  return resolveQuality(h, std::move(c), shape);
}
}  // namespace ion
