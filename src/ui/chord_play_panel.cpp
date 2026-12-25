#include "ui/chord_play_panel.h"

#include <algorithm>
#include <cmath>

#include "studio/polyphony.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
const auto keyNames =
    std::array<std::string_view, 9>{"Stack", "Pulse", "Up", "Down", "Bounce", "Out-in", "In-out", "Bass", "Edit"};
int wrap(int i, int n) {
  return (i % n + n) % n;
}
int modeIndex(std::string_view id) {
  return static_cast<int>(std::find(kPlayModes.begin(), kPlayModes.end(), id) - kPlayModes.begin());
}
bool silent(const PlayStep& step) {
  return step.pick == "rest" || step.pick == "tie";
}
std::vector<PlayStep> columns(const Chord& chord, int voices) {
  auto steps = playCycle(chord.play, voices);
  if (chord.play.mode == "pulse")
    steps.resize(static_cast<std::size_t>(
        std::min(kMaxPlaySteps, (chord.rows + chord.play.stepRows - 1) / chord.play.stepRows)));
  return steps;
}
ChordPlay editable(const Chord& chord, int voices) {
  auto steps = columns(chord, voices);
  if (chord.play.mode == "stack")
    steps.resize(
        static_cast<std::size_t>(std::min(kMaxPlaySteps, (chord.rows + chord.play.stepRows - 1) / chord.play.stepRows)),
        PlayStep{"tie"});
  return {"custom", chord.play.stepRows, std::move(steps)};
}

std::string delta(int n) {
  return (n > 0 ? "+" : std::string()) + std::to_string(n);
}
int percent(double value) {
  return static_cast<int>(std::lround(100 * value));
}
std::string pickLabel(const PlayStep& step, int voices) {
  if (step.pick == "rest") return "Rest";
  if (step.pick == "tie") return "Tie";
  if (step.pick == "low") return "Bass";
  if (step.pick == "high") return "Top";
  if (step.pick == "upper") return "Upper";
  if (step.pick == "edges") return "Bass + top";
  if (step.pick == "all") return "All";
  auto pos = playVoices(step, voices);
  std::string label;
  for (int n : pos) label += (label.empty() ? "" : "+") + std::to_string(n);
  if (step.voices.back() > voices) label += " (folded)";
  return label;
}
Element centerText(const std::string& label, int w, Color ink, Color bg) {
  return hbox({filler(), text(fit(label, w)) | color(ink), filler()}) | size(WIDTH, EQUAL, w) | bgcolor(bg);
}
}  // namespace
void ChordPlayPanel::open(const Chord& start) {
  custom_ = start.play.mode == "custom" ? start.play : ChordPlay{};
  column_ = 0;
  voice_ = 1;
  all_ = false;
  undo_.clear();
  redo_.clear();
}
void ChordPlayPanel::clamp(const Chord& choice, int voices) {
  voice_ = std::clamp(voice_, 1, voices);
  column_ = std::clamp(column_, 0, static_cast<int>(columns(choice, voices).size()) - 1);
}

ChordPlayPanel::Action ChordPlayPanel::handle(Context& ctx, const Event& e, Chord& choice, int voices) {
  auto key = [&](char c) { return e == Event::Character(c); };
  if (e == Event::Escape) return Action::Cancel;
  if (e == Event::Return) return Action::Accept;
  if (key(' ') || key('z')) return Action::Hear;
  if (key('c')) return Action::Compare;
  if (key('v')) return Action::Draft;
  if (key('o')) return Action::Loop;
  if (key('b')) return Action::Backing;
  if (e == Event::F4) return Action::Fit;
  if (key('p') || key('?') || e == Event::F1 || e == Event::CtrlK) return Action::Pass;
  if (key('y')) {
    if (ctx.session.song().harmony.draft.empty()) {
      ctx.flash = "Add a draft slot first";
      return Action::Handled;
    }
    all_ = !all_;
    ctx.flash = all_ ? "Hear all · Enter copies this rhythm to all slots, keeping their lengths"
                     : "Single chord · edits stay on this shape";
    return all_ ? Action::Draft : Action::Hear;
  }
  clamp(choice, voices);
  auto& p = choice.play;
  const int size = static_cast<int>(columns(choice, voices).size());
  if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::ArrowUp || e == Event::ArrowDown ||
      e == Event::Home || e == Event::End) {
    if (e == Event::ArrowUp || e == Event::ArrowDown)
      voice_ = std::clamp(voice_ + (e == Event::ArrowUp ? 1 : -1), 1, voices);
    else
      column_ = e == Event::Home  ? 0
                : e == Event::End ? size - 1
                                  : wrap(column_ + (e == Event::ArrowLeft ? -1 : 1), size);
    return Action::Handled;
  }
  Edit before{p, custom_, choice.rows, column_};
  if (e == Event::Backspace || e == Event::CtrlZ || e == Event::CtrlY) {
    const bool redo = e == Event::CtrlY;
    auto& history = redo ? redo_ : undo_;
    if (history.empty()) {
      ctx.flash = redo ? "No later grid edit" : "No earlier grid edit";
      return Action::Handled;
    }
    (redo ? undo_ : redo_).push_back(std::move(before));
    auto entry = std::move(history.back());
    history.pop_back();
    p = std::move(entry.play);
    custom_ = std::move(entry.custom);
    choice.rows = entry.rows;
    column_ = entry.column;
    clamp(choice, voices);
    return Action::Hear;
  }
  int mode = -1;
  if (e == Event::Tab || e == Event::TabReverse)
    mode = wrap(modeIndex(p.mode) + (e == Event::Tab ? 1 : -1), static_cast<int>(kPlayModes.size()));
  if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '9')
    mode = e.character()[0] - '1';
  if (mode >= 0) {
    const auto id = kPlayModes[mode];
    if (p.mode == id) return Action::Hear;
    if (p.mode == "custom") custom_ = p;
    if (id == "custom") {
      int rows = p.stepRows;
      p = custom_.mode == "custom" ? custom_ : editable(choice, voices);
      p.stepRows = rows;
    } else
      p = {std::string(id), p.stepRows, {}};
    column_ = 0;
  } else if (key('[') || key(']')) {
    p.stepRows = std::clamp(p.stepRows + (key('[') ? -1 : 1), 1, 32);
  } else if (key('-') || key('+') || key('=') || e == Event::PageUp || e == Event::PageDown || key('f')) {
    if (all_) {
      ctx.flash = "All slots keep their lengths · y edits a single chord";
      return Action::Handled;
    }
    if (key('f')) {
      if (p.mode == "stack") return Action::Hear;
      choice.rows = std::min(kMaxRows, p.stepRows * size);
    } else {
      const int beat = ctx.session.song().rowsPerBeat;
      const int dir = e == Event::PageUp ? beat : e == Event::PageDown ? -beat : key('-') ? -1 : 1;
      choice.rows = std::clamp(choice.rows + dir, 1, kMaxRows);
    }
  } else {
    // Any cell edit takes a local copy of the visible automatic cycle.
    // Change it freely and switch back through styles without losing it.
    auto next = p.mode == "custom" ? p : editable(choice, voices);
    auto& list = next.steps;
    auto& step = list[column_];
    if (key('a')) {
      auto positions = playVoices(step, voices);
      auto at = std::lower_bound(positions.begin(), positions.end(), voice_);
      if (at != positions.end() && *at == voice_)
        positions.erase(at);
      else
        positions.insert(at, voice_);
      if (positions.empty())
        step = PlayStep{"rest"};
      else {
        step.pick = "voices";
        step.voices = std::move(positions);
      }
    } else if (key('h') || key('x') || key('t') || key('k')) {
      std::string pick = key('x') ? "rest" : key('t') ? "tie" : "all";
      if (key('k')) {
        constexpr std::array<std::string_view, 5> picks{"all", "low", "high", "upper", "edges"};
        auto i = std::find(picks.begin(), picks.end(), step.pick);
        pick = i == picks.end() || i + 1 == picks.end() ? picks[0] : *(i + 1);
      }
      if (column_ == 0 && pick == "tie") {
        ctx.flash = "Move one step right to tie to the first step";
        return Action::Handled;
      }
      step.pick = pick;
      step.voices.clear();
      if (silent(step)) step = PlayStep{pick};
    } else if (key('d')) {
      if (list.size() >= kMaxPlaySteps) {
        ctx.flash = "Up to 32 steps per cycle";
        return Action::Handled;
      }
      auto copy = step;
      list.insert(list.begin() + column_ + 1, std::move(copy));
      ++column_;
    } else if (e == Event::Delete) {
      if (list.size() <= 1) {
        ctx.flash = "Keep at least one step";
        return Action::Handled;
      }
      list.erase(list.begin() + column_);
      if (list.front().pick == "tie") list.front() = PlayStep{"rest"};
    } else if (key('j') || key('J') || key('g') || key('G') || key('0') || e == kShiftUp || e == kShiftDown ||
               e == kShiftLeft || e == kShiftRight) {
      if (silent(step)) {
        ctx.flash = "Pick sounding notes first";
        return Action::Handled;
      }
      if (key('0')) {
        step.gate = 0;
        step.accent = 0;
      } else if (key('j') || key('J') || e == kShiftUp || e == kShiftDown)
        step.accent = std::clamp(step.accent + ((key('J') || e == kShiftUp) ? 5 : -5), -126, 126);
      else
        step.gate = std::clamp(percent(step.gate ? step.gate : choice.gate) + ((key('G') || e == kShiftRight) ? 5 : -5),
                               5, 100) /
                    100.;
    } else if (!key('e')) {
      if (key('q') || key('w') || e == Event::CtrlS)
        ctx.flash = "Enter keeps this edit · Esc cancels before saving or quitting";
      return Action::Handled;
    }
    p = std::move(next);
  }
  if (before.play != p || before.rows != choice.rows) {
    if (undo_.size() >= 128) undo_.erase(undo_.begin());
    undo_.push_back(std::move(before));
    redo_.clear();
  }
  clamp(choice, voices);
  return Action::Hear;
}

Hints ChordPlayPanel::hints() const {
  return {{"1–9", "Style"},
          {"Spc", "Hear"},
          {"o", "Loop"},
          {"c", "Before"},
          {"v", "Draft"},
          {"y", "All slots"},
          {"⏎", "Keep"},
          {"Esc", "Cancel"},
          {"Tab", "Next play style"},
          {"[ ]", "Rows per step"},
          {"− +", "Length in rows"},
          {"PgUp PgDn", "Length by beat"},
          {"f", "Fit one cycle"},
          {"↑↓ ←→", "Pick a voice and step"},
          {"a", "Toggle note"},
          {"x", "Rest"},
          {"t", "Tie to previous"},
          {"h", "All tones"},
          {"k", "Cycle bass, top, upper, edges, all"},
          {"e", "Copy this style into Custom"},
          {"d", "Duplicate step"},
          {"Del", "Delete step"},
          {"j J", "Less / more emphasis"},
          {"g G", "Shorten / lengthen gate"},
          {"0", "Clear accent and gate overrides"},
          {"b", "Hear with backing"},
          {"F4", "Fit voices"},
          {"Backspace", "Undo one change"},
          {"^Y", "Redo"}};
}

Element ChordPlayPanel::render(Context& ctx, const Chord& chord, const Voiced& voice, int slot, int playingRow,
                               bool loop, Element backing) {
  const int count = static_cast<int>(voice.pitches.size());
  clamp(chord, count);
  const auto& p = chord.play;
  const auto steps = columns(chord, count);
  const int total = static_cast<int>(steps.size());
  const int unit = p.mode == "stack" ? chord.rows : p.stepRows;
  const int live = playingRow < 0 ? -1 : (playingRow / unit) % total;
  const auto& sel = steps[column_];
  const int w = std::max(35, ctx.width), h = ctx.height;
  const bool compact = h < 20;
  const bool wide = w >= 98;
  const auto mode = modeIndex(p.mode);
  const auto focus = palette::accent;
  const auto mask = palette::lilac;
  const auto base = palette::bg;
  const auto dim = palette::dim;
  const auto note = palette::value;
  const auto tool = [&](char k, std::string title, Color col, bool filled = false) {
    return ctx.button(badge(std::string(1, k) + " " + title, col, filled), Event::Character(k));
  };
  auto scope = slot < 0 ? "Shape" : ("Slot " + std::to_string(slot + 1));
  const auto scopeLabel = all_ ? "All " + std::to_string(ctx.session.song().harmony.draft.size()) + " slots" : scope;
  const auto shape = all_ ? "Use rhythm only · keep lengths" : std::to_string(chord.rows) + " rows   − +";
  Elements top = {badge(fit(voice.name, 17), mask),
                  text(" "),
                  tool('y', scopeLabel, all_ ? palette::record : note, all_),
                  text(" "),
                  text(fit(shape, w - 48)) | color(all_ ? palette::record : palette::text),
                  filler(),
                  std::move(backing)};
  const int nStyles = static_cast<int>(keyNames.size());
  const int space = w >= 62 ? 1 : 0;
  const int card = std::max(3, (w + space) / nStyles - space);
  Elements modes;
  for (int i = 0; i < nStyles; ++i) {
    const auto active = i == mode;
    std::string label = std::to_string(i + 1) + " " + std::string(keyNames[i]);
    if (card < 8) {
      static constexpr std::array<std::string_view, 9> shortNames{"Hold", "Rpt", "Up",   "Down", "Both",
                                                                  "Out",  "In",  "Bass", "Edit"};
      label = std::to_string(i + 1) + " " + std::string(shortNames[i]);
      if (card < 6) label = std::to_string(i + 1) + std::string(shortNames[i].substr(0, 1));
    }
    auto button = centerText(label, card, active ? base : palette::text, active ? mask : palette::raised);
    modes.push_back(ctx.button(button | bold, Event::Character(static_cast<char>('1' + i))));
    if (i + 1 < nStyles && space) modes.push_back(text(" "));
  }
  const int used = std::min(total, (chord.rows + unit - 1) / unit);
  std::string cycle = std::to_string(total) + " step" + (total == 1 ? "" : "s");
  if (used < total)
    cycle += " · " + std::to_string(used) + " fit";
  else if (total * unit < chord.rows)
    cycle += " · loops";
  if (all_) cycle = "Each slot restarts";
  auto stats = hbox({text(" " + std::string(playLabel(p.mode))) | bold | color(mask), text("   "),
                     text("[ ] ") | color(focus), text(std::to_string(p.stepRows) + " r/step") | color(note),
                     text("   " + cycle + " ") | color(!all_ && used < total ? focus : dim), filler(),
                     tool('o', loop ? "Stop" : "Loop", palette::green, loop)});
  const int available = w - 13;
  const bool detail = available - 8 * total >= 28;
  const int cell = std::clamp((available - (detail ? 28 : 0)) / std::max(1, total), 4, wide ? 16 : 12);
  const int shown = std::min(std::max(1, available / cell), total);
  const int start = std::clamp(column_ - shown / 2, 0, total - shown);
  const bool levels = h >= 22;
  const int visible = std::max(1, std::min(count, h - 11 - (levels ? 2 : 0) - (compact ? 0 : 1)));
  const int bottom = std::clamp(voice_ - visible / 2, 1, count - visible + 1);
  auto rowLabel = [&](std::string t, Color ink) { return text(" " + t) | color(ink) | size(WIDTH, EQUAL, 10); };
  Elements grid;
  Elements head = {rowLabel(start ? "‹ Step" : "  Step", dim)};
  std::vector<std::vector<int>> sounding;
  for (const auto& step : steps) {
    if (step.pick == "tie" && !sounding.empty()) {
      auto prev = sounding.back();
      sounding.push_back(std::move(prev));
    } else
      sounding.push_back(playVoices(step, count));
  }
  const auto cellBg = [&](int i) { return i == column_ ? palette::raised : (i % 2 ? base : palette::surface); };
  const auto cellColor = [&](int i) {
    return i == live ? palette::green : i == column_ ? focus : (all_ || i < used) ? note : palette::faint;
  };
  for (int i = start; i < start + shown; ++i) {
    std::string n = (i == live                 ? "▶"
                     : steps[i].pick == "rest" ? "×"
                     : steps[i].pick == "tie"  ? "─"
                     : (!all_ && i >= used)    ? "·"
                                               : "") +
                    padded(i + 1);
    head.push_back(ctx.button(centerText(n, cell - 1, cellColor(i), cellBg(i)) | bold, Event::Character('z'),
                              [this, i](Context&) { column_ = i; }));
    head.push_back(text(" "));
  }
  if (start + shown < total) head.push_back(text("›") | color(dim));
  grid.push_back(hbox(head));
  for (int n = bottom + visible - 1; n >= bottom; --n) {
    auto tag = padded(n) + " " + noteName(voice.pitches[n - 1]);
    Elements row = {rowLabel(tag, voice_ == n ? focus : dim)};
    for (int i = start; i < start + shown; ++i) {
      bool on = std::find(sounding[i].begin(), sounding[i].end(), n) != sounding[i].end();
      bool at = i == column_ && n == voice_, outside = !all_ && i >= used;
      const bool held = steps[i].pick == "tie";
      std::string glyph = on ? (held ? "━━" : at ? "◆" : "●") : (at ? "◇" : "·");
      auto ink = at ? base : on ? (outside ? dim : base) : palette::faint;
      auto bg = at   ? focus
                : on ? (outside     ? palette::border
                        : i == live ? palette::green
                        : held      ? note
                                    : mask)
                     : cellBg(i);
      row.push_back(ctx.button(centerText(glyph, cell - 1, ink, bg), Event::Character('a'), [this, n, i](Context&) {
        column_ = i;
        voice_ = n;
      }));
      row.push_back(text(" "));
    }
    grid.push_back(hbox(row));
  }
  if (levels) {
    for (int r = 0; r < 2; ++r) {
      Elements row = {rowLabel(r == 0 ? "j J  Vel" : "g G  %", dim)};
      for (int i = start; i < start + shown; ++i) {
        const auto& step = steps[i];
        const int value =
            r == 0 ? std::clamp(chord.velocity + step.accent, 1, 127) : percent(step.gate ? step.gate : chord.gate);
        auto v = silent(step) ? "·" : std::to_string(value);
        const bool changed = r == 0 ? step.accent != 0 : step.gate != 0;
        row.push_back(centerText(v, cell - 1, changed ? cellColor(i) : dim, cellBg(i)));
        row.push_back(text(" "));
      }
      grid.push_back(hbox(row));
    }
  }
  std::string title = "Voice × step";
  if (visible < count) title += " · ↑↓ " + std::to_string(voice_) + "/" + std::to_string(count);
  if (w > 64) title += "   a Toggle    k Group    x Rest    t Tie";
  const auto selected = pickLabel(sel, count);
  const auto gate = percent(sel.gate ? sel.gate : chord.gate);
  const auto emphasis = silent(sel) ? "" : ("  j J  " + delta(sel.accent) + "   g G  " + std::to_string(gate) + "%");
  Elements info = {badge("Step " + padded(column_ + 1), focus),
                   text(" " + fit(selected, std::max(5, w - 52)) + " ") | color(mask), text(emphasis) | color(note),
                   filler(), tool('d', "Copy", dim)};
  auto before = tool('c', "Before", dim);
  auto hear = tool('v', "Draft", note);
  auto keep = ctx.button(badge(all_       ? "Enter Apply to all"
                               : slot < 0 ? "Enter Keep shape"
                                          : "Enter Update slot",
                               all_ ? palette::record : mask, false),
                         Event::Return);
  Element contents = vbox(grid);
  if (detail) {
    const int width = available - cell * shown - 1;
    const int lines = visible + 1 + (levels ? 2 : 0);
    std::string pitches;
    for (int n : sounding[column_]) pitches += (pitches.empty() ? "" : " ") + noteName(voice.pitches[n - 1]);
    Elements inspector = {text(" " + fit(selected, width - 2)) | bold | color(mask),
                          text(" " + fit(pitches, width - 2)) | color(note)};
    if (lines >= 3) inspector.push_back(text(" " + std::to_string(sounding[column_].size()) + " voices") | color(dim));
    if (lines >= 4) inspector.push_back(text(" Strum " + delta(percent(chord.strum)) + "%") | color(dim));
    inspector.push_back(filler());
    if (lines >= 5) inspector.push_back(hbox({tool('k', "Group", note), tool('h', "All", dim)}));
    if (lines >= 6) inspector.push_back(hbox({tool('x', "Rest", dim), tool('t', "Tie", note)}));
    if (lines >= 7) inspector.push_back(hbox({tool('j', "Softer", dim), tool('J', "Louder", focus)}));
    if (lines >= 8) inspector.push_back(hbox({tool('g', "Shorter", dim), tool('G', "Longer", focus)}));
    contents = hbox({contents, filler(), vbox(inspector) | size(WIDTH, EQUAL, width) | bgcolor(palette::surface)});
  }
  Elements body = {studioBar(ctx, "CHORD PLAY"), hbox(top), hbox(modes), stats,
                   pane(title, contents, true),  hbox(info)};
  if (!compact)
    body.push_back(text(fit("  ←→ Move   ↑↓ Voice   h All   d Copy   Del Remove   f Fit cycle   0 Reset", w)) |
                   color(dim));
  auto warning = polyphony(ctx.session, ctx.track).warning(playPolyphony(chord, count));
  if (!warning.empty())
    body.push_back(ctx.button(text(" " + warning) | color(palette::record), Event::F4));
  else if (h >= 25)
    body.push_back(text(fit("  Tab changes style   e copies to Custom   Backspace undoes   Esc cancels", w)) |
                   color(dim));
  // The grid displays a single cycle. This strip shows what survives across
  // the entire slot, including clipped steps, ties and near-silent accents.
  if (h >= visible + (levels ? 2 : 0) + 15 && w >= 58) {
    const auto events = playChord(chord, voice);
    int columns = std::min(chord.rows, w - 20);
    std::vector<int> velocity(columns);
    for (auto& hit : events) {
      auto& value = velocity[hit.row * columns / chord.rows];
      value = std::max(value, hit.velocity);
    }
    const int density = std::clamp((w - 20) / columns, 1, 6);
    static constexpr std::string_view peaks[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    Elements strip = {text(" Hits  ") | color(dim)};
    for (int col = 0; col < columns; ++col) {
      const int tick = col * chord.rows / columns;
      const auto ink = playingRow >= 0 && playingRow * columns / chord.rows == col ? palette::green
                       : velocity[col]                                             ? note
                                                                                   : palette::faint;
      strip.push_back(centerText(std::string(peaks[(velocity[col] + 15) / 16]), density, ink,
                                 (tick / ctx.session.song().rowsPerBeat) % 2 ? palette::surface : palette::raised));
    }
    strip.push_back(text(" " + std::to_string(events.size()) + " keys") | color(dim));
    if (h >= visible + (levels ? 2 : 0) + 18)
      body.push_back(pane(all_ ? "Grid example · velocity" : "Velocity · whole slot", hbox(strip), false));
    else
      body.push_back(hbox(strip));
  }
  body.push_back(filler());
  body.push_back(hbox({ctx.button(badge("Space Hear", palette::green, false), Event::Character(' ')), text(" "), before,
                       text(" "), hear, filler(), keep}));
  return vbox(body);
}
}  // namespace ion::ui
