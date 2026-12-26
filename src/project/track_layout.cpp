#include "project/track_layout.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>

#include "core/params.h"

namespace ion {
namespace {
using json = nlohmann::json;

class Layout {
 public:
  Layout(const std::vector<int>& from, int before) : where_(static_cast<std::size_t>(before)) {
    if (from.empty() || from.size() > kMaxTracks) throw std::invalid_argument("A song has 1 to 256 tracks");
    for (int i = 0; i < static_cast<int>(from.size()); ++i) {
      if (from[i] >= before || from[i] < -1) throw std::invalid_argument("No track " + std::to_string(from[i] + 1));
      if (from[i] >= 0) where_[static_cast<std::size_t>(from[i])].push_back(i + 1);
    }
  }
  // The numbers (from 1) that track `number` has now.
  const std::vector<int>& of(int number) const {
    static const std::vector<int> none;
    return number >= 1 && number <= static_cast<int>(where_.size()) ? where_[static_cast<std::size_t>(number - 1)] : none;
  }
  int first(int number) const { return of(number).empty() ? 0 : of(number).front(); }

  // "track3.fader" → "track5.fader"; other keys stay. Empty when the track is gone.
  std::vector<std::string> keys(const std::string& key) const {
    const auto dot = key.find('.');
    const int number = key.starts_with("track") && dot != key.npos ? trackNumber(std::string_view(key).substr(5, dot - 5)) : 0;
    if (!number) return {key};
    std::vector<std::string> out;
    for (int n : of(number)) out.push_back("track" + std::to_string(n) + key.substr(dot));
    return out;
  }

  // Every item of `list` once for each place its track went.
  void items(json& owner, const char* key) const {
    if (!owner.is_object() || !owner.contains(key)) return;
    json out = json::array();
    for (auto& item : owner[key])
      for (int n : of(item.value("track", 0))) {
        out.push_back(item);
        out.back()["track"] = n;
      }
    owner[key] = std::move(out);
  }
  void curves(json& owner) const {
    if (!owner.contains("automation")) return;
    json out = json::array();
    for (auto& lane : owner["automation"])
      for (auto& key : keys(lane.value("target", std::string()))) {
        out.push_back(lane);
        out.back()["target"] = key;
      }
    owner["automation"] = std::move(out);
  }
  // Settings that name a track: a ducking source or a sidechain input.
  void source(json& params, const char* key) const {
    if (params.is_object() && params.contains(key) && params[key].is_number())
      params[key] = first(static_cast<int>(params[key].get<double>()));
  }
  void strip(json& strip) const {
    if (!strip.is_object()) return;
    if (strip.contains("mixer")) source(strip["mixer"], "duck.source");
    if (strip.contains("inserts") && strip["inserts"].is_array())
      for (auto& insert : strip["inserts"])
        if (insert.contains("params")) source(insert["params"], "key");
  }

 private:
  std::vector<std::vector<int>> where_;
};
}  // namespace

json trackLayout(json document, const std::vector<int>& from) {
  auto& song = document.at("song");
  const json names = song.at("track_names");
  const Layout layout(from, static_cast<int>(names.size()));

  json renamed = json::array();
  std::set<int> named;
  for (int t : from) {
    renamed.push_back(t < 0 ? json("") : names.at(static_cast<std::size_t>(t)));
    if (t >= 0 && !named.insert(t).second)
      if (auto name = renamed.back().get<std::string>(); !name.empty() && name.size() <= 43) renamed.back() = name + " copy";
  }
  song["track_names"] = std::move(renamed);
  for (auto& pattern : song["patterns"]) {
    layout.items(pattern, "notes");
    layout.items(pattern, "clips");
    layout.curves(pattern);
  }
  layout.items(song, "clips");
  layout.curves(song);
  if (song.contains("cues"))
    for (auto& cue : song["cues"]) cue["track"] = layout.first(cue.value("track", 0));
  if (song.contains("midi_out")) {
    json routes = json::object();
    for (auto& [key, value] : song["midi_out"].items()) {
      const int number = key.starts_with("track") ? trackNumber(std::string_view(key).substr(5)) : 0;
      if (!number)
        routes[key] = value;
      else if (const int n = layout.first(number))  // an output channel belongs to one track
        routes["track" + std::to_string(n)] = value;
    }
    song["midi_out"] = std::move(routes);
  }

  // The tracks' sounds. New ones and copies listen on MIDI channels nobody uses.
  layout.items(document, "tracks");
  std::set<int> channels, present, seen;
  for (auto& track : document["tracks"]) {
    const int channel = track.value("channel", 0), old = from[track["track"].get<std::size_t>() - 1];
    if (channel && !seen.insert(old).second)
      track["channel"] = 0;
    else
      channels.insert(channel);
    present.insert(track["track"].get<int>());
  }
  auto channel = [&] {
    for (int c = 1; c <= 16; ++c)
      if (channels.insert(c).second) return c;
    return 0;
  };
  for (auto& track : document["tracks"])
    if (track.value("channel", 0) == 0 && from[track["track"].get<std::size_t>() - 1] >= 0 &&
        layout.first(from[track["track"].get<std::size_t>() - 1] + 1) != track["track"].get<int>())
      track["channel"] = channel();
  for (int n = 1; n <= static_cast<int>(from.size()); ++n)
    if (!present.contains(n)) document["tracks"].push_back({{"track", n}, {"engine", "none"}, {"channel", channel()}});
  std::sort(document["tracks"].begin(), document["tracks"].end(),
            [](const json& a, const json& b) { return a["track"].get<int>() < b["track"].get<int>(); });

  for (auto& track : document["tracks"]) layout.strip(track);
  if (document.contains("master")) layout.strip(document["master"]);
  for (const char* list : {"returns", "groups"})
    if (document.contains(list))
      for (auto& strip : document[list]) layout.strip(strip);
  if (document.contains("cc")) {
    json kept = json::array();
    for (auto& mapping : document["cc"])
      if (const auto keys = layout.keys(mapping.value("target", std::string())); !keys.empty()) {
        kept.push_back(mapping);
        kept.back()["target"] = keys.front();
      }
    document["cc"] = std::move(kept);
  }
  if (document.contains("rec")) {
    auto& rec = document["rec"];
    if (rec.contains("tracks")) {
      json kept = json::array();
      for (auto& n : rec["tracks"])
        if (const int now = layout.first(n.get<int>())) kept.push_back(now);
      rec["tracks"] = std::move(kept);
    }
    if (rec.contains("track")) rec["track"] = std::max(1, layout.first(rec["track"].get<int>()));
  }
  if (document.contains("mixes"))
    for (auto& mix : document["mixes"])
      for (const char* part : {"inserts", "params"}) {
        json moved = json::object();
        for (auto& [key, value] : mix[part].items())
          for (const auto& now : layout.keys(key)) {
            moved[now] = value;
            if (now.ends_with(".duck.source") || (now.find(".fx") != now.npos && now.ends_with(".key"))) layout.source(moved, now.c_str());
          }
        mix[part] = std::move(moved);
      }
  return document;
}
}  // namespace ion
