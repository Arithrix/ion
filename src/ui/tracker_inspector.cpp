#include "ui/tracker_inspector.h"

#include <algorithm>
#include <cmath>

#include "studio/polyphony.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
Element shortcut(Context& c, const std::string& key, const std::string& description, const Event& event, Color ink) {
  return c.button(hbox({text(" " + key) | size(WIDTH, EQUAL, 5) | bold | color(ink),
                        text(description) | color(palette::text), filler()}),
                  event);
}
Element caption(const std::string& name, Color ink = palette::dim) {
  return text(" " + fit(name, 24)) | color(ink);
}
}  // namespace

bool TrackerInspector::fresh(Context& c) const {
  const auto& song = c.session.song();
  if (song.patterns.size() != 1 || song.order.size() != 1 || !song.harmony.draft.empty() || !song.clips.empty() ||
      !song.lanes.empty() || !song.cues.empty())
    return false;
  const auto& pattern = song.patterns.front();
  if (!pattern.notes.empty() || !pattern.clips.empty() || !pattern.lanes.empty()) return false;
  for (int i = 0; i < c.session.trackCount(); ++i) {
    if (c.session.track(i).engine != EngineType::None || song.midiOut.tracks[i].channel || !song.names[i].empty())
      return false;
  }
  return true;
}
int TrackerInspector::width(Context& c) const {
  if (c.width < 54 || c.height < 17) return 0;
  return visible_.value_or(c.width >= 120 || (c.width >= 108 && fresh(c))) ? 28 : 0;
}
void TrackerInspector::toggle(Context& c) {
  if (c.width < 54 || c.height < 17) {
    c.flash = "Use at least 54 × 17 for the inspector";
    return;
  }
  visible_ = !width(c);
  c.flash = *visible_ ? "Inspector · { } move to events · F3 plays the row" : "F4 shows the inspector";
}
void TrackerInspector::toggleHolds(Context& c) {
  showHolds_ = !showHolds_;
  c.flash = showHolds_ ? "Written gates · ' goes to the attack" : "Gate marks hidden · ; shows them";
}
void TrackerInspector::update(Context& c) {
  const auto next = c.session.songVersion();
  if (version_.lock() == next && order_ == c.cursor.order && repeat_ == c.cursor.repeat) return;
  version_ = next;
  order_ = c.cursor.order;
  repeat_ = c.cursor.repeat;
  const auto& p = pattern(c);
  mapHolds(p, next->trackCount(), holds_);
  activity_.resize(static_cast<std::size_t>(next->trackCount()));
  for (auto& track : activity_) std::fill_n(track.begin(), p.rows, Row{});
  for (const auto& n : p.notes) {
    auto& row = activity_[n.track][n.row];
    if (n.note < 0)
      row.cut = true;
    else
      row.peak = std::max(row.peak, n.velocity);
  }
  const int origin = next->clips.empty() ? 0 : next->startRow(order_, repeat_);
  auto add = [&](const Clip& a, bool whole) {
    const double start = a.row - (whole ? origin : 0);
    const int from = static_cast<int>(std::floor(start));
    const int end = std::min(p.rows, static_cast<int>(std::ceil(start + a.length)));
    if (from >= 0 && from < p.rows) {
      auto& head = activity_[a.track][from];
      head.first = true;
      head.global = whole;
    }
    for (int row = std::max(0, from); row < end; ++row) activity_[a.track][row].audio = true;
  };
  for (const auto& a : p.clips) add(a, false);
  for (const auto& a : next->clips) add(a, true);
}
void TrackerInspector::point(Context& c, int track, int row) {
  c.track = track;
  c.cursor.row = std::clamp(row, 0, pattern(c).rows - 1);
  if (c.module.transport().playing.load()) c.cursor.follow = false;
  const auto& spot = activity_[track][c.cursor.row];
  if (spot.first) c.cursor.songClips = spot.global;
}
void TrackerInspector::jump(Context& c, int direction) {
  update(c);
  const int rows = pattern(c).rows;
  for (int i = 1; i <= rows; ++i) {
    int row = (c.cursor.row + direction * i + rows) % rows;
    if (!activity_[c.track][row].event()) continue;
    point(c, c.track, row);
    if (i == rows) c.flash = "Only event on this strip";
    return;
  }
  c.flash = "No attacks, cuts or clip starts on this strip";
}
Element TrackerInspector::strip(Context& c, int track, int columns) {
  const int count = pattern(c).rows;
  auto color1 = engineColor(c.session.track(track).engine);
  if (c.session.track(track).engine == EngineType::None) color1 = palette::dim;
  bool selected = track == c.track;
  Elements cells = {text(" " + std::to_string(track + 1) + " ") | color(selected ? palette::accent : color1) | bold};
  // Map each column to all of its underlying source rows. The click target
  // is the first attack, release or clip start in that column.
  std::vector<int> destinations;
  constexpr const char* bars[] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  for (int col = 0; col < columns; ++col) {
    int first = col * count / columns;
    int end = std::max(first + 1, (col + 1) * count / columns);
    int target = -1, peak = 0;
    bool cut = false, audio = false;
    for (int r = first; r < end; ++r) {
      const auto& cell = activity_[track][r];
      if (target < 0 && cell.event()) target = r;
      peak = std::max(peak, cell.peak);
      cut |= cell.cut;
      audio |= cell.audio;
    }
    destinations.push_back(target < 0 ? first : target);
    const bool current = c.cursor.row >= first && c.cursor.row < end;
    const bool rest = !peak && !cut && !audio;
    const char* mark = peak ? bars[peak / 16] : cut ? "×" : audio ? "≈" : current ? "│" : "·";
    Color ink = rest ? palette::border : peak ? color1 : cut ? palette::record : palette::lilac;
    if (current) ink = selected ? palette::bg : palette::value;
    auto el = text(mark) | color(ink);
    if (current) el = el | bgcolor(selected ? palette::accent : palette::raised);
    cells.push_back(el);
  }
  cells.push_back(filler());
  Hit hit;
  hit.at = [this, track, destinations = std::move(destinations)](Context& ctx, int x, int) {
    update(ctx);
    const int i = x - 3;
    point(ctx, track, i < 0 || i >= static_cast<int>(destinations.size()) ? ctx.cursor.row : destinations[i]);
  };
  hit.wheel = Hit::Wheel::None;
  hit.open = Event::Character('G');
  return c.hit(hbox(std::move(cells)) | bgcolor(selected ? palette::surface : palette::bg), std::move(hit));
}

Element TrackerInspector::startBar(Context& c) {
  const bool tiny = c.width < 62;
  Elements bar = {c.button(badge(tiny ? "e Inst" : "e Instrument", palette::accent), Event::Character('e')),
                  c.button(badge("i Setups", palette::value, false), Event::Character('i')),
                  c.button(badge("C Chords", palette::lilac, false), Event::Character('C')),
                  c.button(badge("K Drums", palette::chip, false), Event::Character('K')),
                  c.button(badge("F9 MIDI", palette::green, false), Event::F9)};
  if (c.width >= 56) bar.push_back(c.button(badge("^N Tasks", palette::value, false), Event::CtrlN));
  if (c.width >= 81) bar.push_back(c.button(badge("R Record", palette::value, false), Event::Character('R')));
  bar.push_back(filler());
  if (c.width >= 71) bar.push_back(c.button(badge("F4 Info", palette::value, false), Event::F4));
  return hbox(std::move(bar));
}

Element TrackerInspector::welcome(Context& c, int w, int h) {
  Elements list;
  auto section = [&](const std::string& title) {
    list.push_back(caption(title, palette::dim) | bgcolor(palette::surface));
  };
  auto action = [&](const std::string& key, const std::string& label, const Event& event, Color ink = palette::value) {
    list.push_back(shortcut(c, key, label, event, ink));
  };
  section("Start a track");
  action("e", "Choose instrument", Event::Character('e'), palette::accent);
  action("i", "Studio setups", Event::Character('i'));
  action("C", "Try chords", Event::Character('C'), palette::lilac);
  if (h >= 18) list.push_back(caption("    then w or : Sheet"));
  action("K", "Play a drum kit", Event::Character('K'), palette::chip);
  action("⏎", "Type notes", Event::Return);
  if (h >= 15) action("G", "Open note grid", Event::Character('G'));
  if (h >= 18) action("t", "Type a step line", Event::Character('t'));
  if (h >= 20) list.push_back(filler());
  if (h >= 13) section("Record");
  action("F9", "Arm MIDI", Event::F9, palette::record);
  if (h >= 16) action("T", "Input channels", Event::Character('T'));
  if (h >= 19) action("^E", "Click & count-in", Event::CtrlE);
  if (h >= 11) action("R", "Record audio", Event::Character('R'), palette::record);
  list.push_back(filler());
  if (h >= 13) section("With an agent");
  action("^N", "Leave a task", Event::CtrlN, palette::lilac);
  if (h >= 18) list.push_back(caption("    then B for a brief"));
  action("^P", "Review proposals", Event::CtrlP, palette::lilac);
  if (h >= 22) {
    list.push_back(filler());
    section("Project");
    action("^S", "Save project", Event::CtrlS);
    if (h >= 24) action("L", "Open library", Event::Character('L'));
  }
  if (h >= 12) action("^K", "Find any action", Event::CtrlK);
  list.push_back(filler());
  action("F4", "Hide this panel", Event::F4, palette::dim);
  return pane("Start here", vbox(std::move(list)), palette::accent) | size(WIDTH, EQUAL, w);
}

Element TrackerInspector::render(Context& c, std::span<const int> ids, int selected, bool entry, bool block,
                                 const std::function<void(int)>& selectVoice) {
  int w = width(c), h = std::max(9, c.height - 8);
  if (fresh(c) && !entry && !block) return welcome(c, w, h);
  update(c);
  const auto& song = c.session.song();
  const auto& p = pattern(c);
  const auto& cur = c.cursor;
  const auto& part = song.order[cur.order];
  const auto& inst = c.session.track(c.track);
  const auto type = inst.engine;
  const auto ink = type == EngineType::None ? palette::value : engineColor(type);
  const auto count = static_cast<int>(ids.size());
  const bool map = h >= 16;
  const int bottom = h >= 23 ? 4 : h >= 18 ? 2 : 1;
  const int budget = h - (map ? 10 : 0) - bottom;
  Elements list;
  auto add = [&](Element el) { list.push_back(std::move(el)); };
  auto used = [&]() { return static_cast<int>(list.size()); };
  auto name = trackLabel(c, c.track);
  std::string description = std::string(type == EngineType::None ? "Empty" : engineLabel(type)) + " · MIDI " +
                            channelText(inst.channel);
  const auto route = song.midiOut.tracks[c.track].channel;
  if (route)
    description += " → " + std::to_string(route);
  else if (type != EngineType::None) {
    auto voices = polyphony(c.session, c.track);
    if (voices.current) description += " · " + std::to_string(voices.current) + "v";
  }
  add(c.button(caption(name, ink) | bold, Event::Character('I')));
  add(c.button(caption(description), Event::Character('T')));
  std::vector<int> pitches;
  for (int i : ids) {
    const auto& n = p.notes[i];
    const int key = n.note + part.transpose;
    if (n.note >= 0 && key >= 0 && key < 128) pitches.push_back(key);
  }
  if (pitches != pitches_) {
    pitches_ = std::move(pitches);
    chord_.clear();
    if (pitches_.size() >= 2) {
      const auto matches = identifyChord(pitches_);
      if (!matches.empty()) chord_ = matches.front().name;
    }
  }
  std::string info = "Row " + padded(cur.row, 3);
  if (!chord_.empty() && type != EngineType::Drum)
    info += "   " + chord_;
  else if (count)
    info += count == 1 && p.notes[ids.front()].note < 0
                ? "   Release"
                : "   " + std::to_string(count) + (count == 1 ? " key" : " keys");
  add(c.button(caption(info, palette::lilac) | bold | bgcolor(palette::raised), Event::F3));
  const bool shifted = part.transpose != 0;
  if (count) {
    const int limit = std::max(1, budget - used());
    const int first = std::clamp(selected - limit / 2, 0, std::max(0, count - limit));
    for (int i = first; i < std::min(count, first + limit); ++i) {
      const auto& n = p.notes[ids[i]];
      const int effective = n.note + part.transpose;
      auto pitch = n.note == -1 ? std::string("OFF") : noteName(n.note);
      if (n.note >= 0 && shifted)
        pitch += "→" + (effective < 0 || effective > 127 ? std::string("—") : noteName(effective));
      bool on = i == selected;
      auto detail =
          hbox({text((on ? "›" : " ") + padded(i + 1) + " " + pitch), filler(),
                text(n.note == -1 ? "" : "v" + padded(n.velocity, 3) + " g" + fit(decimal(n.gate, 2), 5) + " ")}) |
          color(on ? palette::accent : palette::text);
      add(c.item(
          detail, [selectVoice, i](Context&) { selectVoice(i); }, {},
          entry ? std::optional<Event>{} : std::optional<Event>{Event::Character('z')}));
    }
  } else if (const auto& held = hold(c.track, cur.row); !entry && held.head >= 0) {
    const auto& note = p.notes[held.head];
    add(shortcut(c, "'", "Attack at " + padded(note.row, 3), Event::Character('\''), palette::value));
    if (used() < budget)
      add(caption(std::to_string(held.voices) + (held.voices == 1 ? " held gate" : " held gates"), palette::dim));
  } else if (!entry && type == EngineType::None && !route) {
    add(shortcut(c, "e", "Choose instrument", Event::Character('e'), palette::accent));
  } else if (!entry)
    add(shortcut(c, "⏎", "Type notes", Event::Return, palette::value));
  else
    add(shortcut(c, "Esc", "Leave note entry", Event::Escape, palette::value));

  if (used() < budget && !entry && count == 0 && song.harmony.draft.empty())
    add(shortcut(c, "C", "Try chords", Event::Character('C'), palette::lilac));
  if (used() < budget && !entry && count > 0)
    add(shortcut(c, "z", "Hear this cell", Event::Character('z'), palette::value));
  if (used() < budget && !entry)
    add(shortcut(c, "G", type == EngineType::Drum ? "Edit drum grid" : "Open note grid", Event::Character('G'),
                 palette::value));
  if (used() < budget && !song.cues.empty())
    add(shortcut(c, "^N", std::to_string(song.cues.size()) + " cues & notes", Event::CtrlN, palette::lilac));
  if (used() < budget && !entry && !song.harmony.draft.empty())
    add(shortcut(
        c, "C",
        std::to_string(song.harmony.draft.size()) + (song.harmony.draft.size() == 1 ? " draft slot" : " draft slots"),
        Event::Character('C'), palette::lilac));
  if (used() < budget && type != EngineType::None)
    add(shortcut(c, "M", "Mix this strip", Event::Character('M'), palette::value));
  list.push_back(filler());
  if (map) {
    add(hbox({text(" Pattern activity") | color(palette::text), filler(),
              text(std::to_string(p.rows) + "r ") | color(palette::dim)}) |
        bgcolor(palette::surface));
    const int tracks = c.session.trackCount(), rows = std::min(8, tracks), top = firstShown(c.track, tracks, rows);
    for (int i = top; i < top + rows; ++i) add(strip(c, i, w - 6));
    add(hbox({c.button(badge("{ Prev", palette::value, false), Event::Character('{')), filler(),
              c.button(badge("} Next", palette::value, false), Event::Character('}'))}));
  }
  if (bottom >= 4) {
    add(shortcut(c, "A", "Order " + padded(cur.order + 1) + "/" + padded(static_cast<int>(song.order.size())),
                 Event::Character('A'), palette::value));
    add(shortcut(c, "U", std::to_string(p.lanes.size()) + (p.lanes.size() == 1 ? " local lane" : " local lanes"),
                 Event::Character('U'), palette::value));
  }
  if (bottom >= 2)
    add(shortcut(c, "D", std::to_string(p.clips.size()) + " local · " + std::to_string(song.clips.size()) + " song",
                 Event::Character('D'), palette::value));
  add(hbox({c.button(badge(block ? "F3 Range" : "F3 Row", palette::green, false), Event::F3), filler(),
            c.button(badge("F4 Hide", palette::dim, false), Event::F4)}));
  return pane("Strip " + padded(c.track + 1), vbox(std::move(list)), ink) | size(WIDTH, EQUAL, w);
}
}  // namespace ion::ui
