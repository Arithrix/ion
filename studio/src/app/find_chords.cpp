#include "app/find_chords.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <stdexcept>

#include "project/session.h"
#include "studio/chord_search.h"
#include "studio/next_chord.h"

namespace ion {
namespace {
using nlohmann::json;
void require(bool ok, const std::string& error) {
  if (!ok) throw std::invalid_argument(error);
}
int integer(std::string_view s, int low, int high) {
  int n = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), n);
  require(r.ec == std::errc{} && r.ptr == s.data() + s.size() && n >= low && n <= high,
          "Expected an integer from " + std::to_string(low) + " to " + std::to_string(high));
  return n;
}
bool numeric(std::string_view text) {
  return !text.empty() && text.front() >= '0' && text.front() <= '9';
}
int pitch(std::string_view text) {
  return numeric(text) ? integer(text, 0, 127) % 12 : parsePitchClass(text);
}
void readNotes(std::bitset<12>& mask, std::string_view input) {
  for (;;) {
    auto split = input.find(',');
    const auto name = input.substr(0, split);
    require(!name.empty(), "Specify a comma-separated list of pitches");
    mask.set(pitch(name));
    if (split == std::string_view::npos) return;
    input.remove_prefix(split + 1);
  }
}
json noteNames(std::bitset<12> notes) {
  auto out = json::array();
  for (int i = 0; i < 12; ++i)
    if (notes[i]) out.push_back(pitchClass(i));
  return out;
}
}  // namespace

json chordSearchCommand(Session& s, const std::vector<std::string>& args) {
  const bool project = args.size() > 1 && !args[1].starts_with("--");
  Harmony h;
  Chord seed;
  if (project) {
    std::string error;
    require(validProjectName(args[1]), "Invalid project name");
    if (!s.load(args[1], error)) throw std::runtime_error(error);
    h = s.song().harmony;
    seed.rows = s.song().rowsPerBeat;
  }
  ChordFilter f;
  int offset = 0, limit = 24;
  int slot = static_cast<int>(h.draft.size());
  std::optional<double> row;
  int track = -1;
  std::set<std::string> seen;
  for (std::size_t i = project ? 2 : 1; i < args.size(); ++i) {
    const auto& key = args[i];
    require(seen.insert(key).second, "Duplicate option " + key);
    if (key == "--chromatic") {
      f.inKey = false;
      continue;
    }
    require(++i < args.size(), "Missing value after " + key);
    const auto& value = args[i];
    if (key == "--key" && !project)
      h.key = parsePitchClass(value);
    else if (key == "--scale" && !project)
      h.scale = value;
    else if (key == "--octave" && !project)
      h.octave = integer(value, 0, 6);
    else if (key == "--keep")
      readNotes(f.keep, value);
    else if (key == "--avoid")
      readNotes(f.avoid, value);
    else if (key == "--top") {
      if (numeric(value))
        f.topMidi = integer(value, 0, 127);
      else
        f.top = pitch(value);
    } else if (key == "--bass")
      f.bass = pitch(value);
    else if (key == "--root")
      f.root = pitch(value);
    else if (key == "--max-voices")
      f.maxVoices = integer(value, 1, 16);
    else if (key == "--voicing")
      f.spacing = value;
    else if (key == "--text")
      f.text = value;
    else if (key == "--color") {
      f.color = ChordColor::Count;
      for (int c = 0; c < static_cast<int>(ChordColor::Count); ++c)
        if (colorKey(static_cast<ChordColor>(c)) == value) f.color = static_cast<ChordColor>(c);
      require(f.color != ChordColor::Count, "Choose any, simple, color, rich, airy or tense");
    } else if (key == "--offset")
      offset = integer(value, 0, 1000000);
    else if (key == "--limit")
      limit = integer(value, 1, 128);
    else if (project && key == "--revision")
      require(value == s.revision(), "Revision changed, read the project again");
    else if (project && key == "--slot") {
      require(!h.draft.empty(), "No draft slots");
      slot = integer(value, 0, static_cast<int>(h.draft.size()) - 1);
      seed = h.draft[slot];
    } else if (project && key == "--at") {
      std::size_t used = 0;
      row = std::stod(value, &used);
      require(used == value.size() && std::isfinite(*row), "Invalid row");
    } else if (project && key == "--track")
      track = integer(value, 1, kTrackCount) - 1;
    else
      throw std::invalid_argument("Unknown or inapplicable find-chords option: " + key);
  }
  require(row || track < 0, "Use --track with --at");
  require((f.keep & f.avoid).none(), "A note cannot be kept and excluded");
  json input = json::array();
  if (row) {
    auto keys = trackerKeysAt(s, *row, track);
    require(!keys.empty(), "No held keys at the requested row");
    for (int n : keys) f.keep.set(n % 12);
    input = keys;
  }
  validateHarmony(h);
  std::vector<int> prev;
  if (h.smooth && slot > 0) prev = voiceDraft(h).at(slot - 1).pitches;
  auto matches = findChords(h, f, seed, prev);
  auto results = json::array();
  Song temp;
  temp.harmony.key = h.key;
  temp.harmony.scale = h.scale;
  temp.harmony.octave = h.octave;
  for (int i = offset; i < std::min(static_cast<int>(matches.size()), offset + limit); ++i) {
    const auto& m = matches[i];
    temp.harmony.draft = {m.chord};
    const auto saved = writeSong(temp).at("harmony").at("draft").front();
    results.push_back({{"name", m.voice.name},
                       {"degree", m.voice.degree},
                       {"feel", m.voice.feel},
                       {"pitches", m.voice.pitches},
                       {"outside", m.outside},
                       {"root", m.root},
                       {"chord", saved}});
  }
  json out = {{"key", h.key},
              {"scale", h.scale},
              {"octave", h.octave},
              {"in_key", f.inKey},
              {"color", colorKey(f.color)},
              {"keep", noteNames(f.keep)},
              {"avoid", noteNames(f.avoid)},
              {"total", matches.size()},
              {"offset", offset},
              {"matches", std::move(results)}};
  if (project) {
    out["project"] = s.name();
    out["revision"] = s.revision();
    out["context"] = {{"slot", slot}, {"smooth", h.smooth}, {"replace", seen.contains("--slot")}};
  }
  if (row) out["input"] = std::move(input);
  return out;
}

json nextChordReport(const Song& song, const json& fields) {
  const auto& h = song.harmony;
  const int count = static_cast<int>(h.draft.size());
  require(!fields.contains("slot") || !fields.contains("insert"), "Choose --slot or --insert");
  NextRequest r;
  r.replace = fields.contains("slot");
  r.index = fields.value(r.replace ? "slot" : "insert", count);
  r.loop = fields.value("loop", false);
  r.borrow = fields.value("chromatic", false);
  r.keepBass = fields.value("keep-bass", false);
  r.keepTop = fields.value("keep-top", false);
  r.maxVoices = fields.value("max-voices", 0);
  require(!fields.contains("max-voices") || (r.maxVoices >= 1 && r.maxVoices <= 16), "Use 1–16 voices");
  auto direction = fields.value("direction", std::string("mix"));
  for (int i = 0; i < static_cast<int>(Direction::Count); ++i) {
    auto value = static_cast<Direction>(i);
    if (directionKey(value) == direction) r.direction = value;
  }
  require(directionKey(r.direction) == direction, "Use mix, settle, bright, dark, float, tension or surprise");
  auto color = fields.value("color", std::string("any"));
  for (int i = 0; i < static_cast<int>(ChordColor::Count); ++i) {
    auto value = static_cast<ChordColor>(i);
    if (colorKey(value) == color) r.color = value;
  }
  require(colorKey(r.color) == color, "Use any, simple, color, rich, airy or tense");
  const int offset = fields.value("offset", 0), limit = fields.value("limit", 7);
  require(limit >= 1 && limit <= 49 && offset >= 0 && offset <= 1000000, "Use a limit of 1–49 and offset of 0–1000000");
  auto list = nextChords(h, r, song.rowsPerBeat);
  int total = static_cast<int>(list.choices.size());
  auto result = json::array();
  Song temp;
  temp.harmony.key = h.key;
  temp.harmony.scale = h.scale;
  temp.harmony.octave = h.octave;
  for (int i = offset; i < std::min(total, offset + limit); ++i) {
    const auto& option = list.choices[i];
    const auto& m = option.result;
    temp.harmony.draft = {m.chord};
    auto saved = writeSong(temp).at("harmony").at("draft").front();
    json op = {
        {"op", "slot"}, {"action", r.replace ? "update" : "insert"}, {"index", r.index}, {"chord", std::move(saved)}};
    result.push_back({{"name", m.voice.name},
                      {"degree", m.voice.degree},
                      {"feel", m.voice.feel},
                      {"pitches", m.voice.pitches},
                      {"direction", directionKey(option.direction)},
                      {"outside", m.outside},
                      {"need", option.need},
                      {"why", option.why},
                      {"shared_tones", option.shared},
                      {"common_keys", option.common},
                      {"travel", option.travel},
                      {"operation", std::move(op)}});
  }
  auto neighbor = [&](int i) -> json {
    if (i < 0) return nullptr;
    return {{"index", i}, {"name", list.source[i].name}, {"pitches", list.source[i].pitches}};
  };
  return {{"written", false},
          {"key", h.key},
          {"scale", h.scale},
          {"octave", h.octave},
          {"smooth", h.smooth},
          {"index", r.index},
          {"replace", r.replace},
          {"loop", r.loop},
          {"rows", list.rows},
          {"previous", neighbor(list.left)},
          {"following", neighbor(list.right)},
          {"total", total},
          {"offset", offset},
          {"next_offset", offset + limit < total ? json(offset + limit) : json(nullptr)},
          {"choices", std::move(result)}};
}
}  // namespace ion
