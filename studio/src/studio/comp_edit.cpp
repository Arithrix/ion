#include "studio/comp_edit.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "project/pass_files.h"
#include "project/session.h"
#include "studio/comp.h"

namespace ion {
namespace {
using nlohmann::json;
void need(bool condition, const std::string& message) {
  if (!condition) throw std::invalid_argument(message);
}
int integer(const json& x, const std::string& name, int lower, int upper) {
  need(x.is_number_integer() && x.get<double>() >= lower && x.get<double>() <= upper,
       name + " must be an integer in " + std::to_string(lower) + ".." + std::to_string(upper));
  return x.get<int>();
}

struct Placement {
  int index = 0, order = 0, repeat = 0;
  CompGrid grid;
};
Placement placement(const Song& song, const PassSet& source, const json& fields) {
  auto name = fields.value("pattern", source.pattern);
  Placement place;
  place.index = song.index(name);
  need(place.index >= 0, "Unknown comp pattern " + name);
  const auto& pattern = song.patterns[place.index];
  const int row = fields.contains("row") ? integer(fields.at("row"), "row", 0, pattern.rows - 1) : source.first;
  const int track = fields.contains("track") ? integer(fields.at("track"), "track", 1, kTrackCount) - 1 : source.track;
  auto first = std::find_if(song.order.begin(), song.order.end(), [&](auto& e) { return e.pattern == name; });
  need(first != song.order.end(), "Arrange this pattern before placing a comp");
  place.order = fields.contains("order")
                    ? integer(fields.at("order"), "order", 0, static_cast<int>(song.order.size()) - 1)
                    : static_cast<int>(first - song.order.begin());
  need(song.order[place.order].pattern == name, "Comp order index must reference the destination pattern");
  place.repeat =
      fields.contains("repeat") ? integer(fields.at("repeat"), "repeat", 0, song.order[place.order].repeat - 1) : 0;
  // Only timing is used. No audio data or instruments need to be loaded.
  Song timing;
  timing.bpm = song.bpm;
  timing.swing = song.swing;
  timing.beatsPerBar = song.beatsPerBar;
  timing.rowsPerBeat = song.rowsPerBeat;
  timing.order = song.order;
  timing.patterns.resize(song.patterns.size());
  for (size_t i = 0; i < timing.patterns.size(); ++i) {
    timing.patterns[i].id = song.patterns[i].id;
    timing.patterns[i].rows = song.patterns[i].rows;
  }
  auto t = compileTimeline(timing, {}, {});
  place.grid = compGrid(*t, song.startRow(place.order, place.repeat) + row, track, source.rows);
  return place;
}
json summary(const PassSet& s) {
  auto info = passMetadata(s);
  info["file"] = s.file;
  return info;
}
}  // namespace

json takeReport(const Session& session, const json& options) {
  json result = {{"project", session.name()}, {"revision", session.revision()}};
  if (options.contains("revision"))
    need(options.at("revision") == session.revision(), "Take inspection revision is stale");
  if (!options.contains("file")) {
    need(options.empty() || (options.size() == 1 && options.contains("revision")),
         "Choose --file to inspect a placement");
    auto list = json::array();
    auto found = listPassSets(session.recordingsDir(), 101);
    for (const auto& s : found) {
      if (list.size() == 100) break;
      list.push_back(summary(s));
    }
    result["more"] = found.size() > list.size();
    result["sets"] = std::move(list);
    return result;
  }
  auto source = readPassSet(session.recordingsDir(), options.at("file").get<std::string>());
  result["source"] = summary(source);
  const auto& song = session.song();
  auto where = placement(song, source, options);
  const auto& p = song.patterns[where.index];
  const auto& g = where.grid;
  auto status = inspectComp(p, source, g);
  int links = 0;
  for (const auto& e : song.order)
    if (e.pattern == p.id) links += e.repeat;
  result["destination"] = {{"pattern", p.id},
                           {"order", where.order},
                           {"repeat", where.repeat},
                           {"row", g.row},
                           {"end", g.end()},
                           {"track", g.track + 1},
                           {"occurrences", links},
                           {"frames", g.at.back()},
                           {"overlaps", status.overlaps},
                           {"editable", status.editable()}};
  if (status.editable()) result["selection"] = {{"picks", status.prior.rows}, {"fade_ms", status.prior.fadeMs}};
  return result;
}

void compEdit(const Session& s, json& song, const json& op) {
  const auto source = readPassSet(s.recordingsDir(), op.at("file").get<std::string>());
  auto doc = readSong(song);
  auto where = placement(doc, source, op);
  CompPick pick;
  if (op.contains("fade_ms")) pick.fadeMs = integer(op.at("fade_ms"), "fade_ms", 0, 100);
  need(op.contains("picks") != op.contains("take"), "Supply one take or a picks array");
  if (op.contains("take"))
    pick.rows.assign(source.rows, integer(op.at("take"), "take", 1, source.count));
  else {
    const auto& rows = op.at("picks");
    need(rows.is_array() && static_cast<int>(rows.size()) == source.rows, "picks needs one number per recorded row");
    for (const auto& item : rows) pick.rows.push_back(integer(item, "picks[]", 0, source.count));
  }
  auto mode = op.value("mode", std::string("place"));
  need(mode == "place" || mode == "replace" || mode == "update", "Use place, update or replace for a comp");
  installComp(doc.patterns[where.index], source, where.grid, pick,
              mode == "replace"  ? CompMode::Replace
              : mode == "update" ? CompMode::Update
                                 : CompMode::Place);
  song.at("patterns").at(where.index)["clips"] = writeSong(doc).at("patterns").at(where.index).at("clips");
}
}  // namespace ion
