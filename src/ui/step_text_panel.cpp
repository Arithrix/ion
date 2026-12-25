#include "ui/step_text_panel.h"

#include <algorithm>
#include <cmath>
#include <ftxui/screen/string.hpp>

#include "engine/drum/drum_engine.h"
#include "ui/edit_line.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr const char* modes[] = {"Empty", "Overlay", "Replace", "Hit only"};
constexpr const char* labels[] = {"Hit key", "Stride", "Repeat", "Velocity", "Gate", "Chance", "Ratchet", "Delay"};
constexpr const char* advice[] = {"Only write on an empty range", "Keep other voices in the selected rows",
                                  "Replace the whole strip in this range", "Replace only x hits at the chosen pitch"};
constexpr std::string_view shortcuts = "xsrvgbjd";
}  // namespace

void StepTextPanel::open(Context& c, int first, int end, int pitch) {
  if (c.session.take() || c.session.review()) {
    c.flash = "Finish recording before editing steps";
    return;
  }
  song_ = c.session.songVersion();
  id_ = c.cursor.patternIndex(c.session);
  origin_ = c.cursor.global(c.session) - c.cursor.row;
  links_ = 0;
  for (const auto& e : song_->order)
    if (e.pattern == song_->patterns[id_].id) links_ += e.repeat;
  from_ = first;
  end_ = end;
  if (pitch < 0 && c.session.track(c.track).engine == EngineType::Drum) {
    const int pad = c.pad[c.track];
    pitch = static_cast<int>(
                std::lround(c.session.param(engineParamRef(c.track, DrumEngine::param(pad, DrumEngine::kNote))))) -
            song_->order[c.cursor.order].transpose;
  }
  pitch_ = pitch >= 0 && pitch < 128 ? pitch : 60;
  edit_ = {};
  edit_.line.hit = pitch_;
  edit_.line.track = c.track;
  edit_.line.from = from_;
  field_ = Hit;
  editing_ = true;
  changed(c);
}
void StepTextPanel::close(Context& c) {
  if (active()) c.session.stopSongPreview();
  song_.reset();
  result_.reset();
  undo_.clear();
  redo_.clear();
  edit_ = {};
}
void StepTextPanel::changed(Context& c) {
  c.session.stopSongPreview();
  before_ = false;
  result_.reset();
  error_.clear();
  dirty_ = true;
  focus_ = 0;
}
void StepTextPanel::checkpoint(Context& c) {
  undo_.push_back(edit_);
  size_t size = 0;
  for (const auto& item : undo_) size += item.line.text.size();
  while (undo_.size() > 64 || size > 4 * kMaxStepText) {
    size -= undo_.front().line.text.size();
    undo_.erase(undo_.begin());
  }
  redo_.clear();
  changed(c);
}
void StepTextPanel::load(Context& c, bool one) {
  const auto& line = edit_.line;
  try {
    auto steps = readSteps(song_->patterns[id_], line.track, from_, end_, song_->rowsPerBeat, one ? line.hit : -1);
    steps.hit = line.hit;
    checkpoint(c);
    edit_.line = std::move(steps);
    edit_.caret = edit_.line.text.size();
    editing_ = true;
    c.flash = one ? "Read key " + noteName(line.hit) + " · single-key replacement" : "Read strip · replace this range";
  } catch (const std::exception& e) {
    c.flash = e.what();
  }
}
void StepTextPanel::rebuild() {
  if (!dirty_) return;
  dirty_ = false;
  if (edit_.line.text.empty()) return;
  try {
    auto result = applySteps(song_->patterns[id_], song_->harmony, edit_.line);
    if (result.end > end_) throw std::invalid_argument("Line extends past the marked rows");
    result_ = std::move(result);
  } catch (const std::exception& e) {
    error_ = e.what();
  }
}
StepTextPanel::Limits StepTextPanel::limits(int field) const {
  const auto& line = edit_.line;
  switch (field) {
    case Hit:
      return {double(line.hit), 0, 127, true};
    case Stride:
      return {double(line.stride), 1, double(end_ - from_), true};
    case Repeat:
      return {double(line.repeat), 1, double(end_ - from_), true};
    case Velocity:
      return {double(line.velocity), 1, 127, true};
    case Gate:
      return {line.gate.value_or(0.), 0, 512, false};
    case Chance:
      return {double(line.chance), 0, 100, true};
    case Ratchet:
      return {double(line.ratchet), 1, 16, true};
    default:
      return {line.delay, 0, .999999, false};
  }
}
void StepTextPanel::adjust(Context& c, int field, double value) {
  auto bounds = limits(field);
  value = std::clamp(value, bounds.low, bounds.high);
  if (value == bounds.value) return;
  checkpoint(c);
  auto& l = edit_.line;
  switch (field) {
    case Hit:
      l.hit = static_cast<int>(value);
      break;
    case Stride:
      l.stride = static_cast<int>(value);
      break;
    case Repeat:
      l.repeat = static_cast<int>(value);
      break;
    case Velocity:
      l.velocity = static_cast<int>(value);
      break;
    case Gate:
      if (value < .001)
        l.gate.reset();
      else
        l.gate = value;
      break;
    case Chance:
      l.chance = static_cast<int>(value);
      break;
    case Ratchet:
      l.ratchet = static_cast<int>(value);
      break;
    case Delay:
      l.delay = value;
      break;
  }
}
void StepTextPanel::exact(Context& c, int field) {
  field_ = field;
  const auto b = limits(field);
  promptNumber(
      c, field == Gate ? "Gate in rows · 0 follows stride" : labels[field], b.value, b.low, b.high,
      [this, field](Context& ctx, double v) { adjust(ctx, field, v); }, b.whole);
}

void StepTextPanel::preview(Context& c, bool original) {
  rebuild();
  if (c.session.take() || c.session.followsClock()) {
    c.flash = "End recording and turn off F10 before listening";
    return;
  }
  if (!result_) {
    c.flash = error_.empty() ? "Type a line first" : error_;
    return;
  }
  const int first = origin_ + from_;
  PlayRequest request{first, LoopMode::Range, first, origin_ + result_->end};
  if (original)
    c.session.previewSong(*song_, request);
  else {
    auto copy = *song_;
    copy.patterns[id_].notes = result_->notes;
    normalizeSong(copy);
    c.session.previewSong(copy, request);
  }
  before_ = original;
  if (auto issue = auditionProblem(c, edit_.line.track); !issue.empty()) c.flash = issue + " after Esc";
}
void StepTextPanel::commit(Context& c) {
  rebuild();
  if (!result_) {
    c.flash = error_.empty() ? "Press Tab to enter a line" : error_;
    return;
  }
  if (result_->notes == song_->patterns[id_].notes) {
    c.flash = "No change · Tab edits the line · Esc closes";
    return;
  }
  auto nextSong = *song_;
  nextSong.patterns[id_].notes = result_->notes;
  c.session.stopSongPreview();
  if (change(c, std::move(nextSong), "Step text · " + scopeKey(edit_.line.track))) {
    c.flash = "Wrote " + std::to_string(result_->written.size()) + " events · Ctrl+Z restores";
    c.track = edit_.line.track;
    c.cursor.row = from_;
    close(c);
  }
}

bool StepTextPanel::type(Context& c, const Event& e) {
  return editLine(c, e, edit_.line.text, edit_.caret, kMaxStepText, "Line too long · maximum 1 MiB",
                  [&] { checkpoint(c); });
}

bool StepTextPanel::handle(Context& c, const Event& e) {
  auto key = [&](char ch) { return e == Event::Character(ch); };
  if (key('?') || (!editing_ && key('p'))) return false;
  if (c.session.songVersion() != song_) {
    close(c);
    c.flash = "Song changed · reopen Step text";
    return true;
  }
  try {
    if (e == Event::Escape)
      close(c);
    else if (e == Event::CtrlZ || e == Event::CtrlY) {
      auto& src = e == Event::CtrlZ ? undo_ : redo_;
      auto& dst = e == Event::CtrlZ ? redo_ : undo_;
      if (src.empty())
        c.flash = "No more step edits";
      else {
        dst.push_back(std::move(edit_));
        edit_ = std::move(src.back());
        src.pop_back();
        changed(c);
      }
    } else if (e == Event::CtrlR)
      load(c, false);
    else if (e == Event::CtrlL)
      load(c, true);
    else if (e == Event::Tab || e == Event::TabReverse || (editing_ && e == Event::Return)) {
      editing_ = !editing_;
      rebuild();
    } else if (e == Event::F6) {
      editing_ = false;
      preview(c, false);
    } else if (editing_)
      return type(c, e);
    else if (e == Event::Return)
      commit(c);
    else if (key(' ') || key('o'))
      preview(c, key('o'));
    else if (key('e'))
      editing_ = true;
    else if (key('i'))
      load(c, false);
    else if (key('h'))
      load(c, true);
    else if (key('1') || key('2') || key('3') || key('4') || key('m')) {
      int mode = key('m') ? (static_cast<int>(edit_.line.mode) + 1) % 4 : e.character()[0] - '1';
      if (static_cast<int>(edit_.line.mode) != mode) {
        checkpoint(c);
        edit_.line.mode = static_cast<StepMode>(mode);
      }
    } else if (e == Event::ArrowUp || e == Event::ArrowDown)
      field_ = (field_ + Count + (e == Event::ArrowUp ? -1 : 1)) % Count;
    else if (key('/') || (e.is_character() && e.character().size() == 1 &&
                          shortcuts.find(e.character()[0]) != std::string_view::npos))
      exact(c, key('/') ? field_ : static_cast<int>(shortcuts.find(e.character()[0])));
    else if (auto move = nudgeOf(e); move.direction) {
      double step = field_ == Gate ? .1 : field_ == Delay ? .01 : 1.;
      if (move.coarse) step *= field_ == Hit ? 12 : 10;
      adjust(c, field_, limits(field_).value + step * move.direction);
    } else if (key('[') || key(']') || e == Event::PageUp || e == Event::PageDown || e == Event::Home ||
               e == Event::End) {
      if (result_) {
        const int end = std::max(0, static_cast<int>(result_->written.size()) - 1);
        const int step = e == Event::PageDown || e == Event::PageUp ? 8 : 1;
        focus_ = e == Event::Home  ? 0
                 : e == Event::End ? end
                                   : std::clamp(focus_ + (key('[') || e == Event::PageUp ? -step : step), 0, end);
      }
    } else
      c.flash = "Tab types · Space listens · Enter writes · Esc closes";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}

Hints StepTextPanel::hints() const {
  if (editing_)
    return {{"⏎", "Review"},
            {"^R", "Read strip"},
            {"^L", "Read key"},
            {"^U", "Clear"},
            {"F6", "Listen"},
            {"Esc", "Cancel"},
            {"Tab", "Settings"},
            {"^Z ^Y", "Undo / redo local edits"},
            {"↑ ↓", "Previous / next token"},
            {"^W", "Erase token"},
            {"Home End", "Line edges"}};
  return {{"Spc", "Listen"},
          {"o", "Original"},
          {"Tab", "Type"},
          {"⏎", "Write"},
          {"Esc", "Cancel"},
          {"1–4", "Empty / overlay / replace / hit key"},
          {"↑ ↓", "Option"},
          {"← →", "Adjust"},
          {"/", "Set"},
          {"x", "Hit pitch"},
          {"s", "Rows per step"},
          {"r", "Repetitions"},
          {"v", "Velocity"},
          {"g", "Gate · 0 uses 90% of stride"},
          {"b", "Chance"},
          {"j", "Ratchet"},
          {"d", "Delay"},
          {"[ ]", "Scroll notes"},
          {"i h", "Read strip / hit key"},
          {"^Z ^Y", "Undo / redo local edits"}};
}

Element StepTextPanel::input(Context& c) {
  return linePane(c, edit_.line.text, edit_.caret, editing_, editing_ ? "Type steps" : "Line · Tab to edit",
                  " Type steps or Ctrl+R to load this strip");
}

Element StepTextPanel::notes(Context& c, int width) {
  const auto dim = palette::dim;
  auto label = [&](std::string s, Color ink) { return text(" " + fit(s, width - 1)) | color(ink); };
  if (!result_) {
    Elements lines = {label("One cell per word", palette::accent),
                      label("C3 or 60    + stack", palette::text),
                      label(". rest   - tie   ! cut", palette::text),
                      label("x hit   X accent   *N repeat", palette::text),
                      label("[Dbmaj9(#11)/Ab]  chord", palette::lilac),
                      label("@0 first draft chord", palette::lilac),
                      label("@0.low  @0.high  @0.2", palette::lilac),
                      label(":v velocity   :g gate", palette::value),
                      label(":d delay  :p chance  :r ratchet", palette::value)};
    if (c.height >= 25) lines.push_back(label("Use | to group steps", dim));
    return vbox(lines);
  }
  const auto& notes = result_->written;
  if (notes.empty())
    return label("Rests only · " + std::to_string(result_->removed) + " existing events in range", palette::accent);
  const bool full = width >= 41;
  const int count = static_cast<int>(notes.size());
  const int height = std::max(1, c.height - 13);
  const int start = std::clamp(focus_ - height / 2, 0, std::max(0, count - height));
  const auto& tr = c.module.transport();
  const int playing = tr.preview.load() && tr.playing.load() ? tr.global.load() - origin_ : -1;
  Elements lines = {label(full ? "ROW   KEY   VEL  GATE   DELAY   %   RAT" : "ROW   KEY   VEL   GATE", dim)};
  for (int i = start; i < std::min(count, start + height); ++i) {
    const auto& n = notes[i];
    const bool head = playing == n.row;
    auto field = [](std::string s, int cells, Color ink) {
      return text(fit(s, cells - 1)) | size(WIDTH, EQUAL, cells) | color(ink);
    };
    Elements row = {text(head ? "▶" : " ") | color(palette::green),
                    field(padded(n.row, 3), 6, n.row % song_->rowsPerBeat ? dim : palette::text),
                    field(n.note < 0 ? "OFF" : noteName(n.note), 6, n.note < 0 ? palette::record : palette::green),
                    field(std::to_string(n.velocity), 5, palette::accent),
                    field(decimal(n.gate, 3), 7, palette::value)};
    if (full) {
      row.push_back(field(decimal(n.delay, 3), 8, dim));
      row.push_back(field(std::to_string(n.chance), 4, palette::lilac));
      row.push_back(field(std::to_string(n.ratchet), 4, dim));
    }
    if (width >= 56) row.push_back(valueBar(static_cast<float>(n.velocity) / 127.f, width - 43, palette::accent));
    auto line = hbox(row);
    if (i == focus_) line = line | bgcolor(palette::raised);
    lines.push_back(c.item(line, [this, i](Context&) { focus_ = i; }, {}, std::nullopt));
  }
  lines.push_back(filler());
  lines.push_back(label(std::to_string(focus_ + 1) + " / " + std::to_string(count) + "   ·   [ ] scroll", dim));
  return vbox(lines);
}

Element StepTextPanel::render(Context& c) {
  if (!editing_ || edit_.line.text.size() < 4096) rebuild();
  const auto& line = edit_.line;
  const int mode = static_cast<int>(line.mode);
  int left = c.width >= 80 ? 30 : 24;
  int width = std::max(12, c.width - left - 4);
  auto review = [this](Context&) { editing_ = false; };
  Elements choices;
  for (int i = 0; i < 4; ++i) {
    auto label = std::to_string(i + 1) + " " + modes[i];
    choices.push_back(c.button(badge(label, i >= 2 ? palette::accent : palette::value, mode == i),
                               Event::Character(static_cast<char>('1' + i)), review));
    choices.push_back(text(" "));
  }
  if (c.width >= 76) {
    choices.push_back(filler());
    choices.push_back(c.button(badge("Spc Listen", palette::green, false), Event::Character(' '), review));
    choices.push_back(text(" "));
    choices.push_back(c.button(badge(editing_ ? "⏎ Review" : "⏎ Write", palette::accent), Event::Return));
  }
  std::string values[] = {noteName(line.hit) + " · " + std::to_string(line.hit),
                          std::to_string(line.stride) + (line.stride == 1 ? " row" : " rows"),
                          std::to_string(line.repeat),
                          std::to_string(line.velocity),
                          line.gate ? decimal(*line.gate, 3) : "Auto",
                          std::to_string(line.chance) + "%",
                          std::to_string(line.ratchet),
                          decimal(line.delay, 3)};
  Elements fields;
  for (int i = 0; i < Count; ++i) {
    const std::string name = std::string(1, shortcuts[i]) + " " + labels[i];
    auto row = paramRow(name, values[i], !editing_ && field_ == i, 11);
    if (field_ == i) row = row | focus;
    fields.push_back(c.value(
        row,
        [this, i](Context&) {
          editing_ = false;
          field_ = i;
        },
        Event::Character('/')));
  }
  fields.push_back(filler());
  if (c.height >= 23) {
    fields.push_back(c.button(text(" ^R Read strip") | color(palette::value), Event::CtrlR));
    fields.push_back(c.button(text(" ^L Read key") | color(palette::lilac), Event::CtrlL));
  }
  auto& tr = c.module.transport();
  bool playing = tr.playing.load() && tr.preview.load();
  std::string title = !result_ ? "Syntax" : playing ? (before_ ? "Original" : "Listening") : "Preview";
  std::string track = "T" + std::to_string(line.track + 1) + " · " + trackLabel(c, line.track);
  auto limits = padded(from_, 3) + " → " + padded(result_ ? result_->end : end_, 3);
  title += " · " + limits;
  Elements bottom = {text(" " + std::to_string(links_) + " use" + (links_ == 1 ? "" : "s")) |
                     color(links_ > 1 ? palette::accent : palette::dim)};
  if (result_) {
    bottom.push_back(text("  +" + std::to_string(result_->written.size()) + "  −" + std::to_string(result_->removed)) |
                     color(palette::value));
  }
  const auto status = dirty_ ? "Enter checks the whole line" : !error_.empty() ? error_ : advice[mode];
  const std::string summary =
      result_ ? "  " + std::to_string(result_->steps) + (result_->steps == 1 ? " step" : " steps") : "";
  return vbox(
      {studioBar(c, "STEP TEXT"), input(c), hbox(choices),
       hbox({pane(fit(track, left - 5), vbox(fields) | yframe | flex, !editing_) | size(WIDTH, EQUAL, left),
             pane(fit(title + summary, width - 2), notes(c, width), playing ? palette::green : palette::border) |
                 flex}) |
           flex,
       hbox({hbox(bottom), filler(),
             text(fit(status, c.width - (result_ ? 24 : 13)) + " ") |
                 color(!error_.empty() ? palette::record : palette::value)})});
}
}  // namespace ion::ui
