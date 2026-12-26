#include "ui/pattern_panel.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
constexpr std::array<const char*, 3> filters{"All", "Unused", "Linked"};
std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string selection(PatternTracks chosen) {
  std::string names;
  for (int t = 0; t < kMaxTracks; ++t) {
    if (!chosen[t]) continue;
    if (!names.empty()) names += ",";
    names += std::to_string(t + 1);
  }
  return names;
}
std::string position(int index, int repeat) {
  return padded(index + 1) + "." + std::to_string(repeat + 1);
}
}  // namespace

void PatternPanel::open(Context& c, const std::string& preset) {
  input_ = Input::Browse;
  audition_ = Preview::None;
  jump = false;
  loop_ = fit_ = false;
  tracks_.reset();
  pending_.reset();
  query_.clear();
  name_.clear();
  notice_.clear();
  filter_ = selected_ = 0;
  update(c, preset.empty() ? pattern(c).id : preset);
}

void PatternPanel::stop(Context& c) {
  if (audition_ != Preview::None) c.session.stopSongPreview();
  audition_ = Preview::None;
}

void PatternPanel::leave(Context& c) {
  stop(c);
  pending_.reset();
}

int PatternPanel::index() const {
  return matches_.empty() ? -1 : matches_[selected_];
}
int PatternPanel::visible(int height) const {
  return std::max(1, height - 11);
}

void PatternPanel::update(Context& c, const std::string& id) {
  const auto& s = c.session.song();
  bank_ = inventory(s);
  matches_.clear();
  std::istringstream words(lower(query_));
  std::vector<std::string> terms;
  for (std::string w; words >> w;) terms.push_back(std::move(w));
  int pos = 0;
  for (int j = 0; j < static_cast<int>(s.patterns.size()); ++j) {
    const auto& p = s.patterns[j];
    const auto& info = bank_[j];
    if ((filter_ == 1 && info.uses) || (filter_ == 2 && info.uses < 2)) continue;
    if (!terms.empty()) {
      auto hay = lower(p.id + " " + p.name);
      for (auto i : info.sections) hay += " " + lower(s.order[i].label);
      for (int tr = 0; tr < c.session.trackCount(); ++tr)
        if (info.tracks[tr].used()) hay += " " + lower(s.names[tr]) + " t" + std::to_string(tr + 1);
      if (!std::all_of(terms.begin(), terms.end(),
                       [&](const auto& term) { return hay.find(term) != std::string::npos; }))
        continue;
    }
    if (id == p.id) pos = static_cast<int>(matches_.size());
    matches_.push_back(j);
  }
  select(c, pos);
}

void PatternPanel::select(Context& c, int choice) {
  bool resume = loop_ && audition_ != Preview::None && audition_ != Preview::Current &&
                c.module.transport().playing.load() && c.module.transport().preview.load() && input_ == Input::Browse;
  auto prior = audition_;
  stop(c);
  selected_ = std::clamp(choice, 0, std::max(0, static_cast<int>(matches_.size()) - 1));
  visit_ = 0;
  notice_.clear();
  if (index() < 0) return;
  int offset = 0;
  for (auto section : bank_[index()].sections) {
    if (section == c.cursor.order) visit_ = offset + c.cursor.repeat;
    offset += c.session.song().order[section].repeat;
  }
  if (resume) listen(c, prior);
}

void PatternPanel::moveVisit(int delta) {
  if (index() < 0) return;
  auto uses = bank_[index()].uses;
  if (!uses) return;
  visit_ = (visit_ + uses + delta) % uses;
}

std::pair<int, int> PatternPanel::occurrence(const Song& song) const {
  if (index() >= 0) {
    int n = visit_;
    for (auto i : bank_[index()].sections) {
      if (n < song.order[i].repeat) return {i, n};
      n -= song.order[i].repeat;
    }
  }
  return {-1, -1};
}

PlacePattern PatternPanel::replace(Context& c) const {
  const auto& song = c.session.song();
  const auto& p = song.patterns.at(index());
  PlacePattern spec{PlacePattern::Replace, p.id, {}, c.cursor.order, c.cursor.repeat, c.cursor.moveAutomation};
  if (tracks_.any()) {
    spec.action = PlacePattern::Layers;
    spec.copy = song.newId();
    spec.tracks = tracks_;
    spec.fit = fit_;
  }
  return spec;
}

void PatternPanel::listen(Context& c, Preview preview) {
  if (c.session.followsClock()) {
    notice_ = "F10 outside the pool leaves external sync for local previews.";
    return;
  }
  const auto& song = c.session.song();
  if (index() < 0) return;
  const auto& p = song.patterns[index()];
  notice_.clear();
  auto& transport = c.module.transport();
  if (audition_ == preview && transport.preview.load() && transport.playing.load()) {
    stop(c);
    return;
  }
  auto start = [&](const Song& candidate, int first, int length) {
    const int end = first + length;
    c.session.previewSong(candidate, {first, loop_ ? LoopMode::Range : LoopMode::Once, first, end});
  };
  try {
    if (preview == Preview::Solo)
      start(soloPattern(song, p.id, tracks_), 0, p.rows);
    else if (preview == Preview::Current)
      start(song, song.startRow(c.cursor.order, c.cursor.repeat), pattern(c).rows);
    else {
      auto play = [&](const PlacedPattern& result) {
        const auto& next = result.song;
        bool unchanged =
            result.index == c.cursor.order && next.order[result.index].pattern == song.order[c.cursor.order].pattern;
        int first = next.startRow(result.index, unchanged ? c.cursor.repeat : 0);
        start(next, first, next.patterns[next.index(next.order[result.index].pattern)].rows);
      };
      if (pending_ && input_ == Input::Replace)
        play(*pending_);
      else
        play(placePattern(song, replace(c)));
    }
    audition_ = preview;
  } catch (const std::exception& e) {
    stop(c);
    notice_ = e.what();
  }
}

bool PatternPanel::openTracker(Context& c, int order, int repeat, const std::string& flash) {
  if (order < 0) {
    notice_ = "Outside the order · i inserts a link · d inserts a copy";
    return true;
  }
  leave(c);
  c.cursor.order = order;
  c.cursor.repeat = repeat;
  c.cursor.row = 0;
  if (c.module.transport().playing.load() && !c.module.transport().preview.load()) c.cursor.follow = false;
  c.cursor.sync(c.session);
  if (tracks_.any()) {
    for (int tr = 0; tr < c.session.trackCount(); ++tr)
      if (tracks_[tr]) {
        c.track = tr;
        break;
      }
  }
  jump = true;
  c.flash = flash;
  return false;
}

bool PatternPanel::confirm(Context& c) {
  if (!pending_) return true;
  stop(c);
  bool deleting = input_ == Input::Erase;
  auto result = std::move(*pending_);
  pending_.reset();
  input_ = Input::Browse;
  bool same =
      result.index >= 0 && result.index == c.cursor.order && result.song.order[result.index].pattern == pattern(c).id;
  std::string label = deleting ? "Remove unused pattern" : tracks_.any() ? "Combine pattern tracks" : "Choose pattern";
  if (!change(c, std::move(result.song), label)) {
    notice_ = std::exchange(c.flash, {});
    return true;
  }
  if (deleting) {
    update(c);
    notice_ = "Pattern removed · Ctrl+Z undoes";
    return true;
  }
  auto msg = result.automation.message();
  return openTracker(c, result.index, same ? c.cursor.repeat : 0, msg.empty() ? label + " · Ctrl+Z undoes" : msg);
}

bool PatternPanel::type(Context& c, const Event& e) {
  auto& entry = input_ == Input::Rename ? name_ : query_;
  if (e == Event::Escape) {
    if (input_ == Input::Search) {
      query_.clear();
      update(c);
    }
    input_ = Input::Browse;
  } else if (e == Event::Return) {
    if (input_ == Input::Rename) {
      auto next = c.session.song();
      std::string id = next.patterns[index()].id;
      next.patterns[index()].name = name_;
      if (!change(c, std::move(next), "Rename pattern")) {
        notice_ = std::exchange(c.flash, {});
        return true;
      }
      query_.clear();
      update(c, id);
    }
    input_ = Input::Browse;
  } else if (input_ == Input::Search && (e == Event::ArrowDown || e == Event::ArrowUp))
    select(c, selected_ + (e == Event::ArrowDown ? 1 : -1));
  else if (e == Event::CtrlU || e == Event::Backspace || e.is_character()) {
    if (e == Event::CtrlU)
      entry.clear();
    else if (e == Event::Backspace)
      eraseGlyph(entry);
    else if (entry.size() + e.character().size() <= 96)
      entry += e.character();
    if (input_ == Input::Search) update(c);
  }
  return true;
}

void PatternPanel::mark(Context& c, int track) {
  if (input_ != Input::Browse || pending_) return;
  c.track = track;
  handle(c, Event::Character(static_cast<char>('1' + track % 8)));
}
bool PatternPanel::handle(Context& c, const Event& e) {
  auto key = [&](char k) { return e == Event::Character(k); };
  if (e == Event::F8) {
    stop(c);
    return true;
  }
  if (input_ == Input::Rename || input_ == Input::Search) return type(c, e);
  if (key('p')) {
    c.session.panic();
    stop(c);
    return true;
  }
  if (pending_) {
    if (e == Event::Escape || key('q')) {
      stop(c);
      input_ = Input::Browse;
      pending_.reset();
    } else if (e == Event::Return)
      return confirm(c);
    else if (input_ == Input::Replace) {
      if (key('b'))
        listen(c, Preview::Candidate);
      else if (key('c'))
        listen(c, Preview::Current);
    }
    return true;
  }
  if (e == Event::Escape && !query_.empty()) {
    query_.clear();
    update(c);
    return true;
  }
  if (e == Event::Escape || e == Event::F2 || key('q')) {
    leave(c);
    return false;
  }
  if (e == Event::CtrlZ || e == Event::CtrlY) {
    stop(c);
    auto label = e == Event::CtrlZ ? c.session.undo() : c.session.redo();
    c.cursor.sync(c.session);
    update(c, pattern(c).id);
    notice_ = label.empty() ? "No edit available" : (e == Event::CtrlZ ? "Undid " : "Redid ") + label;
    return true;
  }
  const auto& s = c.session.song();
  if (e == Event::Tab || e == Event::TabReverse) {
    filter_ = (filter_ + (e == Event::Tab ? 1 : 2)) % 3;
    update(c);
  } else if (key('/')) {
    stop(c);
    input_ = Input::Search;
  } else if (e == Event::CtrlU) {
    query_.clear();
    update(c);
  } else if (e == Event::ArrowUp || e == Event::ArrowDown)
    select(c, selected_ + (e == Event::ArrowUp ? -1 : 1));
  else if (e == Event::PageUp || e == Event::PageDown)
    select(c, selected_ + (e == Event::PageUp ? -1 : 1) * visible(c.height));
  else if (e == Event::Home || e == Event::End)
    select(c, e == Event::Home ? 0 : static_cast<int>(matches_.size()) - 1);
  else if (e == Event::ArrowLeft || e == Event::ArrowRight)
    moveVisit(e == Event::ArrowLeft ? -1 : 1);
  else if (key('o') || key('f') || key('k') ||
           (e == Event::Character('0') || trackKey(c, e))) {
    const auto prior = audition_;
    bool resume = c.module.transport().playing.load() && c.module.transport().preview.load();
    stop(c);
    notice_.clear();
    if (key('o'))
      loop_ = !loop_;
    else if (key('f'))
      fit_ = !fit_;
    else if (key('k'))
      c.cursor.moveAutomation = !c.cursor.moveAutomation;
    else if (key('0'))
      tracks_.reset();
    else
      tracks_.flip(*trackKey(c, e));
    if (resume && prior != Preview::None) listen(c, prior);
  } else if (index() >= 0) {
    const auto& p = s.patterns[index()];
    if (key(' '))
      listen(c, Preview::Solo);
    else if (key('c'))
      listen(c, Preview::Current);
    else if (key('b'))
      listen(c, Preview::Candidate);
    else if (key('h')) {
      stop(c);
      name_ = p.name;
      input_ = Input::Rename;
      notice_.clear();
    } else if (e == Event::Return) {
      const auto [order, repeat] = occurrence(s);
      return openTracker(c, order, repeat, "Pattern " + p.id);
    } else if (key('r') || key('i') || key('d') || key('a') || e == Event::Delete) {
      stop(c);
      notice_.clear();
      try {
        if (key('r')) {
          if (p.id == pattern(c).id && tracks_.none()) {
            notice_ = "Already linked here · d makes a copy";
            return true;
          }
          pending_ = placePattern(s, replace(c));
          input_ = Input::Replace;
        } else if (e == Event::Delete) {
          pending_ = placePattern(s, {PlacePattern::RemoveUnused, p.id, {}});
          input_ = Input::Erase;
        } else if (tracks_.any()) {
          notice_ = "r takes the marked tracks · 0 clears marks to insert a whole pattern";
        } else {
          const int to = key('a') ? static_cast<int>(s.order.size()) : c.cursor.order + 1;
          pending_ =
              placePattern(s, {PlacePattern::Insert, p.id, key('d') ? s.newId() : "", to, 0, c.cursor.moveAutomation});
          return confirm(c);
        }
      } catch (const std::exception& ex) {
        pending_.reset();
        input_ = Input::Browse;
        notice_ = ex.what();
      }
    }
  }
  return true;
}

Hints PatternPanel::hints() const {
  if (input_ == Input::Rename || input_ == Input::Search)
    return {{"⏎", input_ == Input::Rename ? "Rename" : "Keep search"}, {"^U", "Clear"}, {"Esc", "Cancel"}};
  if (input_ == Input::Replace) return {{"⏎", "Confirm"}, {"c", "Current"}, {"b", "Proposed"}, {"Esc", "Cancel"}};
  if (input_ == Input::Erase) return {{"⏎", "Remove unused"}, {"Esc", "Cancel"}};
  Hints hints{{"Spc", "Hear"}, {"b", "Proposed"}, {"c", "Current"}, {"r", tracks_.any() ? "Combine" : "Replace"},
              {"⏎", "Jump"},   {"Esc", "Back"},   {"h", "Name"},    {"Del", "Remove"},
              {"o", "Loop"},   {"k", "Ripple"}};
  if (tracks_.none()) hints.insert(hints.begin() + 1, {"i", "Insert"});
  return hints;
}

Element PatternPanel::list(Context& c, int width) {
  const auto& s = c.session.song();
  const int count = static_cast<int>(matches_.size());
  const int perPage = visible(c.height);
  const int start = std::clamp(selected_ - perPage / 2, 0, std::max(0, count - perPage));
  Elements rows;
  for (int i = start; i < std::min(count, start + perPage); ++i) {
    const auto& p = s.patterns[matches_[i]];
    bool on = i == selected_;
    int uses = bank_[matches_[i]].uses;
    bool at = pattern(c).id == p.id;
    auto shade = on ? palette::bg : at ? palette::green : uses ? palette::value : palette::lilac;
    std::string info = uses ? "×" + std::to_string(uses) : "free";
    if (width < 26 && !uses) info = "–";
    const int room = width - (width < 26 ? 9 : 12);
    std::string label = fit(p.id + " " + p.name, room);
    auto item = hbox(
        {text(at ? " ◆ " : "   ") | color(shade), text(label) | bold | flex, text(" " + info + " ") | color(shade)});
    if (on) item = item | bgcolor(palette::accent) | color(palette::bg);
    if (!pending_ && input_ == Input::Browse)
      item = c.item(item, [this, i](Context& ctx) {
        if (selected_ != i) select(ctx, i);
      });
    rows.push_back(item);
  }
  if (rows.empty()) rows.push_back(text(" No matches") | color(palette::dim));
  rows.push_back(filler());
  auto title = count ? std::to_string(selected_ + 1) + "/" + std::to_string(count) : "Empty";
  return pane("Patterns  " + title, vbox(rows), true) | size(WIDTH, EQUAL, width);
}

Element PatternPanel::tracks(Context& c, const Pattern& p, const PatternInventory& info, int width) {
  Elements rows;
  int left = width >= 78 ? 16 : width >= 46 ? 9 : 0;
  const int right = width >= 64 ? 19 : width >= 39 ? 6 : 0;
  const int bins = std::clamp(width - 9 - left - right, 4, 144);
  const auto col = [&](double pos) { return std::clamp(static_cast<int>(pos * bins / p.rows), 0, bins - 1); };
  std::array<std::array<int, 144>, kMaxTracks> cells{};
  for (const auto& clip : p.clips) {
    int a = col(clip.row), end = col(std::nextafter(clip.row + clip.length, 0.));
    for (int i = a; i <= end; ++i) cells[clip.track][i] = 1;
  }
  for (const auto& n : p.notes) {
    int& mark = cells[n.track][col(n.row + n.delay)];
    if (n.note < 0)
      mark = std::max(mark, 2);
    else
      mark = std::max(3, mark + 1);
  }
  for (int t = 0; t < c.session.trackCount(); ++t) {
    auto& stats = info.tracks[t];
    bool chosen = tracks_[t];
    auto paint = chosen ? palette::accent : stats.used() ? palette::value : palette::faint;
    Elements line{text(" "), badge(std::to_string(t + 1), paint, chosen), text(" ")};
    if (left)
      line.push_back(text(fit(trackLabel(c, t), left - 1)) | color(stats.used() ? palette::text : palette::dim) |
                     size(WIDTH, EQUAL, left));
    const int bar = c.session.song().rowsPerBeat * c.session.song().beatsPerBar;
    Elements strip;
    for (int i = 0; i < bins; ++i) {
      const int level = cells[t][i];
      const int from = (i * p.rows + bins - 1) / bins;
      const bool downbeat = (from % bar == 0 && col(from) == i);
      const char* glyph = level > 3    ? "█"
                          : level == 3 ? "▅"
                          : level == 2 ? "╳"
                          : level == 1 ? "━"
                          : downbeat   ? "┊"
                                       : "·";
      auto hue = level == 1   ? palette::lilac
                 : level == 2 ? palette::chip
                 : level > 2  ? paint
                 : downbeat   ? palette::faint
                              : palette::border;
      strip.push_back(text(glyph) | color(hue));
    }
    line.push_back(hbox(strip));
    line.push_back(filler());
    if (right == 19) {
      line.push_back(text(padded(stats.notes + stats.cuts, 3) + " n  ") | color(palette::value));
      line.push_back(text(std::to_string(stats.clips) + " c  ") | color(palette::lilac));
      line.push_back(text(std::to_string(stats.lanes) + " a ") | color(palette::dim));
    } else if (right) {
      line.push_back(text(" " + fit(std::to_string(stats.notes + stats.cuts + stats.clips), 4) + " ") | color(paint));
    }
    auto row = hbox(line);
    if (chosen) row = row | bgcolor(palette::raised);
    if (input_ == Input::Browse) row = c.action(row, [this, t](Context& ctx) { mark(ctx, t); });
    rows.push_back(row);
  }
  return scrollList(std::move(rows), c.track, first_);
}

Element PatternPanel::render(Context& c) {
  const auto& s = c.session.song();
  const int w = c.width;
  bool small = w < 78;
  auto button = [&](std::string label, Color color, Event event, bool on = false) {
    auto box = badge(label, color, on);
    return input_ == Input::Browse || pending_ ? c.button(box, event) : box;
  };
  auto key = [&](const std::string& label, Color color, char k, bool on = false) {
    return button(label, color, Event::Character(k), on);
  };
  const auto& transport = c.module.transport();
  bool playing = transport.playing.load() && transport.preview.load();
  auto target = position(c.cursor.order, c.cursor.repeat) + "  #" + pattern(c).id;
  Elements top;
  top.push_back(hbox({text(" PATTERN POOL  ") | bold | color(palette::accent),
                      button("Tab  " + std::string(filters[filter_]), palette::lilac, Event::Tab, true), filler(),
                      text(small ? " To " : " Destination  ") | color(palette::dim),
                      text(fit(target, small ? 14 : 24) + " ") | bold | color(palette::value)}));
  std::string search = input_ == Input::Rename ? "Rename" : "/";
  const bool typing = input_ == Input::Rename || input_ == Input::Search;
  const auto& input = input_ == Input::Rename ? name_ : query_;
  auto shown = input.empty() && !typing ? (small ? "Search" : "Search by name, label, track or ID")
                                        : fitTail(input, w - 36) + (typing ? "▏" : "");
  top.push_back(hbox({text(" "), key(search, palette::accent, '/', typing),
                      text(" " + shown) | color(typing ? palette::text : palette::dim), filler(),
                      key("k  Ripple", palette::lilac, 'k', c.cursor.moveAutomation), text(" "),
                      key("o  Loop", palette::green, 'o', loop_), text(" ")}));

  int left = std::clamp(w / 3, 19, 46);
  const int right = w - left;
  auto items = list(c, left);
  Elements detail;
  std::string title = "Pattern";
  bool available = index() >= 0;
  if (available) {
    const auto& p = s.patterns[index()];
    const auto& info = bank_[index()];
    title = fit("#" + p.id + "  " + p.name, right - 5);
    const auto [order, repeat] = occurrence(s);
    auto label = [&](std::size_t n, const std::string& name, const std::string& shortName) {
      return std::to_string(n) + " " + (small ? shortName : name + (n == 1 ? "" : "s"));
    };
    auto counts = " " + label(p.rows, "row", "rows") + "  ·  " + label(p.notes.size(), "event", "n") + "  " +
                  label(p.clips.size(), "clip", "c") + "  " + label(p.lanes.size(), "lane", "a");
    detail.push_back(text(fit(counts, right - 4)) | color(palette::value));
    if (c.height >= 22) {
      auto at = order < 0 ? "Outside the arrangement" : position(order, repeat) + "  " + s.order[order].label;
      if (order >= 0) {
        auto pos = std::to_string(visit_ + 1) + "/" + std::to_string(info.uses);
        detail.push_back(hbox(
            {text(" "), button("‹", palette::lilac, Event::ArrowLeft), text(" " + pos + " ") | color(palette::text),
             button("›", palette::lilac, Event::ArrowRight), text("  " + fit(at, right - 25)) | color(palette::dim)}));
      } else
        detail.push_back(text(" " + at) | color(palette::lilac));
    }
    if (c.height >= 26) detail.push_back(text(""));
    if (c.height >= 21) detail.push_back(tracks(c, p, info, right));
    if (c.height >= 27)
      detail.push_back(text(fit(" ▅ notes   █ stack   ╳ cut   ━ clip   ┊ bar", right - 4)) | color(palette::dim));
    if (c.height >= 30 && info.uses) {
      detail.push_back(text(""));
      std::string links = " Linked in";
      for (int i : info.sections) {
        links += " " + padded(i + 1);
        if (s.order[i].repeat > 1) links += "×" + std::to_string(s.order[i].repeat);
      }
      detail.push_back(text(fit(links, right - 4)) | color(palette::dim));
    }
    if (c.height < 21) detail.push_back(filler());
    Elements line{text(" "), text(tracks_.none() ? "1–8  Mark tracks" : "T " + selection(tracks_)) | bold |
                                 color(palette::accent)};
    line.push_back(filler());
    if (tracks_.any()) {
      if (!small || tracks_.count() < 4) line.push_back(key("0  All", palette::dim, '0'));
      line.push_back(text(" "));
      line.push_back(key(fit_ ? "f  Fit" : "f  Rows", palette::lilac, 'f', fit_));
    } else
      line.push_back(key("h  Rename", palette::value, 'h'));
    line.push_back(text(" "));
    detail.push_back(hbox(line));
  } else {
    detail = {filler(), text("No matching patterns") | bold | hcenter,
              text("Tab changes filter") | color(palette::dim) | hcenter,
              text("Ctrl+U clears search") | color(palette::dim) | hcenter, filler()};
  }
  top.push_back(hbox({items, pane(title, vbox(detail), palette::value) | flex}) | flex);
  auto status = notice_;
  if (pending_) {
    const bool erase = input_ == Input::Erase;
    const auto& p = s.patterns[index()];
    std::string question = erase            ? "Remove unused #" + p.id + "?"
                           : tracks_.none() ? "Link #" + p.id + " at " + target + "?"
                                            : "Take T " + selection(tracks_) + " from #" + p.id + " at " + target + "?";
    std::string summary = pending_->automation.message();
    if (summary.empty())
      summary = erase            ? "Media files stay on disk. Ctrl+Z undoes."
                : tracks_.none() ? "Other repetitions stay linked to their original pattern."
                                 : "New #" + pending_->song.order[pending_->index].pattern +
                                       " replaces marked tracks, including empty ones.";
    top.push_back(text(" " + fit(question, w - 3)) | bold | color(palette::accent));
    top.push_back(text(" " + fit(status.empty() ? summary : status, w - 3)) |
                  color(!status.empty() || pending_->automation.removed ? palette::record : palette::dim));
    Elements go{text(" "), button("Enter  Confirm", palette::green, Event::Return, true), text(" "),
                button("Esc  Cancel", palette::dim, Event::Escape), filler()};
    if (!erase && !small) {
      go.push_back(key("c  Current", palette::value, 'c', playing && audition_ == Preview::Current));
      go.push_back(text(" "));
      go.push_back(key("b  Proposed", palette::value, 'b', playing && audition_ == Preview::Candidate));
      go.push_back(text(" "));
    }
    top.push_back(hbox(go));
  } else {
    auto state = playing ? palette::green : palette::dim;
    if (status.empty()) {
      if (playing) {
        std::string what = audition_ == Preview::Solo      ? "Source"
                           : audition_ == Preview::Current ? "Current"
                                                           : "Proposed";
        status = "▶ " + what + "  ·  row " + std::to_string(transport.row.load()) + "  ·  F8 stops";
      } else if (input_ == Input::Search)
        status = "Enter keeps the results. Esc clears the search.";
      else if (input_ == Input::Rename)
        status = "Renaming updates every linked use.";
      else if (tracks_.any())
        status = fit_ ? "Fit scales events to " + std::to_string(pattern(c).rows) + " rows on a new pattern."
                      : "Keep row positions. f scales to the destination.";
      else
        status = small ? "◆ current   ← → visit   Del unused"
                       : "◆ current  ·  ← → choose occurrence  ·  Del removes an unused pattern";
    } else
      state = palette::accent;
    top.push_back(text(" " + fit(status, w - 3)) | color(state));
    Elements controls{text(" "), key("Space  Source", palette::green, ' ', playing && audition_ == Preview::Solo),
                      text(" "), key("c  Current", palette::green, 'c', playing && audition_ == Preview::Current),
                      text(" "), key("b  Proposed", palette::green, 'b', playing && audition_ == Preview::Candidate),
                      filler()};
    if (!small) controls.push_back(button("Enter  Jump", palette::lilac, Event::Return));
    controls.push_back(text(" "));
    top.push_back(hbox(controls));
    Elements actions{text(" ")};
    if (tracks_.none()) {
      actions.push_back(key("i  Insert", palette::value, 'i'));
      actions.push_back(text(" "));
      actions.push_back(key("d  Copy", palette::value, 'd'));
      actions.push_back(text(" "));
      actions.push_back(key("a  Append", palette::value, 'a'));
    } else
      actions.push_back(text(" Unmarked tracks stay in place") | color(palette::dim));
    actions.push_back(filler());
    actions.push_back(key(tracks_.none() ? "r  Replace" : "r  Combine", palette::accent, 'r', tracks_.any()));
    actions.push_back(text(" "));
    top.push_back(hbox(actions));
  }
  return vbox(top);
}
}  // namespace ion::ui
