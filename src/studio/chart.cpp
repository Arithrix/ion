#include "studio/chart.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <stdexcept>

namespace ion {
namespace {
constexpr std::array<std::string_view, 5> qualitiesBySize{"triad", "seventh", "ninth", "eleventh", "thirteenth"};
void check(bool ok, const std::string& message) {
  if (!ok) throw std::invalid_argument(message);
}
int number(std::string_view raw, int lo, int hi, const std::string& unit) {
  int value = 0;
  auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
  check(parsed.ec == std::errc{} && parsed.ptr == raw.data() + raw.size() && value >= lo && value <= hi,
        unit + " needs " + std::to_string(lo) + ".." + std::to_string(hi));
  return value;
}
std::string_view quality(int color) {
  auto it = std::find(kChartColors.begin(), kChartColors.end(), color);
  check(it != kChartColors.end(), "Degree extension must be 3, 7, 9, 11 or 13");
  return qualitiesBySize[it - kChartColors.begin()];
}
struct Token {
  std::string_view raw;
  size_t offset;
};
using Bar = std::vector<Token>;
std::vector<Bar> split(std::string_view line, bool bars) {
  std::vector<Bar> result(1);
  bool paren = false;
  size_t start = 0;
  int items = 0;
  for (size_t i = 0; i <= line.size(); ++i) {
    char c = i == line.size() ? ' ' : line[i];
    if (c == '(') {
      check(!paren, "Nested parentheses in chord symbol");
      paren = true;
    }
    if (c == ')') {
      check(paren, "Unexpected closing parenthesis");
      paren = false;
    }
    check(c != '\0', "Null byte in chord sheet");
    if (paren) continue;
    if (c != '|' && !std::isspace(static_cast<unsigned char>(c))) continue;
    if (start < i) {
      check(++items <= kMaxDraftSlots * 4, "Too many words in chord sheet");
      result.back().push_back({line.substr(start, i - start), start});
    }
    start = i + 1;
    if (bars && c == '|' && !result.back().empty()) result.emplace_back();
  }
  check(!paren, "Close the chord symbol with )");
  if (result.back().empty()) result.pop_back();
  check(!result.empty(), "Type a chord symbol or a degree from 1 to 7");
  return result;
}
struct Cell {
  Chord chord;
  int duration = 0;
  bool hold = false;
  size_t token = 0;
};
int parseToken(std::string_view text, Cell& cell, const Song& s, const Chart& spec, bool bars) {
  const auto& h = s.harmony;
  auto& ch = cell.chord;
  int copies = 1;
  auto repeat = text.find('*');
  if (repeat != std::string_view::npos) {
    copies = number(text.substr(repeat + 1), 1, kMaxDraftSlots, "Repeat");
    text = text.substr(0, repeat);
  }
  auto colon = text.find(':');
  auto name = text.substr(0, colon);
  check(!name.empty(), "Missing chord or degree");
  cell.hold = name == "-";
  bool ref = name.front() == '@';
  if (ref) {
    check(!h.draft.empty(), "No existing slots to reference");
    auto index = number(name.substr(1), 0, static_cast<int>(h.draft.size()) - 1, "Draft slot");
    ch = h.draft[index];
  } else if (std::isdigit(static_cast<unsigned char>(name.front()))) {
    ch.degree = number(name.substr(0, 1), 1, 7, "Scale degree");
    int n = spec.color;
    if (name.size() > 1) {
      check(name[1] == '.', "Use degree.extension such as 1.9");
      n = number(name.substr(2), 3, 13, "Degree extension");
    }
    ch.quality = quality(n);
  } else if (!cell.hold)
    ch = chordFromSymbol(h, name);
  bool duration = false, velocity = false, inversion = false, octave = false;
  while (colon != std::string_view::npos) {
    text.remove_prefix(colon + 1);
    colon = text.find(':');
    auto suffix = text.substr(0, colon);
    check(!suffix.empty(), "Missing value after colon");
    if (suffix.front() == 'v') {
      check(!velocity && !cell.hold, "Use one velocity per chord");
      ch.velocity = number(suffix.substr(1), 1, 127, "Velocity");
      velocity = true;
    } else if (suffix.front() == 'i') {
      check(!inversion && !cell.hold, "Use one inversion per chord");
      ch.inversion = number(suffix.substr(1), 0, 11, "Inversion");
      ch.octaves.clear();
      inversion = true;
    } else if (suffix.front() == 'o') {
      check(!octave && !cell.hold, "Use one octave per chord");
      ch.octave = number(suffix.substr(1), -10, 10, "Octave");
      ch.octaves.clear();
      octave = true;
    } else {
      check(!duration, "Use one duration per chord");
      const int factor = suffix.ends_with('b') ? s.rowsPerBeat : 1;
      if (suffix.ends_with('b')) suffix.remove_suffix(1);
      cell.duration = number(suffix, 1, kMaxRows / factor, factor > 1 ? "Beats" : "Rows") * factor;
      duration = true;
    }
  }
  if (!bars && !duration) cell.duration = ref ? ch.rows : (spec.rows ? spec.rows : s.rowsPerBeat);
  return copies;
}
std::string printable(Chord c, const Harmony& h, int i, bool& references) {
  // A short, self-contained name is useful only if it reconstructs the
  // *same settings*. Keep a source reference for a hand-voiced/custom slot.
  std::string token;
  const std::string duration = ":" + std::to_string(c.rows);
  std::string suffix;
  if (c.velocity != Chord{}.velocity) suffix += ":v" + std::to_string(c.velocity);
  if (c.inversion) suffix += ":i" + std::to_string(c.inversion);
  if (c.octave) suffix += ":o" + std::to_string(c.octave);
  c.rows = Chord{}.rows;
  c.velocity = Chord{}.velocity;
  c.inversion = 0;
  c.octave = 0;
  try {
    Chord reconstructed;
    if (auto it = std::find(qualitiesBySize.begin(), qualitiesBySize.end(), c.quality); it != qualitiesBySize.end()) {
      token = std::to_string(c.degree) + "." + std::to_string(kChartColors[it - qualitiesBySize.begin()]);
      reconstructed.degree = c.degree;
      reconstructed.quality = c.quality;
    } else {
      token = voiceChord(h, c).name;
      reconstructed = chordFromSymbol(h, token);
    }
    if (c == reconstructed && token.find_first_of("|*: \r\n\t") == std::string::npos) return token + duration + suffix;
  } catch (const std::invalid_argument&) {
  }
  references = true;
  return "@" + std::to_string(i);
}
}  // namespace
ChartResult applyChart(const Song& s, const Chart& spec) {
  check(spec.line.size() <= kMaxChartBytes, "Chord sheet exceeds 32 KiB");
  check(spec.rows >= 0 && spec.rows <= kMaxRows, "Use 1..512 rows per chord");
  check(s.rowsPerBeat >= 1 && s.rowsPerBeat <= 24 && s.beatsPerBar >= 1 && s.beatsPerBar <= 16,
        "Invalid project meter");
  check(std::find(kChartModes.begin(), kChartModes.end(), spec.mode) != kChartModes.end(), "Unknown chart mode");
  quality(spec.color);
  const bool bars = spec.line.find('|') != std::string::npos;
  check(!bars || !spec.rows, "Choose barlines or a fixed number of rows");
  auto groups = split(spec.line, bars);
  const int perBar = s.rowsPerBeat * s.beatsPerBar;
  ChartResult result;
  result.harmony = s.harmony;
  auto& draft = result.harmony.draft;
  int size = static_cast<int>(draft.size());
  if (spec.mode == "insert" || spec.mode == "slot") {
    check(spec.at >= 0 && spec.at <= size - (spec.mode == "slot"), "Choose a valid draft position");
    result.start = spec.at;
    result.removed = spec.mode == "slot" ? 1 : 0;
  } else {
    check(spec.at == -1, "Only insert and slot accept at");
    result.start = spec.mode == "append" ? size : 0;
    result.removed = spec.mode == "append" ? 0 : size;
  }
  std::vector<Chord> staged;
  int expanded = 0;
  for (const auto& group : groups) {
    std::vector<Cell> cells;
    int reserved = 0, shares = 0;
    if (bars) ++result.bars;
    for (const auto& token : group) {
      Cell cell;
      cell.token = token.offset;
      try {
        int count = parseToken(token.raw, cell, s, spec, bars);
        expanded += count;
        check(expanded <= kMaxDraftSlots * 4, "Too many repeats");
        for (int i = 0; i < count; ++i) cells.push_back(cell);
        if (cell.duration)
          reserved += count * cell.duration;
        else
          shares += count;
      } catch (const std::exception& ex) {
        throw std::invalid_argument("At byte " + std::to_string(token.offset + 1) + " · " + ex.what());
      }
    }
    int remaining = perBar - reserved;
    if (bars)
      check(remaining >= shares && (shares || !remaining),
            "Bar " + std::to_string(result.bars) + " must fit " + std::to_string(perBar) + " rows");
    for (auto& cell : cells) {
      int rows = cell.duration;
      if (!rows) {
        check(shares > 0, "Cannot divide this bar");
        rows = (remaining + shares - 1) / shares;
        remaining -= rows;
        --shares;
      }
      result.rows += rows;
      if (cell.hold) {
        check(!staged.empty(), "A hold needs a preceding chord in the sheet");
        auto& length = staged.back().rows;
        check(length + rows <= kMaxRows, "Tied chord exceeds 512 rows");
        length += rows;
      } else {
        check(size - result.removed + static_cast<int>(staged.size()) < kMaxDraftSlots, "Draft exceeds 128 slots");
        cell.chord.rows = rows;
        staged.push_back(std::move(cell.chord));
        result.tokens.push_back(cell.token);
      }
    }
  }
  result.count = static_cast<int>(staged.size());
  draft.erase(draft.begin() + result.start, draft.begin() + result.start + result.removed);
  draft.insert(draft.begin() + result.start, staged.begin(), staged.end());
  validateHarmony(result.harmony);
  return result;
}
std::string chartLine(const Harmony& h, bool& references) {
  references = false;
  std::string result;
  for (size_t i = 0; i < h.draft.size(); ++i) {
    if (i) result += " ";
    result += printable(h.draft[i], h, static_cast<int>(i), references);
  }
  return result;
}
}  // namespace ion
