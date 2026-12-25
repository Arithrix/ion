#include "project/changes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

#include "project/history.h"
#include "studio/arrange.h"

namespace ion {
namespace {
using nlohmann::json;
using Item = const json*;
using Result = std::optional<json>;
using Table = std::map<std::string, Item>;

Item field(const json& obj, const std::string& key) {
  auto it = obj.find(key);
  return it == obj.end() ? nullptr : &*it;
}

bool same(Item a, Item b) {
  return a == b || (a && b && *a == *b);
}

std::string number(const json& value) {
  std::ostringstream out;
  out.precision(7);
  out << value.get<double>();
  return out.str();
}

std::string keyFor(const std::string& path) {
  if (path == "tracks") return "track";
  if (path == "mixes") return "name";
  if (path == "song.patterns") return "id";
  if (path == "song.cues") return "id";
  if (path == "song.harmony.ideas") return "name";
  if (path.ends_with(".inserts")) return "slot";
  if (path.ends_with(".pads")) return "pad";
  if (path.ends_with(".routes")) return "route";
  if (path.ends_with(".automation")) return "target";
  if (path.ends_with(".points")) return "row";
  return {};
}

Table index(const json& rows, const std::string& key, std::vector<std::string>& order, std::set<std::string>& seen) {
  Table out;
  for (const auto& row : rows) {
    const auto& id = row.at(key);
    std::string name = id.is_string() ? id.get<std::string>() : id.dump();
    if (!out.emplace(name, &row).second) throw std::invalid_argument("duplicate " + key + " in project");
    if (seen.insert(name).second) order.push_back(std::move(name));
  }
  return out;
}

using Cell = std::pair<int, int>;
using Cells = std::map<Cell, json>;
Cells cells(const json& notes, std::set<Cell>& keys) {
  Cells out;
  for (const auto& note : notes) {
    Cell key{note.at("row").get<int>(), note.at("track").get<int>()};
    keys.insert(key);
    out[key].push_back(note);
  }
  return out;
}

struct Details {
  static constexpr std::size_t limit = 2048;
  std::vector<std::string> rows;
  static std::string display(Item item) {
    if (!item) return "—";
    if (item->is_number()) return number(*item);
    if (item->is_array()) return "[" + std::to_string(item->size()) + "]";
    if (item->is_object()) return "{" + std::to_string(item->size()) + "}";
    return item->dump();
  }
  static std::string pitches(const json& events, std::size_t first, std::size_t end) {
    if (first == end) return "—";
    std::string text;
    for (std::size_t i = first; i < end; ++i) {
      const auto& e = events.at(i);
      if (i > first) text += " + ";
      const int note = e.at("note").get<int>();
      if (note < 0) {
        text += "cut";
        continue;
      }
      text += std::to_string(note) + " v" + number(e.at("velocity")) + " g" + number(e.at("gate"));
      if (e.contains("delay") && e.at("delay") != 0) text += " d" + number(e.at("delay"));
      if (e.contains("chance")) text += " " + number(e.at("chance")) + "%";
      if (e.contains("ratchet")) text += " ×" + number(e.at("ratchet"));
    }
    return text;
  }
  static Cell where(const json& notes, std::size_t i) {
    if (i == notes.size()) return {1000000, 1000000};
    const auto& entry = notes.at(i);
    return {entry.at("row").get<int>(), entry.at("track").get<int>()};
  }
  void notes(const std::string& path, const json& a, const json& b) {
    std::size_t x = 0, y = 0;
    while ((x < a.size() || y < b.size()) && rows.size() < limit) {
      auto cell = std::min(where(a, x), where(b, y));
      auto l = x, r = y;
      while (x < a.size() && where(a, x) == cell) ++x;
      while (y < b.size() && where(b, y) == cell) ++y;
      if (x - l == y - r && std::equal(a.begin() + l, a.begin() + x, b.begin() + r)) continue;
      auto title =
          path.substr(0, path.size() - 6) + " · T" + std::to_string(cell.second) + " r" + std::to_string(cell.first);
      rows.push_back(title + "   " + pitches(a, l, x) + " → " + pitches(b, r, y));
    }
  }
  void visit(const std::string& path, Item a, Item b) {
    if (rows.size() >= limit || same(a, b)) return;
    if ((a && a->is_object() && (!b || b->is_object())) || (!a && b->is_object())) {
      std::set<std::string> names;
      for (Item obj : {a, b})
        if (obj)
          for (auto it = obj->begin(); it != obj->end(); ++it) names.insert(it.key());
      for (const auto& key : names) {
        if (path.empty() && (key == "saved_at" || key == "saved_by")) continue;
        visit(path.empty() ? key : path + "." + key, a ? field(*a, key) : nullptr, b ? field(*b, key) : nullptr);
        if (rows.size() >= limit) return;
      }
      return;
    }
    if ((a && a->is_array() && (!b || b->is_array())) || (!a && b->is_array())) {
      const auto empty = json::array();
      if (!a) a = &empty;
      if (!b) b = &empty;
      if (path.ends_with(".notes")) return notes(path, *a, *b);
      if (auto key = keyFor(path); !key.empty()) {
        std::vector<std::string> order;
        std::set<std::string> seen;
        auto left = index(*a, key, order, seen), right = index(*b, key, order, seen);
        for (const auto& id : order) {
          visit(path + "[" + id + "]", left[id], right[id]);
          if (rows.size() >= limit) return;
        }
      } else {
        for (std::size_t i = 0; i < std::max(a->size(), b->size()) && rows.size() < limit; ++i)
          visit(path + "[" + std::to_string(i + ((path == "song.track_names" || path == "song.group_names") ? 1 : 0)) +
                    "]",
                i < a->size() ? &a->at(i) : nullptr, i < b->size() ? &b->at(i) : nullptr);
      }
      return;
    }
    rows.push_back(path + "   " + display(a) + " → " + display(b));
  }
};

struct Merge {
  std::vector<std::string>& conflicts;

  Result conflict(const std::string& path) {
    if (conflicts.size() < 100)
      conflicts.push_back(path);
    else if (conflicts.size() == 100)
      conflicts.emplace_back("More conflicts omitted");
    return std::nullopt;
  }

  // A whole stack is one decision. Two changes at a given position must
  // never create a third voicing, or combine a note with a cut command.
  json notes(const std::string& path, const json& base, const json& local, const json& incoming) {
    std::set<Cell> keys;
    auto b = cells(base, keys), l = cells(local, keys), r = cells(incoming, keys);
    auto out = json::array();
    for (auto key : keys) {
      const auto& a = b[key];
      const auto& x = l[key];
      const auto& y = r[key];
      if (x != y && x != a && y != a) {
        conflict(path + " row " + std::to_string(key.first) + " track " + std::to_string(key.second));
        continue;
      }
      for (const auto& note : x == a ? y : x) out.push_back(note);
    }
    return out;
  }

  Result visit(const std::string& path, Item base, Item local, Item incoming) {
    if (same(local, incoming) || same(base, incoming)) return local ? Result(*local) : std::nullopt;
    if (same(base, local)) return incoming ? Result(*incoming) : std::nullopt;
    // Inactive insert lists are omitted in track JSON.
    const json empty = json::array();
    if (path.starts_with("mixes[")) return conflict(path);  // a named reference mix is one decision
    if (path.ends_with(".inserts") || path == "mixes") {
      if (!base) base = &empty;
      if (!local) local = &empty;
      if (!incoming) incoming = &empty;
    }
    if (!base || !local || !incoming) return conflict(path);
    if (base->is_object() && local->is_object() && incoming->is_object()) {
      // A replacement insert or engine has a different set of parameters.
      // Never carry orphaned parameters onto the new processor.
      if (base->contains("type") &&
          (!same(field(*base, "type"), field(*local, "type")) || !same(field(*base, "type"), field(*incoming, "type"))))
        return conflict(path);
      std::set<std::string> keys;
      for (Item j : {base, local, incoming})
        for (auto it = j->begin(); it != j->end(); ++it) keys.insert(it.key());
      auto out = json::object();
      for (const auto& key : keys) {
        if (path.empty() && (key == "saved_at" || key == "saved_by")) {
          if (incoming->contains(key)) out[key] = incoming->at(key);
          continue;
        }
        auto value =
            visit(path.empty() ? key : path + "." + key, field(*base, key), field(*local, key), field(*incoming, key));
        if (value) out[key] = std::move(*value);
      }
      return out;
    }
    if (base->is_array() && local->is_array() && incoming->is_array()) {
      if (path.ends_with(".notes")) return notes(path, *base, *local, *incoming);
      auto out = json::array(), added = json::array();
      // One side may have added tracks; both or a removal is for a person to settle.
      const auto most = std::max(local->size(), incoming->size());
      if ((path == "song.track_names" || path == "song.group_names") && base->size() <= local->size() &&
          base->size() <= incoming->size() && (base->size() == local->size() || base->size() == incoming->size())) {
        const auto& longer = local->size() == most ? *local : *incoming;
        for (std::size_t i = base->size(); i < most; ++i) added.push_back(longer.at(i));
        for (std::size_t i = 0; i < base->size(); ++i) {
          auto value = visit(path + "[" + std::to_string(i + 1) + "]", &base->at(i), &local->at(i), &incoming->at(i));
          if (value) out.push_back(std::move(*value));
        }
        for (auto& name : added) out.push_back(std::move(name));
        return out;
      }
      if (auto key = keyFor(path); !key.empty()) {
        std::vector<std::string> order;
        std::set<std::string> seen;
        auto b = index(*base, key, order, seen);
        auto l = index(*local, key, order, seen);
        auto r = index(*incoming, key, order, seen);
        for (const auto& id : order) {
          auto value = visit(path + "[" + id + "]", b[id], l[id], r[id]);
          if (value) out.push_back(std::move(*value));
        }
        return out;
      }
    }
    // Unkeyed sequences (arrangement, drafts, favorites, clips, controller
    // mappings and program lists) have order-dependent semantics.
    return conflict(path);
  }
};

const json& get(const json& obj, const char* name) {
  static const json missing;
  const auto* v = field(obj, name);
  return v ? *v : missing;
}

// Device assignment and control routing are serialized in different parts
// of a project. A slot key such as track1.fx1.on is valid on multiple effect
// types. After merging, an edited binding must still reach the device that
// the editor saw, even if the replacement happens to expose the same key.
using Devices = std::map<std::string, std::string>;
Devices devices(const json& document) {
  Devices out;
  auto rack = [&](const std::string& name, const json& strip) {
    for (const auto& effect : get(strip, "inserts")) {
      const auto& type = get(effect, "type");
      if (type.is_string()) out[name + ".fx" + effect.at("slot").dump()] = type.get<std::string>();
    }
  };
  for (const auto& track : get(document, "tracks")) {
    auto name = "track" + track.at("track").dump();
    const auto& engine = get(track, "engine");
    if (engine.is_string()) out[name + "." + engine.get<std::string>()] = engine.get<std::string>();
    rack(name, track);
  }
  rack("master", get(document, "master"));
  for (const auto& [key, strip] : get(document, "groups").items()) rack(key, strip);
  for (const auto* bus : {"delay", "reverb"}) rack(bus, get(get(document, "returns"), bus));
  return out;
}

template <typename Visit>
void forBindings(const json& doc, Visit visit) {
  auto lanes = [&](const std::string& place, const json& owner) {
    for (const auto& lane : get(owner, "automation")) {
      if (!lane.value("enabled", true)) continue;
      const auto key = lane.at("target").get<std::string>();
      visit(place + ".automation[" + key + "]", key, lane);
    }
  };
  const auto& song = get(doc, "song");
  lanes("song", song);
  for (const auto& pattern : get(song, "patterns"))
    lanes("pattern[" + pattern.at("id").get<std::string>() + "]", pattern);
  for (const auto& cc : get(doc, "cc"))
    visit("CC[" + get(cc, "channel").dump() + "," + get(cc, "cc").dump() + "]", cc.value("target", ""), cc);
  for (const auto& track : get(doc, "tracks")) {
    auto name = "track" + track.at("track").dump();
    for (const auto& route : get(get(track, "mod"), "routes"))
      visit(name + ".route[" + get(route, "route").dump() + "]", name + "." + route.value("target", ""), route);
  }
}

void bindingConflicts(const json& base, const json& local, const json& incoming, const json& merged, Merge& report) {
  const auto final = devices(merged);
  const auto left = devices(local), right = devices(incoming);
  if (left == final && right == final) return;
  Table original;
  forBindings(base, [&](const auto& id, const auto&, const auto& item) { original.emplace(id, &item); });
  auto compare = [&](const json& doc, const Devices& rack) {
    if (rack == final) return;
    forBindings(doc, [&](const auto& id, const std::string& target, const json& item) {
      auto first = target.find('.');
      auto dot = first == std::string::npos ? first : target.find('.', first + 1);
      if (dot == std::string::npos) return;
      auto prefix = target.substr(0, dot);
      auto expected = rack.find(prefix);
      if (expected == rack.end()) return;
      auto actual = final.find(prefix);
      if (actual != final.end() && expected->second == actual->second) return;
      auto was = original.find(id);
      if (was != original.end() && same(was->second, &item)) return;
      report.conflict(id + " · " + expected->second + " replaced on " + prefix);
    });
  };
  compare(local, left);
  compare(incoming, right);
}

void summary(std::vector<std::string>& changes, const json& a, const json& b, const char* name,
             const std::string& label) {
  const auto& left = get(a, name);
  const auto& right = get(b, name);
  if (left == right) return;
  if (left.is_number() && right.is_number())
    changes.push_back(label + "  " + number(left) + " → " + number(right));
  else if (left.is_array() && right.is_array()) {
    if (left.size() != right.size())
      changes.push_back(label + "  " + std::to_string(left.size()) + " → " + std::to_string(right.size()));
    else
      changes.push_back(label + "  edited");
  } else
    changes.push_back(label + "  changed");
}

void summarizeTable(std::vector<std::string>& changes, const json& a, const json& b, const std::string& key,
                    const std::string& prefix) {
  if (a == b) return;
  std::vector<std::string> order;
  std::set<std::string> seen;
  auto left = index(a, key, order, seen), right = index(b, key, order, seen);
  for (const auto& id : order) {
    const std::string title = prefix + id;
    if (!left[id] || !right[id]) {
      changes.push_back(title + (!left[id] ? "  added" : "  removed"));
      continue;
    }
    const auto& old = *left[id];
    const auto& now = *right[id];
    if (old == now) continue;
    if (key == "name") {
      changes.push_back(title + "  updated");
    } else if (key == "track") {
      auto engine = now.value("engine", std::string());
      if (get(old, "engine") != get(now, "engine"))
        changes.push_back(title + "  " + old.value("engine", std::string()) + " → " + engine);
      else if (!engine.empty())
        summary(changes, old, now, engine.c_str(), title + "  instrument");
      for (const auto* k : {"channel", "inserts", "mixer", "mod", "frozen"}) summary(changes, old, now, k, title + "  " + k);
    } else {
      for (const auto* k : {"name", "rows", "notes", "automation", "clips"})
        summary(changes, old, now, k, title + "  " + k);
    }
  }
}
}  // namespace

nlohmann::json recallProject(const json& local, const json& version, const Recall& selection,
                             std::vector<std::string>& notices) {
  if (selection.part == Recall::Project) return version;
  auto result = local;
  if (selection.part == Recall::Harmony) {
    result["song"]["harmony"] = version.at("song").at("harmony");
    return result;
  }
  const auto prior = devices(version), now = devices(local);
  auto protect = [&](std::vector<Lane>& lanes) {
    int count = 0;
    for (auto& lane : lanes) {
      if (!lane.enabled) continue;
      auto first = lane.target.find('.');
      auto dot = first == std::string::npos ? first : lane.target.find('.', first + 1);
      if (dot == std::string::npos) continue;
      auto prefix = lane.target.substr(0, dot);
      const auto a = prior.find(prefix), b = now.find(prefix);
      if (a == prior.end() && b == now.end()) continue;
      if (a != prior.end() && b != now.end() && a->second == b->second) continue;
      lane.enabled = false;
      ++count;
    }
    return count;
  };
  auto source = readSong(version.at("song"));
  int disabled = 0;
  if (selection.part == Recall::Pattern) {
    auto before = readSong(local.at("song"));
    int from = source.index(selection.pattern);
    if (from < 0) throw std::invalid_argument("Version has no pattern " + selection.pattern);
    auto pattern = std::move(source.patterns[from]);
    disabled = protect(pattern.lanes);
    const int to = before.index(pattern.id);
    if (to < 0) {
      before.patterns.push_back(std::move(pattern));
      notices.push_back("Recovered an unlinked pattern · A adds it to the order");
      source = std::move(before);
    } else if (before.patterns[to].rows != pattern.rows) {
      source = before;
      source.patterns[to] = std::move(pattern);
      auto timing = followSections(before, source).message();
      if (!timing.empty()) notices.push_back(timing);
    } else {
      source = std::move(before);
      source.patterns[to] = std::move(pattern);
    }
  } else if (selection.part == Recall::Song) {
    disabled = protect(source.lanes);
    for (auto& p : source.patterns) disabled += protect(p.lanes);
  } else
    throw std::invalid_argument("Choose project, song, harmony or pattern");
  if (disabled)
    notices.push_back("Bypassed " + std::to_string(disabled) + " automation lane" + (disabled == 1 ? "" : "s") +
                      " for changed devices");
  normalizeSong(source);
  result["song"] = writeSong(source);
  return result;
}

nlohmann::json mergeProjects(const nlohmann::json& base, const nlohmann::json& local, const nlohmann::json& incoming,
                             std::vector<std::string>& conflicts) {
  conflicts.clear();
  Merge report{conflicts};
  auto result = report.visit("", &base, &local, &incoming);
  // Song automation, cues and song clips sit at rows of the whole song. If one
  // side moved the sections while the other changed what sits on them, neither
  // set of rows is right.
  auto sections = [](const nlohmann::json& doc) {
    auto out = nlohmann::json::array();
    std::map<std::string, nlohmann::json> rows;
    for (const auto& p : get(get(doc, "song"), "patterns")) rows[p.at("id").get<std::string>()] = get(p, "rows");
    for (const auto& o : get(get(doc, "song"), "order")) {
      const auto id = o.value("pattern", std::string());
      out.push_back({rows[id], o.value("repeat", 1)});
    }
    return out;
  };
  auto placed = [](const nlohmann::json& doc) {
    const auto& song = get(doc, "song");
    return nlohmann::json::array({get(song, "automation"), get(song, "cues"), get(song, "clips")});
  };
  if (result && conflicts.empty()) {
    const auto grid = sections(base);
    const auto what = placed(base);
    if ((sections(local) != grid && placed(incoming) != what && sections(incoming) != sections(local)) ||
        (sections(incoming) != grid && placed(local) != what && sections(incoming) != sections(local)))
      report.conflict("sections moved while song automation, cues or clips changed");
  }
  if (result && conflicts.empty()) bindingConflicts(base, local, incoming, *result, report);
  return result && conflicts.empty() ? std::move(*result) : nlohmann::json();
}

std::vector<std::string> detailProject(const nlohmann::json& base, const nlohmann::json& incoming) {
  Details result;
  result.visit("", &base, &incoming);
  for (auto& row : result.rows) {
    auto shorten = [&](std::string_view prefix, std::string_view shortName) {
      if (row.starts_with(prefix)) row.replace(0, prefix.size(), shortName);
    };
    shorten("song.patterns[", "Pattern [");
    shorten("song.track_names[", "Track name [");
    shorten("song.group_names[", "Group name [");
    shorten("tracks[", "T[");
    shorten("song.", "");
    for (auto& c : row)
      if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
  }
  if (result.rows.size() >= Details::limit) result.rows.emplace_back("Showing the first 2048 changes");
  return std::move(result.rows);
}

std::vector<std::string> summarizeProject(const nlohmann::json& base, const nlohmann::json& incoming) {
  std::vector<std::string> changes;
  const auto& a = get(base, "song");
  const auto& b = get(incoming, "song");
  summary(changes, a, b, "bpm", "Tempo");
  summary(changes, a, b, "rows_per_beat", "Rows per beat");
  summary(changes, a, b, "beats_per_bar", "Beats per bar");
  summary(changes, a, b, "swing", "Swing");
  summary(changes, a, b, "seed", "Seed");
  summary(changes, a, b, "note_chase", "Note chase");
  summary(changes, a, b, "midi_out", "MIDI output");
  summary(changes, a, b, "track_names", "Track names");
  summary(changes, a, b, "group_names", "Group names");
  summary(changes, a, b, "order", "Arrangement");
  summarizeTable(changes, get(a, "cues"), get(b, "cues"), "id", "Cue ");
  summary(changes, a, b, "automation", "Song automation");
  summary(changes, a, b, "clips", "Song audio");
  auto& h = get(a, "harmony");
  auto& g = get(b, "harmony");
  summary(changes, h, g, "draft", "Chord draft");
  summary(changes, h, g, "favorites", "Pinned chords");
  summary(changes, h, g, "ideas", "Saved chord drafts");
  summary(changes, h, g, "pads", "Chord pads");
  summary(changes, h, g, "pad_thru", "Chord pad through keys");
  for (const auto* k : {"key", "scale", "octave", "smooth"}) summary(changes, h, g, k, std::string("Harmony  ") + k);
  summarizeTable(changes, get(a, "patterns"), get(b, "patterns"), "id", "Pattern ");
  summarizeTable(changes, get(base, "tracks"), get(incoming, "tracks"), "track", "Track ");
  summary(changes, base, incoming, "master", "Master");
  summarizeTable(changes, get(base, "mixes"), get(incoming, "mixes"), "name", "Mix ");
  summary(changes, base, incoming, "returns", "Returns");
  summary(changes, base, incoming, "groups", "Submix groups");
  summary(changes, base, incoming, "cc", "Controller mappings");
  summary(changes, base, incoming, "programs", "Program list");
  summary(changes, base, incoming, "rec", "Recording setup");
  return changes;
}
}  // namespace ion
