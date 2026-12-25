#include "studio/steps.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <tuple>

namespace ion {
namespace {
void check(bool valid, const std::string& problem) {
  if (!valid) throw std::invalid_argument(problem);
}
bool digit(char c) {
  return c >= '0' && c <= '9';
}

int integer(std::string_view text, int min, int max, const std::string& label) {
  int value = 0;
  const char* end = text.data() + text.size();
  auto r = std::from_chars(text.data(), end, value);
  check(r.ptr == end && r.ec == std::errc{} && value >= min && value <= max,
        label + " needs a whole number " + std::to_string(min) + "–" + std::to_string(max));
  return value;
}

double real(std::string_view text, const char* label) {
  double value = 0;
  const char* end = text.data() + text.size();
  auto r = std::from_chars(text.data(), end, value);
  check(r.ptr == end && r.ec == std::errc{} && std::isfinite(value), std::string("Invalid ") + label);
  return value;
}

void validate(const Note& n) {
  check(n.note >= -1 && n.note <= 127, "Pitch outside MIDI 0–127");
  check(n.velocity >= 1 && n.velocity <= 127, "Velocity must be 1–127");
  check(n.gate >= .001 && n.gate <= kMaxRows, "Gate must be 0.001–512 rows");
  check(n.delay >= 0 && n.delay < 1, "Delay must be 0 to just under one row");
  check(n.chance >= 0 && n.chance <= 100, "Chance must be 0–100");
  check(n.ratchet >= 1 && n.ratchet <= 16, "Ratchet must be 1–16");
}
void sortAndCheck(std::vector<Note>& notes) {
  auto order = [](const Note& n) { return std::tie(n.row, n.track, n.delay, n.note); };
  std::sort(notes.begin(), notes.end(), [&](const Note& a, const Note& b) { return order(a) < order(b); });
  int count = 0;
  const Note* previous = nullptr;
  for (const auto& note : notes) {
    if (!previous || note.row != previous->row || note.track != previous->track) count = 0;
    if (++count > kMaxPoly) throw std::invalid_argument("More than 16 voices at row " + std::to_string(note.row));
    if (previous && order(note) == order(*previous))
      throw std::invalid_argument("Duplicate attack or cut at row " + std::to_string(note.row));
    previous = &note;
  }
}

void modifiers(Note& n, std::string_view suffix) {
  constexpr std::string_view fields = "vgdpr";
  std::array<bool, fields.size()> seen{};
  while (!suffix.empty()) {
    check(suffix[0] == ':' && suffix.size() >= 3, "Expected :v, :g, :d, :p or :r followed by a number");
    const auto field = suffix[1];
    auto index = fields.find(field);
    check(index != std::string_view::npos, "Use :v velocity, :g gate, :d delay, :p chance or :r ratchet");
    check(!seen[index], "Repeated modifier");
    seen[index] = true;
    suffix.remove_prefix(2);
    auto next = suffix.find(':');
    auto value = suffix.substr(0, next);
    switch (field) {
      case 'v':
        n.velocity = integer(value, 1, 127, "Velocity");
        break;
      case 'g':
        n.gate = real(value, "gate");
        break;
      case 'd':
        n.delay = real(value, "delay");
        break;
      case 'p':
        n.chance = integer(value, 0, 100, "Chance");
        break;
      case 'r':
        n.ratchet = integer(value, 1, 16, "Ratchet");
        break;
    }
    suffix.remove_prefix(value.size());
  }
}

struct Reader {
  const Harmony& harmony;
  const StepLine& line;
  int capacity;
  Note defaults;
  StepEdit edit;
  std::vector<Voiced> draft;
  std::size_t tie = 0;

  void add(Note note) {
    validate(note);
    check(line.mode != StepMode::Hit || note.note == line.hit, "Single-key editing only accepts the hit key");
    check(edit.written.size() - tie < kMaxPoly, "More than 16 voices in a step");
    note.row = line.from + edit.steps * line.stride;
    edit.written.push_back(note);
  }

  void attack(std::string_view token) {
    Note n = defaults;
    const bool chord = token.starts_with('[');
    if (chord) {
      const auto close = token.find(']');
      check(close != std::string_view::npos, "Close the chord symbol with ]");
      modifiers(n, token.substr(close + 1));
      auto shape = chordFromSymbol(harmony, token.substr(1, close - 1));
      for (auto key : voiceChord(harmony, shape).pitches) {
        n.note = key;
        add(n);
      }
      return;
    }
    auto end = token.find(':');
    auto key = token.substr(0, end);
    check(!key.empty(), "Missing pitch");
    if (key == "X") n.velocity = std::min(127, n.velocity + 20);
    if (key == "o") n.velocity = std::max(1, n.velocity - 40);  // a ghost note
    if (end != std::string_view::npos) modifiers(n, token.substr(end));
    if (key.starts_with('@')) {
      key.remove_prefix(1);
      const auto dot = key.find('.');
      int slot = integer(key.substr(0, dot), 0, kMaxDraftSlots - 1, "Draft slot");
      if (draft.empty()) draft = voiceDraft(harmony);
      check(slot < static_cast<int>(draft.size()), "Missing draft slot @" + std::to_string(slot));
      const auto& notes = draft[slot].pitches;
      if (dot == std::string_view::npos) {
        for (int value : notes) {
          n.note = value;
          add(n);
        }
      } else {
        auto voice = key.substr(dot + 1);
        int pos = voice == "low"    ? 1
                  : voice == "high" ? static_cast<int>(notes.size())
                                    : integer(voice, 1, static_cast<int>(notes.size()), "Draft voice");
        check(!notes.empty(), "Empty draft chord");
        n.note = notes[pos - 1];
        add(n);
      }
      return;
    }
    if (key == "!")
      n.note = -1;
    else if (key != "x" && key != "X" && key != "o")
      n.note = stepPitch(key);
    add(n);
  }

  void step(std::string_view token) {
    check(edit.steps < capacity, "Line extends past the end of the pattern");
    if (token == "-") {
      check(tie < edit.written.size(), "A tie follows an attack or another tie");
      for (size_t i = tie; i < edit.written.size(); ++i) {
        auto& n = edit.written[i];
        check(n.note >= 0 && n.ratchet == 1, "Cannot tie a cut or a ratchet");
        n.gate += line.stride;
        validate(n);
      }
    } else {
      tie = edit.written.size();
      if (token != ".") {
        while (true) {
          auto start = static_cast<size_t>(0);
          if (token.starts_with('[')) {
            auto close = token.find(']');
            check(close != std::string_view::npos, "Close the chord symbol with ]");
            start = close + 1;
          }
          auto plus = token.find('+', start);
          attack(token.substr(0, plus));
          if (plus == std::string_view::npos) break;
          token.remove_prefix(plus + 1);
        }
      }
    }
    ++edit.steps;
  }
  void group(std::string_view token) {
    auto times = token.rfind('*');
    const int count = times == std::string_view::npos ? 1 : integer(token.substr(times + 1), 1, kMaxRows, "Repeat");
    token = token.substr(0, times);
    check(!token.empty(), "Missing repeated token");
    const bool rhythm = token.find_first_not_of(".xXo!-") == std::string_view::npos;
    for (int i = 0; i < count; ++i) {
      if (rhythm) {
        for (size_t j = 0; j < token.size(); ++j) step(token.substr(j, 1));
      } else
        step(token);
    }
  }

  StepEdit parse(int rows) {
    constexpr std::string_view sep = " \t\r\n|";
    validate(defaults);
    std::string_view text = line.text;
    for (auto pos = text.find_first_not_of(sep); pos != std::string_view::npos; pos = text.find_first_not_of(sep)) {
      text.remove_prefix(pos);
      const auto length = text.find_first_of(sep);
      const auto token = text.substr(0, length);
      try {
        group(token);
      } catch (const std::invalid_argument& error) {
        throw std::invalid_argument("Step " + std::to_string(edit.steps + 1) + " · " + error.what());
      }
      text.remove_prefix(token.size());
    }
    check(edit.steps > 0, "Enter one or more steps");
    const int span = edit.steps * line.stride;
    edit.end = line.from + span * line.repeat;
    check(edit.end <= rows, "Repeated line extends past the end of the pattern");
    const size_t events = edit.written.size();
    edit.written.reserve(events * line.repeat);
    for (int i = 1; i < line.repeat; ++i) {
      for (size_t j = 0; j < events; ++j) {
        auto n = edit.written[j];
        n.row += i * span;
        edit.written.push_back(n);
      }
    }
    edit.steps *= line.repeat;
    sortAndCheck(edit.written);
    return std::move(edit);
  }
};

std::string decimal(double x) {
  std::array<char, 64> buffer{};
  auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), x, std::chars_format::general);
  if (result.ec != std::errc{}) throw std::runtime_error("Unprintable step value");
  return {buffer.data(), result.ptr};
}
std::string symbol(const Note& n, int hit, bool midi) {
  const bool struck = n.note >= 0 && n.note == hit;
  const std::string mark = n.velocity == 116 ? "X" : n.velocity == 56 ? "o" : "x";
  std::string word = n.note == -1 ? "!" : struck ? mark : midi ? std::to_string(n.note) : noteName(n.note);
  if (n.velocity != 96 && !(struck && mark != "x")) word += ":v" + std::to_string(n.velocity);
  if (n.gate != .9) word += ":g" + decimal(n.gate);
  if (n.delay != 0) word += ":d" + decimal(n.delay);
  if (n.chance != 100) word += ":p" + std::to_string(n.chance);
  if (n.ratchet != 1) word += ":r" + std::to_string(n.ratchet);
  return word;
}
}  // namespace

int stepPitch(std::string_view word) {
  check(!word.empty() && word.size() <= 12, "Use MIDI 0–127 or a pitch such as C3");
  if (digit(word.front())) return integer(word, 0, 127, "MIDI note");
  auto end = word.find_first_of("-0123456789");
  check(end != std::string_view::npos && end != 0, "Use a pitch with octave, a MIDI number or a chord in [ ]");
  auto name = word.substr(0, end);
  const int octave = integer(word.substr(end), -2, 8, "Octave");
  int pc = parsePitchClass(name);
  // Enharmonic spellings across the C boundary change octave too.
  if ((name.front() == 'B' || name.front() == 'b') && pc == 0) pc = 12;
  if ((name.front() == 'C' || name.front() == 'c') && pc == 11) pc = -1;
  const int key = pc + 12 * (octave + 2);
  check(key >= 0 && key <= 127, "Pitch outside MIDI 0–127");
  return key;
}

StepEdit expandSteps(const Harmony& h, const StepLine& line, int rows) {
  check(rows >= 1 && rows <= kMaxRows && line.track >= 0 && line.track < kMaxTracks && line.from >= 0 &&
            line.from < rows,
        "Choose a track and start row within the pattern");
  check(line.stride >= 1 && line.stride <= kMaxRows && line.repeat >= 1 && line.repeat <= kMaxRows,
        "Stride and repeat must be 1–512");
  check(line.text.size() <= kMaxStepText, "Step text exceeds 1 MiB");
  check(line.hit >= 0 && line.hit <= 127, "Hit key outside MIDI 0–127");
  check(line.mode == StepMode::Empty || line.mode == StepMode::Overlay || line.mode == StepMode::Replace ||
            line.mode == StepMode::Hit,
        "Invalid step mode");
  Note defaults{0,          line.track,  line.hit,    line.velocity, line.gate.value_or(.9 * line.stride),
                line.delay, line.chance, line.ratchet};
  Reader reader{h, line, (rows - line.from) / line.stride, defaults, {}, {}};
  return reader.parse(rows);
}

StepEdit applySteps(const Pattern& p, const Harmony& h, const StepLine& line) {
  auto result = expandSteps(h, line, p.rows);
  result.notes.reserve(p.notes.size() + result.written.size());
  for (const auto& n : p.notes) {
    if (n.row >= line.from && n.row < result.end && n.track == line.track) {
      if (line.mode == StepMode::Empty)
        throw std::invalid_argument("Row " + std::to_string(n.row) + " is occupied · choose Overlay, Replace or Hit");
      if (line.mode == StepMode::Replace || (line.mode == StepMode::Hit && n.note == line.hit)) {
        ++result.removed;
        continue;
      }
    }
    result.notes.push_back(n);
  }
  result.notes.insert(result.notes.end(), result.written.begin(), result.written.end());
  sortAndCheck(result.notes);
  return result;
}

StepLine readSteps(const Pattern& pattern, int track, int from, int end, int beat, int pitch, bool midi) {
  check(track >= 0 && track < kMaxTracks && from >= 0 && end <= pattern.rows && from < end && beat > 0 &&
            pitch >= -1 && pitch <= 127,
        "Choose an ordered range, track and optional MIDI key");
  StepLine line;
  line.track = track;
  line.from = from;
  line.mode = pitch < 0 ? StepMode::Replace : StepMode::Hit;
  if (pitch >= 0) line.hit = pitch;
  std::vector<std::string> steps(static_cast<size_t>(end - from));
  int count = 0;
  for (const auto& n : pattern.notes) {
    if (n.track != track || n.row < from || n.row >= end || (pitch >= 0 && n.note != pitch)) continue;
    auto& s = steps[n.row - from];
    if (!s.empty()) s += "+";
    s += symbol(n, pitch, midi);
    ++count;
  }
  if (!count) {
    line.text = end - from > 4 ? ".*" + std::to_string(end - from) : std::string(static_cast<size_t>(end - from), '.');
    return line;
  }
  bool compact = false;
  for (int i = from; i < end; ++i) {
    const auto& s = steps[i - from];
    bool rhythm = s.empty() || s == "x" || s == "X" || s == "o" || s == "!";
    if (i > from) {
      if (i % beat == 0)
        line.text += " | ";
      else if (!compact || !rhythm)
        line.text += " ";
    }
    line.text += s.empty() ? "." : s;
    compact = rhythm;
  }
  check(line.text.size() <= kMaxStepText, "Step text exceeds 1 MiB");
  return line;
}
}  // namespace ion
