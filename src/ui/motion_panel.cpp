#include "ui/motion_panel.h"

#include <algorithm>
#include <cmath>

#include "studio/controls.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
Event key(char ch) {
  return Event::Character(ch);
}
constexpr char shortcuts[] = {'a', 'b', 't', 'd', 'n', 'f', 'e'};
constexpr const char* labels[] = {"Value A", "Value B", "Cycles", "Turn %", "Seed", "From", "Through"};
}  // namespace

void MotionPanel::open(Context& c, LaneAddress target, int rows, CurveDisplay current, double at,
                       std::optional<double> mark) {
  if (!current.info) {
    c.flash = "Choose an available control with n";
    return;
  }
  address_ = std::move(target);
  info_ = *current.info;
  base_ = current.base;
  origin_ = current.origin;
  rows_ = rows;
  source_.reset();
  background_.reset();
  if (current.lane) source_ = *current.lane;
  if (current.underlying) background_ = *current.underlying;
  edit_ = {};
  if (mark && *mark != at) {
    edit_.from = std::min(*mark, at);
    edit_.through = std::max(*mark, at);
  } else {
    const auto& s = c.session.song();
    auto span = s.beatsPerBar * s.rowsPerBeat;
    edit_.from = at == rows ? std::max(0, rows - span) : at;
    edit_.through = std::min(double(rows), edit_.from + span);
  }
  auto& m = edit_.spec;
  m.a = clampValue(info_, current.value(edit_.from));
  const float a = toNormalized(info_, m.a);
  m.b = clampValue(info_, fromNormalized(info_, a > .55f ? a - .35f : a + .35f));
  if (m.a == m.b) m.b = a > .5f ? info_.min : info_.max;
  if (info_.curve == Curve::Fader) m.b = clampValue(info_, m.a > -30 ? m.a - 6.f : -18.f);
  if (info_.curve == Curve::Toggle || info_.curve == Curve::Choice) m.wave = Wave::Pulse;
  start_ = edit_;
  active_ = true;
  replace_ = before_ = false;
  field_ = A;
  undo_.clear();
  redo_.clear();
  rebuild();
}
void MotionPanel::close(Context& c) {
  if (active_) c.session.stopSongPreview();
  active_ = false;
  source_.reset();
  background_.reset();
  next_.reset();
}
bool MotionPanel::visible(int field) const {
  const auto& wave = waveDetail(edit_.spec.wave);
  if (field == Cycles) return wave.repeats;
  if (field == Split) return wave.split;
  if (field == Seed) return wave.random;
  return true;
}
void MotionPanel::rebuild() {
  next_.reset();
  error_.clear();
  if (!visible(field_)) field_ = A;
  try {
    next_ = drawMotion(source_ ? &*source_ : nullptr, address_.target, info_, rows_, edit_.from, edit_.through,
                       edit_.spec, true);
  } catch (const std::exception& ex) {
    error_ = ex.what();
  }
}
void MotionPanel::update(Context& c, Settings changed) {
  if (edit_ == changed) return;
  if (undo_.size() == 96) undo_.erase(undo_.begin());
  undo_.push_back(edit_);
  redo_.clear();
  if (edit_.from != changed.from || edit_.through != changed.through) replace_ = false;
  edit_ = changed;
  before_ = false;
  c.session.stopSongPreview();
  rebuild();
}

void MotionPanel::number(Context& c, int field) {
  if (!visible(field)) {
    c.flash = "This shape does not use " + std::string(labels[field]);
    return;
  }
  field_ = field;
  const auto& m = edit_.spec;
  bool discrete = info_.curve == Curve::Toggle || info_.curve == Curve::Choice;
  double current = 0, low = 0, high = 0;
  bool whole = true;
  switch (field) {
    case A:
    case B:
      low = info_.min;
      high = info_.max;
      current = field == A ? m.a : m.b;
      whole = discrete;
      break;
    case First:
    case Last:
      current = field == First ? edit_.from : edit_.through;
      high = rows_;
      whole = false;
      break;
    case Cycles:
      low = 1;
      high = 128;
      current = m.cycles;
      break;
    case Split:
      low = 1;
      high = 99;
      current = 100 * m.split;
      whole = false;
      break;
    case Seed:
      high = 65535;
      current = m.seed;
      break;
  }
  promptNumber(
      c, std::string(labels[field]) + " · " + address_.target, current, low, high,
      [this, field](Context& ctx, double value) {
        auto next = edit_;
        switch (field) {
          case A:
            next.spec.a = static_cast<float>(value);
            break;
          case B:
            next.spec.b = static_cast<float>(value);
            break;
          case Cycles:
            next.spec.cycles = static_cast<int>(value);
            break;
          case Split:
            next.spec.split = value * .01;
            break;
          case Seed:
            next.spec.seed = static_cast<int>(value);
            break;
          case First:
            next.from = value;
            break;
          case Last:
            next.through = value;
            break;
        }
        if (next.from >= next.through) {
          ctx.flash = "From must come before Through";
          return;
        }
        update(ctx, next);
      },
      whole);
}
void MotionPanel::adjust(Context& c, int d, bool coarse) {
  auto next = edit_;
  auto& spec = next.spec;
  int step = d * (coarse ? 8 : 1);
  switch (field_) {
    case A:
      spec.a = stepValue(info_, spec.a, d, coarse);
      break;
    case B:
      spec.b = stepValue(info_, spec.b, d, coarse);
      break;
    case Cycles:
      spec.cycles = std::clamp(spec.cycles + step, 1, 128);
      break;
    case Seed:
      spec.seed = std::clamp(spec.seed + step, 0, 65535);
      break;
    case Split:
      spec.split = std::clamp(spec.split + d * (coarse ? .1 : .01), .01, .99);
      break;
    case First:
      next.from = std::max(0., next.from + step * .125);
      break;
    case Last:
      next.through = std::min(double(rows_), next.through + step * .125);
      break;
  }
  if (next.through > next.from) update(c, next);
}

void MotionPanel::preview(Context& c, bool before) {
  if (c.session.take() || c.session.followsClock()) {
    c.flash = "Finish recording and turn off F10 before previewing";
    return;
  }
  if (!before && !next_) {
    c.flash = error_;
    return;
  }
  auto song = c.session.song();
  if (!before) applyMotion(song, address_, info_, edit_.from, edit_.through, edit_.spec, true);
  int start = static_cast<int>(std::floor(edit_.from + origin_));
  PlayRequest req{start, LoopMode::Range, start, static_cast<int>(std::ceil(edit_.through + origin_))};
  req.previewFrom = edit_.from + origin_;
  req.previewEnd = edit_.through + origin_;
  c.session.previewSong(song, req);
  before_ = before;
  if (source_ && !source_->enabled) c.flash = "Lane bypassed · b in Automation to enable it";
}

bool MotionPanel::handle(Context& c, const Event& e) {
  if (!active_ || e == key('?') || e == key('p')) return false;
  auto is = [&](char ch) { return e == key(ch); };
  auto next = edit_;
  try {
    if (e == Event::Escape) {
      close(c);
      c.flash = "Kept the original automation";
      return true;
    }
    if (e == Event::Return) {
      if (!next_) {
        c.flash = error_;
        return true;
      }
      if (next_->replaced && !replace_) {
        c.flash = "r enables Replace · original points protected";
        return true;
      }
      const auto ref = findControl(c.session, address_.target);
      if (!ref) throw std::runtime_error("Control changed · reopen Draw");
      auto song = c.session.song();
      auto index = address_.pattern.empty() ? -1 : song.index(address_.pattern);
      if (!address_.pattern.empty() && index < 0) throw std::runtime_error("Pattern removed · reopen Draw");
      const auto& lanes = index < 0 ? song.lanes : song.patterns[index].lanes;
      const auto it =
          std::find_if(lanes.begin(), lanes.end(), [&](const Lane& l) { return l.target == address_.target; });
      if ((it != lanes.end()) != source_.has_value() || (source_ && *it != *source_))
        throw std::runtime_error("Lane changed · Esc and reopen Draw");
      applyMotion(song, address_, *c.session.paramInfo(*ref), edit_.from, edit_.through, edit_.spec, replace_);
      c.session.stopSongPreview();
      if (change(c, std::move(song), "Automation · draw " + std::string(waveDetail(edit_.spec.wave).name))) {
        c.flash = "Drew " + std::to_string(next_->added) + " points · Ctrl+Z restores the lane";
        close(c);
      }
      return true;
    }
    if (e == Event::CtrlZ || e == Event::CtrlY) {
      auto& src = e == Event::CtrlZ ? undo_ : redo_;
      auto& dst = e == Event::CtrlZ ? redo_ : undo_;
      if (src.empty()) {
        c.flash = "No more shape edits";
        return true;
      }
      dst.push_back(edit_);
      if (edit_.from != src.back().from || edit_.through != src.back().through) replace_ = false;
      edit_ = src.back();
      src.pop_back();
      c.session.stopSongPreview();
      before_ = false;
      rebuild();
      return true;
    }
    if (is(' ') || is('o')) {
      preview(c, is('o'));
      return true;
    }
    if (is('v')) {
      c.session.stopSongPreview();
      before_ = !before_;
      return true;
    }
    if (is('r')) {
      replace_ = !replace_;
      c.flash = replace_ ? "Replace enabled for this range" : "Original points protected";
      return true;
    }
    if (e == Event::ArrowDown || e == Event::ArrowUp || e == Event::Tab || e == Event::TabReverse) {
      auto direction = e == Event::ArrowUp || e == Event::TabReverse ? -1 : 1;
      do {
        field_ = (field_ + FieldCount + direction) % FieldCount;
      } while (!visible(field_));
      return true;
    }
    for (int field = 0; field < FieldCount; ++field)
      if (is(shortcuts[field]) || (is('/') && field == field_)) {
        number(c, field);
        return true;
      }
    if (auto delta = nudgeOf(e); delta.direction) {
      adjust(c, delta.direction, delta.coarse);
      return true;
    }
    if (is('+') || is('=') || is('-')) {
      adjust(c, is('-') ? -1 : 1, false);
      return true;
    }
    if (is('k'))
      next.spec.knob = !edit_.spec.knob;
    else if (is('x'))
      std::swap(next.spec.a, next.spec.b);
    else if (is('0'))
      next = start_;
    else {
      int choice = -1;
      int count = static_cast<int>(waves.size());
      if (is('[') || is(']')) choice = (static_cast<int>(edit_.spec.wave) + count + (is(']') ? 1 : -1)) % count;
      for (int i = 0; i < count; ++i)
        if (is(static_cast<char>('1' + i))) choice = i;
      if (choice < 0) {
        c.flash = "Enter to add points · Esc to leave Draw";
        return true;
      }
      next.spec.wave = static_cast<Wave>(choice);
      if (!waves[choice].repeats)
        next.spec.cycles = 1;
      else if (!waveDetail(edit_.spec.wave).repeats || choice != static_cast<int>(edit_.spec.wave)) {
        if (next.spec.cycles == 1 && (next.spec.wave == Wave::Steps || next.spec.wave == Wave::Random))
          next.spec.cycles = 4;
      }
    }
    update(c, next);
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}

Hints MotionPanel::hints() const {
  return {{"1-9", "Shape"},
          {"↑↓", "Field"},
          {"←→", "Adjust"},
          {"/", "Type"},
          {"Spc", "Hear"},
          {"o", "Original"},
          {"⏎", "Keep"},
          {"Esc", "Discard"},
          {"[ ]", "Previous or next shape"},
          {"a b", "Type A or B in native units"},
          {"x", "Swap A and B"},
          {"t", "Cycles or steps"},
          {"d", "Time to turn, %"},
          {"n", "Seed for random shapes"},
          {"k", "Knob or native interpolation"},
          {"f e", "From and through rows"},
          {"r", "Allow replacing existing points"},
          {"v", "Show before / after"},
          {"0", "Reset settings"},
          {"^Z", "Undo shape change"},
          {"^Y", "Redo shape change"},
          {"F8", "Stop"}};
}

Element MotionPanel::render(Context& c) {
  const auto& m = edit_.spec;
  const auto& choice = waveDetail(m.wave);
  const bool narrow = c.width < 100;
  const auto& transport = c.module.transport();
  bool playing = transport.playing.load() && transport.preview.load();
  std::optional<double> live;
  if (playing) live = transport.global.load() - origin_;
  auto controls = [&](char k, std::string label, bool on, Color ink) {
    return c.button(badge(std::move(label), ink, on), key(k));
  };
  auto side = std::min(32, std::max(22, c.width / 3));
  int w = std::max(6, c.width - side - 3);
  int h = std::max(3, c.height - 11);
  auto original = source_ ? &*source_ : nullptr;
  auto lane = before_ || !next_ ? original : &next_->lane;
  CurveDisplay chart{&info_, lane, background_ ? &*background_ : nullptr, base_, origin_};
  auto cursor = field_ == Last ? edit_.through : edit_.from;
  auto graph = chart.render(w, h, c.session.song().rowsPerBeat, {edit_.from, edit_.through}, cursor, live, {});
  auto title = hbox({badge("DRAW AUTOMATION", palette::accent),
                     text("  " + fit((address_.pattern.empty() ? "Song" : address_.pattern) + " · " + address_.target,
                                     std::max(5, c.width - 47))) |
                         bold,
                     filler(), controls('v', before_ ? "v Original" : "v Preview", false, palette::value),
                     controls('k', m.knob ? "k Knob" : "k Native", false, palette::lilac)});
  Elements choices;
  constexpr const char* shortNames[] = {"Ramp", "Ease", "Tri", "Wave", "Pulse", "Pump", "Step", "Rand", "Drift"};
  for (int i = 0; i < static_cast<int>(waves.size()); ++i) {
    auto shortcut = static_cast<char>('1' + i);
    choices.push_back(controls(shortcut, std::string(1, shortcut) + " " + (narrow ? shortNames[i] : waves[i].name),
                               i == static_cast<int>(m.wave), palette::accent));
    if (c.width >= 112 && i < static_cast<int>(waves.size()) - 1) choices.push_back(filler());
  }
  std::string values[] = {formatValue(info_, m.a),         formatValue(info_, m.b), std::to_string(m.cycles),
                          decimal(100 * m.split, 2) + "%", std::to_string(m.seed),  decimal(edit_.from, 3),
                          decimal(edit_.through, 3)};
  Elements fields;
  for (int i = 0; i < FieldCount; ++i) {
    if (!visible(i)) continue;
    std::string name = labels[i];
    if (i == Cycles && (m.wave == Wave::Steps || m.wave == Wave::Random)) name = "Steps";
    auto line =
        hbox({text(" " + std::string(1, shortcuts[i]) + " " + name), filler(), text(fit(values[i], side - 15) + " ")}) |
        color(field_ == i ? palette::accent : palette::text);
    if (field_ == i) line = line | inverted | bold;
    fields.push_back(c.value(line, [this, i](Context&) { field_ = i; }, key(shortcuts[i])));
  }
  const double span = edit_.through - edit_.from;
  fields.push_back(filler());
  fields.push_back(text(" " + decimal(span / m.cycles, 3) + (m.cycles == 1 ? " rows" : " rows each")) |
                   color(palette::dim));
  fields.push_back(controls('x', "x Swap A and B", false, palette::lilac));
  auto sidePanel = pane("Shape", vbox(std::move(fields)), palette::value) | size(WIDTH, EQUAL, side);
  auto axis =
      hbox({text(" " + decimal(edit_.from, 3)), filler(), text(decimal(edit_.through, 3) + " ")}) | color(palette::dim);
  auto primary = pane(std::string(playing ? "▶ " : "") + choice.name, vbox({graph, axis}), palette::value) | flex;
  auto replaced = next_ ? next_->replaced : 0;
  auto status =
      hbox({controls(' ', playing && !before_ ? "Playing" : "Space Hear", playing && !before_, palette::green),
            controls('o', "o Original", playing && before_, palette::lilac), filler(),
            text(next_ ? std::to_string(next_->added) + " points " : "") | color(palette::dim),
            controls('r', replace_ ? "r Replace" : "r Protect", replace_, replace_ ? palette::record : palette::dim)});
  std::string line = choice.description;
  Color ink = palette::dim;
  if (!error_.empty()) {
    line = error_;
    ink = palette::record;
  } else if (replaced) {
    line = std::to_string(replaced) + " existing point" + (replaced == 1 ? "" : "s") +
           (replace_ ? " will be replaced · Enter keeps this shape" : " protected · r to replace");
    ink = replace_ ? palette::record : palette::value;
  } else if (source_ && !source_->enabled) {
    line = "Bypassed lane · b in Automation to enable";
    ink = palette::record;
  }
  return vbox({title, hbox(std::move(choices)), hbox({primary, sidePanel}) | flex,
               text(" " + fit(line, c.width - 2)) | color(ink), status});
}
}  // namespace ion::ui
