#include <algorithm>
#include <cmath>

#include "studio/check.h"
#include "studio/midi_file.h"
#include "ui/scene_panel.h"
#include "ui/song_view.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;

class Arrange final : public Screen {
  SongView view_;
  ScenePanel scenes_;
  bool detail_ = false;
  int field_ = 0;
  int anchor_ = -1;
  uint64_t generation_ = 0;
  struct Range {
    int first, count;
  };
  struct Clipboard {
    std::shared_ptr<const Song> song;
    Range range;
  } clipboard_{};
  void sync(Context& c) {
    c.cursor.sync(c.session);
    if (generation_ != c.session.projectGeneration()) {
      generation_ = c.session.projectGeneration();
      anchor_ = -1;
      clipboard_ = {};
      detail_ = false;
      field_ = 0;
    }
    if (anchor_ >= static_cast<int>(c.session.song().order.size())) anchor_ = -1;
  }
  Range range(Context& c) const {
    const int current = c.cursor.order;
    if (anchor_ < 0) return {current, 1};
    return {std::min(current, anchor_), std::abs(current - anchor_) + 1};
  }
  void select(Context& c, int first, int count = 1) {
    anchor_ = count > 1 ? first + count - 1 : -1;
    c.cursor.order = first;
    c.cursor.row = c.cursor.repeat = 0;
    c.cursor.sync(c.session);
    detail_ = false;
  }
  static constexpr const char* names[] = {"Pattern",  "Repeat",      "Transpose",   "Tempo override", "Pattern rows",
                                          "Song BPM", "Rows / beat", "Beats / bar", "Swing %",        "Chance seed"};
  static constexpr int lo[] = {1, 1, -48, 0, 1, 20, 1, 1, 0, 0};
  static constexpr int hi[] = {256, 64, 48, 400, kMaxRows, 400, 24, 16, 75, 999999};
  double get(Context& c, int f) const {
    const auto& s = c.session.song();
    const auto& o = s.order[c.cursor.order];
    switch (f) {
      case 0:
        return c.cursor.patternIndex(c.session) + 1;
      case 1:
        return o.repeat;
      case 2:
        return o.transpose;
      case 3:
        return o.bpm;
      case 4:
        return pattern(c).rows;
      case 5:
        return s.bpm;
      case 6:
        return s.rowsPerBeat;
      case 7:
        return s.beatsPerBar;
      case 8:
        return s.swing * 100;
      default:
        return s.seed;
    }
  }
  void set(Context& c, int f, double value) {
    auto s = c.session.song();
    auto& o = s.order[c.cursor.order];
    const int v = static_cast<int>(std::round(value));
    switch (f) {
      case 0:
        o.pattern = s.patterns[std::clamp(v - 1, 0, static_cast<int>(s.patterns.size()) - 1)].id;
        break;
      case 1:
        o.repeat = v;
        break;
      case 2:
        o.transpose = v;
        break;
      case 3:
        o.bpm = value;
        break;
      case 4:
        pattern(c, s).rows = v;
        break;
      case 5:
        s.bpm = value;
        break;
      case 6:
        s.rowsPerBeat = v;
        break;
      case 7:
        s.beatsPerBar = v;
        break;
      case 8:
        s.swing = value / 100.;
        break;
      case 9:
        s.seed = v;
        break;
    }
    const auto label = "Arrange · " + std::string(names[f]);
    bool ok = (f == 0 || f == 1 || f == 4) ? arrange(c, std::move(s), label) : change(c, std::move(s), label);
    if (ok && f == 0) c.cursor.row = c.cursor.repeat = 0;
  }
  void edit(Context& c, int field) {
    promptNumber(
        c, names[field], get(c, field), lo[field],
        field == 0 ? static_cast<int>(c.session.song().patterns.size()) : hi[field],
        [this, field](Context& ctx, double v) { set(ctx, field, v); }, field != 3 && field != 5 && field != 8);
  }
  void nudge(Context& c, int f, int direction, bool coarse) {
    static constexpr int large[] = {4, 4, 12, 10, 16, 10, 4, 4, 5, 100};
    const double current = get(c, f);
    auto value = std::clamp(current + direction * (coarse ? large[f] : 1), double(lo[f]), double(hi[f]));
    if (f == 3 && value < 20) value = direction > 0 ? c.session.song().bpm : 0;
    set(c, f, value);
  }
  void blank(Context& c) {
    auto s = c.session.song();
    Pattern p;
    p.id = s.newId();
    p.name = "Pattern " + p.id;
    p.rows = pattern(c).rows;
    Order entry;
    entry.pattern = p.id;
    auto area = range(c);
    const int at = area.first + area.count;
    s.order.insert(s.order.begin() + at, entry);
    s.patterns.push_back(std::move(p));
    if (arrange(c, std::move(s), "New pattern", {SectionEdit::Insert, at})) select(c, at);
  }
  bool block(Context& c, SectionAction action, bool paste = false, int direction = 0) {
    const auto selected = range(c);
    auto source = selected;
    if (paste) {
      if (!clipboard_.song) {
        c.flash = "Select sections with z and copy with y first";
        return false;
      }
      source = clipboard_.range;
    }
    const int length = static_cast<int>(c.session.song().order.size());
    int at = selected.first + selected.count;
    if (action == SectionAction::Move) {
      at = selected.first + direction;
      if (at < 0 || at + selected.count > length) return false;
    }
    if (action == SectionAction::Unlink || action == SectionAction::Remove) at = selected.first;
    const std::string name = action == SectionAction::Copy     ? "Link sections"
                             : action == SectionAction::Clone  ? "Clone sections"
                             : action == SectionAction::Move   ? "Move sections"
                             : action == SectionAction::Unlink ? "Unlink sections"
                                                               : "Remove sections";
    try {
      auto edit = editSections(c.session.song(), action, source.first, source.count, at, c.cursor.moveAutomation,
                               paste ? clipboard_.song.get() : nullptr);
      if (!change(c, std::move(edit.song), name)) return false;
      if (action == SectionAction::Move) {
        if (anchor_ >= 0) anchor_ += direction;
        c.cursor.order += direction;
      } else if (action == SectionAction::Remove)
        select(c, at);
      else
        select(c, at, source.count);
      auto msg = edit.automation.message();
      if (!msg.empty())
        c.flash = msg;
      else if (action == SectionAction::Remove)
        c.flash = "Removed links · patterns remain available with ← →";
      else if (action != SectionAction::Move)
        c.flash = name + " · " + std::to_string(source.count) + " selected · Ctrl+Z undoes";
      return true;
    } catch (const std::exception& ex) {
      c.flash = ex.what();
      return false;
    }
  }

 public:
  void leave(Context& c) override {
    scenes_.close(c);
    view_.leave(c);
    anchor_ = -1;
  }
  bool reviewing() const override { return scenes_.visible() || view_.moving(); }
  void stopAudition(Context& c) override { scenes_.stop(c); }
  void tick(Context& c) override { view_.tick(c); }
  bool beforeGlobal(Context& c, const Event& e) override {
    if (scenes_.visible()) return scenes_.event(c, e);
    if (view_.visible() && (view_.moving() || e == Event::Character('D'))) return view_.event(c, e);
    return false;
  }
  void locate(Context& c, const Finding& issue) override {
    sync(c);
    view_.leave(c);
    field_ = issue.code == "transpose_range" ? 2 : 0;
    detail_ = true;
  }
  bool audition(Context& c) override { return view_.visible() ? view_.audition(c) : studioSpace(c); }
  bool onEvent(Context& c, const Event& e) override {
    sync(c);
    auto key = [&](char k) { return e == Event::Character(k); };
    if (key('f') && !view_.visible()) {
      anchor_ = -1;
      detail_ = false;
      scenes_.open(c);
      return true;
    }
    if (key('H')) {
      view_.toggle(c);
      anchor_ = -1;
      detail_ = false;
      return true;
    }
    if (view_.visible()) return view_.event(c, e);
    if (key('z') || (anchor_ >= 0 && e == Event::Escape)) {
      anchor_ = anchor_ >= 0 ? -1 : c.cursor.order;
      detail_ = false;
      if (anchor_ >= 0) c.flash = "Extend with ↑↓ · Shift+↑↓ moves · y copies · G loops · Esc clears";
    } else if (key('G')) {
      auto area = range(c);
      const auto& song = c.session.song();
      const int start = song.startRow(area.first);
      c.session.play({start, LoopMode::Range, start, song.startRow(area.first + area.count)});
    } else if (key('y') || e == Event::CtrlX) {
      Clipboard source{c.session.songVersion(), range(c)};
      if (key('y') || block(c, SectionAction::Remove)) {
        clipboard_ = std::move(source);
        anchor_ = -1;
        c.flash =
            "Copied " + std::to_string(clipboard_.range.count) + " · V pastes links · K pastes independent copies";
      }
    } else if (key('V') || key('K') || e == Event::CtrlV) {
      block(c, key('K') ? SectionAction::Clone : SectionAction::Copy, true);
    } else if (e == Event::Home || e == Event::End || e == Event::PageUp || e == Event::PageDown) {
      detail_ = false;
      const int page = std::max(1, c.height - 10);
      c.cursor.moveOrder(c.session, e == Event::Home     ? -kMaxOrders
                                    : e == Event::End    ? kMaxOrders
                                    : e == Event::PageUp ? -page
                                                         : page);
    } else if (e == Event::Tab || e == Event::TabReverse)
      detail_ = !detail_;
    else if (e == Event::ArrowUp || e == Event::ArrowDown) {
      int dir = e == Event::ArrowUp ? -1 : 1;
      if (detail_)
        field_ = std::clamp(field_ + dir, 0, 9);
      else
        c.cursor.moveOrder(c.session, dir);
    } else if (e == kShiftUp || e == kShiftDown) {
      block(c, SectionAction::Move, false, e == kShiftUp ? -1 : 1);
    } else if (auto n = nudgeOf(e); n.direction)
      nudge(c, detail_ ? field_ : 0, n.direction, n.coarse);
    else if (e == Event::Return) {
      if (detail_)
        edit(c, field_);
      else
        c.request = Context::Request::ShowTracker;
    } else if (key('i') || key('Y')) {
      bool cc = key('Y');
      prompt(
          c, cc ? "Append MIDI and mapped CCs" : "Import MIDI · append to arrangement", "",
          [this, cc](Context& ctx, const std::string& path) {
            try {
              MidiInOptions options;
              options.controllers = cc;
              const auto report = importMidiFile(ctx.session, expandHome(path), options);
              anchor_ = -1;
              ctx.cursor.order = report.firstOrder;
              ctx.cursor.row = ctx.cursor.repeat = 0;
              if (!report.routes.empty()) ctx.track = report.routes.front().track;
              ctx.flash = "MIDI · " + std::to_string(report.notes) + " notes · " + std::to_string(report.controls) +
                          " controls · " + std::to_string(report.patterns) + " patterns";
              ctx.flash += report.warnings.empty() ? " · Ctrl+Z undoes" : " · " + report.warnings.front();
            } catch (const std::exception& ex) {
              ctx.flash = ex.what();
            }
          },
          true);
    } else if (key('n'))
      blank(c);
    else if (key('d'))
      block(c, SectionAction::Clone);
    else if (key('u'))
      block(c, SectionAction::Unlink);
    else if (key('e')) {
      anchor_ = -1;
      isolateCursor(c);
    } else if (key('r') || e == Event::Insert)
      block(c, SectionAction::Copy);
    else if (key('k')) {
      c.cursor.moveAutomation = !c.cursor.moveAutomation;
      c.flash = c.cursor.moveAutomation ? "Song automation follows edited sections · Ctrl+Z undoes edits"
                                        : "Song automation stays at absolute rows";
    } else if (key('b'))
      edit(c, 5);
    else if (key('t'))
      edit(c, 2);
    else if (key('g'))
      edit(c, 4);
    else if (key('a'))
      prompt(c, "Section label", c.session.song().order[c.cursor.order].label,
             [](Context& ctx, const std::string& text) {
               auto s = ctx.session.song();
               s.order[ctx.cursor.order].label = text;
               change(ctx, std::move(s), "Section label");
             });
    else if (key('h'))
      prompt(c, "Pattern name", pattern(c).name, [](Context& ctx, const std::string& text) {
        auto s = ctx.session.song();
        pattern(ctx, s).name = text;
        change(ctx, std::move(s), "Pattern name");
      });
    else if (e == Event::Delete || key('x')) {
      block(c, SectionAction::Remove);
    } else if (key('P')) {
      auto s = c.session.song();
      auto count = std::erase_if(s.patterns, [&](const Pattern& p) {
        return std::none_of(s.order.begin(), s.order.end(), [&](auto& o) { return p.id == o.pattern; });
      });
      if (change(c, std::move(s), "Remove unused patterns"))
        c.flash = "Removed " + std::to_string(count) + " unused patterns · ^Z undoes";
    } else if (key('j')) {
      auto next = c.session.song();
      next.chase = next.chase == ChaseMode::Pitched ? ChaseMode::All
                   : next.chase == ChaseMode::All   ? ChaseMode::Off
                                                    : ChaseMode::Pitched;
      auto mode = next.chase;
      if (change(c, std::move(next), "Note chase"))
        c.flash = mode == ChaseMode::Off   ? "Seek starts at new attacks only"
                  : mode == ChaseMode::All ? "Seek restarts all held keys, including drums"
                                           : "Seek restarts held keys except drums";
    } else if (key('o'))
      c.session.play({0, LoopMode::Song});
    else if (key('[') || key(']')) {
      c.cursor.repeat += key('[') ? -1 : 1;
      c.cursor.sync(c.session);
    } else
      return false;
    return true;
  }
  Hints guide(Context& c) override { return view_.visible() ? view_.guide() : hints(c); }
  Hints hints(Context&) override {
    if (scenes_.visible()) return scenes_.hints();
    if (view_.visible()) return view_.hints();
    return {{"⏎", detail_ ? "Set" : "Grid"},
            {"H", "Song view"},
            {"f", "Build scenes"},
            {"Tab", detail_ ? "Order" : "Setup"},
            {"n", "New"},
            {"z", "Block"},
            {"G", "Loop sections"},
            {"y", "Copy sections"},
            {"^X", "Cut sections"},
            {"V", "Paste linked sections"},
            {"K", "Paste independent copies"},
            {"i", "Import MIDI"},
            {"r", "Link"},
            {"d", "Clone"},
            {"u", "Unlink"},
            {"e", "Isolate this repetition"},
            {"b", "BPM"},
            {"k", "Move song automation with sections"},
            {"g", "Length"},
            {"h", "Rename pattern"},
            {"a", "Label section"},
            {"t", "Transpose"},
            {"Shift ↑ ↓", "Move section"},
            {"← →", "Change pattern / value"},
            {"x P", "Remove link / purge unused"},
            {"[ ]", "Select repetition"},
            {"o", "Loop song"},
            {"j", "Chase notes when starting inside a held gate"},
            {"Y", "Import MIDI + CC"},
            {"?", "Guide"}};
  }
  Element render(Context& c) override {
    sync(c);
    if (scenes_.visible()) return scenes_.render(c);
    if (view_.visible()) return view_.render(c);
    const auto area = range(c);
    const auto& s = c.session.song();
    const auto& cur = c.cursor;
    const auto& p = pattern(c);
    const auto& tr = c.module.transport();
    int links = 0;
    for (const auto& item : s.order)
      if (item.pattern == p.id) links += item.repeat;
    const int count = static_cast<int>(s.order.size());
    const int visible = std::max(1, c.height - 10);
    const int top = std::clamp(cur.order - visible / 2, 0, std::max(0, count - visible));
    const int side = c.width >= 100 ? 34 : 28;
    const int titleWidth = std::max(6, c.width - side - (c.width >= 100 ? 47 : 34));
    Elements list;
    Elements head = {text("  #   ID   "), text("Section") | size(WIDTH, EQUAL, titleWidth), text("  ×  Key   BPM")};
    if (c.width >= 100) head.push_back(text("    Row   Notes"));
    list.push_back(hbox(head) | bold | color(palette::dim));
    list.push_back(separator());
    int row = s.startRow(top);
    for (int i = top; i < std::min(top + visible, count); ++i) {
      const auto& o = s.order[i];
      const auto& pat = s.patterns[s.index(o.pattern)];
      const auto label = o.label.empty() ? pat.name : o.label;
      bool selected = i == cur.order;
      const bool marked = anchor_ >= 0 && i >= area.first && i < area.first + area.count;
      const bool live = tr.playing.load() && !tr.preview.load() && tr.order.load() == i;
      const bool hasCue = std::any_of(s.cues.begin(), s.cues.end(), [&](const Cue& cue) {
        return cue.row >= row && cue.row < row + pat.rows * o.repeat;
      });
      Elements line = {
          text(live       ? "▶"
               : selected ? "›"
               : marked   ? "│"
                          : " ") |
              color(live ? palette::green : palette::accent),
          text(padded(i + 1, 3) + (hasCue ? "◆ " : "  ")) | color(hasCue ? palette::lilac : palette::dim),
          text(fit(pat.id, 4)) | bold | color(palette::lilac) | size(WIDTH, EQUAL, 5),
          text(fit(label, titleWidth - 1)) | color(selected ? palette::accent : palette::text) |
              size(WIDTH, EQUAL, titleWidth),
          text("×" + padded(o.repeat)) | color(palette::value),
          text((o.transpose > 0 ? "+" : "") + std::to_string(o.transpose)) | center | size(WIDTH, EQUAL, 5),
          text(o.bpm ? decimal(o.bpm) : " ·") | color(o.bpm ? palette::green : palette::dim) | size(WIDTH, EQUAL, 6)};
      if (c.width >= 100) {
        line.push_back(text(padded(row, 5) + "   " + std::to_string(pat.notes.size())) | color(palette::dim));
      }
      line.push_back(filler());
      list.push_back(c.item(
          hbox(line) | bgcolor(selected ? palette::raised
                               : marked ? Color::RGB(40, 35, 60)
                                        : palette::bg),
          [this, i](Context& ctx) {
            detail_ = false;
            ctx.cursor.order = i;
            ctx.cursor.row = ctx.cursor.repeat = 0;
          },
          [this](Context&) { detail_ = false; }));
      row += pat.rows * o.repeat;
    }
    list.push_back(filler());
    if (anchor_ >= 0)
      list.push_back(text(" " + std::to_string(area.first + 1) + "–" + std::to_string(area.first + area.count) + " · " +
                          std::to_string(s.startRow(area.first + area.count) - s.startRow(area.first)) +
                          " rows · G loop · y copy · Esc clear") |
                     color(palette::lilac));
    else
      list.push_back(text(" " + std::to_string(s.totalRows()) + " rows   " + std::to_string(s.patterns.size()) +
                          (s.patterns.size() == 1 ? " pattern   " : " patterns   ") + std::to_string(links) +
                          (links == 1 ? " use of " : " uses of ") + fit(p.id, 6)) |
                     color(palette::dim));
    Elements params;
    for (int f = 0; f < 10; ++f) {
      if (f == 5) params.push_back(separator());
      const auto str = f == 0 ? fit(p.id, 7) : f == 3 && !get(c, f) ? "song" : decimal(get(c, f));
      params.push_back(c.value(paramRow(names[f], str, detail_ && f == field_, 16), [this, f](Context&) {
        detail_ = true;
        field_ = f;
      }));
    }
    params.push_back(filler());
    if (!s.cues.empty())
      params.push_back(c.button(text(" ^N  " + std::to_string(s.cues.size()) + " cues & notes") | color(palette::lilac),
                                Event::CtrlN));
    params.push_back(c.button(text(" j Chase · " + std::string(chaseName(s.chase))) |
                                  color(s.chase == ChaseMode::Off ? palette::dim : palette::lilac),
                              Event::Character('j')));
    params.push_back(c.button(text(c.cursor.moveAutomation ? " k Curves follow sections" : " k Curves at fixed rows") |
                                  color(c.cursor.moveAutomation ? palette::value : palette::dim),
                              Event::Character('k')));
    params.push_back(
        text(" Repeat " + std::to_string(cur.repeat + 1) + " / " + std::to_string(s.order[cur.order].repeat)) |
        color(palette::dim));
    params.push_back(text(links > 1 ? " Shared · u makes a copy" : " Independent pattern") |
                     color(links > 1 ? palette::accent : palette::green));
    return vbox(
        {studioBar(c, "ARRANGE"), hbox({pane("Order · " + std::to_string(count), vbox(list), !detail_) | flex,
                                        pane("Section & song", vbox(params), detail_) | size(WIDTH, EQUAL, side)}) |
                                      flex});
  }
};
}  // namespace
std::unique_ptr<Screen> makeArrangeScreen() {
  return std::make_unique<Arrange>();
}
}  // namespace ion::ui
