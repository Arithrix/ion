#include "studio/chord_read_json.h"

#include <nlohmann/json.hpp>
#include <stdexcept>

namespace ion {
namespace {
using json = nlohmann::json;
void require(bool ok, const std::string& message) {
  if (!ok) throw std::invalid_argument(message);
}
int integer(const json& fields, const char* key, int lo, int hi) {
  const auto& v = fields.at(key);
  require(v.is_number_integer() && v.get<double>() >= lo && v.get<double>() <= hi,
          std::string(key) + " must be an integer in " + std::to_string(lo) + ".." + std::to_string(hi));
  return v.get<int>();
}
}  // namespace

ChordSource chordSource(const Song& song, const json& fields) {
  ChordSource source;
  require(fields.is_object() && fields.contains("order") != fields.contains("pattern"),
          "Choose exactly one pattern ID or order index");
  if (fields.contains("order")) {
    const auto& entry = song.order.at(integer(fields, "order", 0, static_cast<int>(song.order.size()) - 1));
    source.pattern = entry.pattern;
    source.transpose = entry.transpose;
  } else
    source.pattern = fields.at("pattern").get<std::string>();
  source.track = integer(fields, "track", 1, kTrackCount) - 1;
  if (fields.contains("from")) source.from = integer(fields, "from", 0, kMaxRows - 1);
  if (fields.contains("end")) source.end = integer(fields, "end", 1, kMaxRows);
  if (fields.contains("minimum")) source.minimum = integer(fields, "minimum", 1, 12);
  if (fields.contains("window")) source.window = integer(fields, "window", 1, 64);
  source.fold = fields.value("fold", false);
  source.trim = !fields.value("full", false);
  return source;
}

json chordReadReport(const Song& song, const json& fields) {
  auto source = chordSource(song, fields);
  auto reading = readChords(song, source);
  Song temporary;
  temporary.harmony.draft = reading.slots();
  auto chords = writeSong(temporary).at("harmony").at("draft");
  auto stacks = json::array();
  for (std::size_t i = 0; i < reading.stacks.size(); ++i) {
    const auto& stack = reading.stacks[i];
    stacks.push_back({{"slot", i},
                      {"row", stack.row},
                      {"end", stack.row + stack.slot.rows},
                      {"name", stack.name},
                      {"degree", stack.voice.degree},
                      {"source_pitches", stack.pitches},
                      {"pitches", stack.voice.pitches},
                      {"chord", std::move(chords[i])},
                      {"differences", stack.differences}});
  }
  return {{"source", fields},
          {"pattern", source.pattern},
          {"transpose", source.transpose},
          {"first", reading.first},
          {"end", reading.end},
          {"exact", reading.exact()},
          {"ignored_attacks", reading.ignored},
          {"cuts", reading.cuts},
          {"held_before", reading.sustained},
          {"stacks", std::move(stacks)}};
}

void chordReadEdit(Song& song, const json& op) {
  auto source = chordSource(song, op);
  auto reading = readChords(song, source);
  auto action = op.at("action").get<std::string>();
  const auto dest = action == "append"    ? ChordDestination::Append
                    : action == "replace" ? ChordDestination::Replace
                    : action == "store"
                        ? ChordDestination::Idea
                        : throw std::invalid_argument("Choose append, replace or store for read_chords");
  require((dest == ChordDestination::Idea) == op.contains("name"), "Only store requires a name");
  const int from = op.contains("start_slot") ? integer(op, "start_slot", 0, kMaxDraftSlots - 1) : 0;
  const int count = op.contains("count") ? integer(op, "count", 1, kMaxDraftSlots) : -1;
  require(op.value("allow_changes", false) || reading.exact(from, count),
          "Reading includes omissions or simplified gestures. Inspect read-chords before setting allow_changes");
  keepReading(song.harmony, reading, dest, from, count, op.value("name", std::string{}));
}
}  // namespace ion
