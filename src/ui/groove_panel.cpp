#include "ui/groove_panel.h"

#include <algorithm>
#include <cmath>

#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr const char* modes[]{"Grid", "Tight", "Swing", "Late", "Push", "Loose", "Learn"};
constexpr const char* labels[]{"Steps/beat",  "Quantize",   "Swing", "Move",   "Jitter", "Vel ±",     "Seed",
                               "Chord reach", "From track", "Cycle", "Accent", "Length", "First row", "End row"};
constexpr char keys[] = "dqsmjvngtcalfe";
constexpr const char* tips[]{"Grid steps per beat · 3 gives triplets, 4 gives sixteenths",
                             "Pull toward the grid or learned timing · 0% keeps your placement",
                             "Delay every other step · song swing still applies on top",
                             "Move earlier or later by a percentage of one step",
                             "Vary the timing by up to this percentage of a step",
                             "Vary velocity by up to this many units per attack",
                             "Each seed gives a repeatable performance · r for the next one",
                             "Move notes this close together as one chord · 0% for exact stacks",
                             "Learn from this strip · [ ] changes source pattern",
                             "Repeat this many steps · one bar by default",
                             "Borrow the source dynamics · preserve differences inside chords",
                             "Borrow note lengths · retain the spread of the key releases",
                             "Start learning here · line this up with the start of the target",
                             "Stop learning before this row in the source pattern"};
Event key(char k) {
  return Event::Character(k);
}
double at(const Note& n) {
  return n.row + n.delay;
}
std::string signedValue(double n, int precision) {
  auto v = decimal(n, precision);
  if (v == "-0") return "0";
  return n > 0 && v != "0" ? "+" + v : v;
}
bool hasAttacks(const Pattern& p, int track) {
  return std::any_of(p.notes.begin(), p.notes.end(), [&](const Note& n) { return n.track == track && n.note >= 0; });
}
}  // namespace

void GroovePanel::open(Context& c, GrooveRange range, int pitch) {
  const auto& p = pattern(c);
  if (std::none_of(p.notes.begin(), p.notes.end(), [&](const Note& n) {
        return n.note >= 0 && n.row >= range.from && n.row < range.end && n.track >= range.track &&
               n.track <= range.lastTrack;
      })) {
    c.flash = "Record or enter some notes on this strip first";
    return;
  }
  pattern_ = c.cursor.patternIndex(c.session);
  song_ = c.session.songVersion();
  origin_ = song_->startRow(c.cursor.order, c.cursor.repeat);
  timing_ = compileTiming(*song_);
  range_ = std::move(range);
  key_ = pitch;
  edit_ = {};
  edit_.spec.strength = 60;
  edit_.spec.divisions = song_->rowsPerBeat;
  edit_.cycle = song_->beatsPerBar * song_->rowsPerBeat;
  edit_.source = pattern_;
  edit_.end = p.rows;
  edit_.track = c.track;
  for (int i = 1; i <= c.session.trackCount(); ++i) {
    const int candidate = (c.track + i) % c.session.trackCount();
    if (hasAttacks(p, candidate)) {
      edit_.track = candidate;
      break;
    }
  }
  start_ = edit_;
  field_ = Strength;
  focus_ = 0;
  undo_.clear();
  redo_.clear();
  rebuild();
  if (next_) {
    const auto& hits = next_->preview;
    auto match = std::find_if(hits.begin(), hits.end(), [&](const GrooveChange& move) {
      const auto& n = move.before;
      return n.row == c.cursor.row && n.track == c.track && n.note == key_;
    });
    if (match != hits.end()) focus_ = static_cast<int>(match - hits.begin());
    if (key_ < 0) key_ = hits.front().before.note;
  }
}
void GroovePanel::close(Context& c) {
  if (active()) c.session.stopSongPreview();
  song_.reset();
  timing_.reset();
  next_.reset();
  before_ = false;
}
int GroovePanel::fields() const {
  return edit_.mode == Learn ? Count : Source;
}
void GroovePanel::rebuild() {
  field_ = std::min(field_, fields() - 1);
  before_ = false;
  next_.reset();
  error_.clear();
  try {
    Groove spec = edit_.spec;
    if (edit_.mode == Learn) {
      auto src = GrooveRange{edit_.track, edit_.track, edit_.first, edit_.end, {}};
      spec.steps =
          learnGroove(song_->patterns[edit_.source], src, song_->rowsPerBeat, spec.divisions, edit_.cycle, spec.group);
    }
    auto target = range_;
    if (edit_.oneKey) target.pitches = {key_};
    next_ = applyGroove(song_->patterns[pattern_], target, song_->rowsPerBeat, spec);
    focus_ = std::min(focus_, static_cast<int>(next_->preview.size()) - 1);
  } catch (const std::exception& ex) {
    error_ = ex.what();
  }
}
void GroovePanel::update(Context& c, Settings settings) {
  if (!active() || edit_ == settings) return;
  if (undo_.size() >= 96) undo_.erase(undo_.begin());
  undo_.push_back(edit_);
  redo_.clear();
  edit_ = std::move(settings);
  c.session.stopSongPreview();
  rebuild();
}
void GroovePanel::preset(Context& c, Mode mode) {
  auto next = edit_;
  next.mode = mode;
  auto& g = next.spec;
  g.strength = 0;
  g.swing = g.offset = g.jitter = g.accent = g.length = 0;
  g.dynamics = 0;
  field_ = Strength;
  switch (mode) {
    case Grid:
      g.strength = 100;
      break;
    case Tight:
      g.strength = 60;
      break;
    case Shuffle:
      g.strength = 85;
      g.swing = 30;
      field_ = Swing;
      break;
    case Late:
      g.offset = 8;
      field_ = Offset;
      break;
    case Push:
      g.offset = -8;
      field_ = Offset;
      break;
    case Loose:
      g.jitter = 7;
      g.dynamics = 6;
      field_ = Jitter;
      break;
    case Learn:
      g.strength = 100;
      g.accent = 70;
      field_ = Source;
      break;
  }
  update(c, std::move(next));
}
GroovePanel::Limits GroovePanel::bounds(int field) const {
  const auto& g = edit_.spec;
  switch (field) {
    case Divisions:
      return {double(g.divisions), 1, 24, true};
    case Strength:
      return {g.strength, 0, 100, false};
    case Swing:
      return {g.swing, 0, 75, false};
    case Offset:
      return {g.offset, -100, 100, false};
    case Jitter:
      return {g.jitter, 0, 50, false};
    case Dynamics:
      return {double(g.dynamics), 0, 64, true};
    case Seed:
      return {double(g.seed), 0, 65535, true};
    case Group:
      return {g.group, 0, 50, false};
    case Source:
      return {double(edit_.track + 1), 1, double(song_ ? song_->trackCount() : kNewTracks), true};
    case Cycle:
      return {double(edit_.cycle), 1, kGrooveSteps, true};
    case Accent:
      return {g.accent, 0, 100, false};
    case Length:
      return {g.length, 0, 100, false};
    case First:
      return {double(edit_.first), 0, double(edit_.end - 1), true};
    default:
      return {double(edit_.end), double(edit_.first + 1), double(song_->patterns[edit_.source].rows), true};
  }
}
void GroovePanel::adjust(Context& c, int field, double v) {
  if (!active()) return;
  auto next = edit_;
  auto& g = next.spec;
  const auto lim = bounds(field);
  v = std::clamp(v, lim.lo, lim.hi);
  const int n = static_cast<int>(v);
  switch (field) {
    case Divisions:
      if (next.cycle == g.divisions * song_->beatsPerBar) next.cycle = n * song_->beatsPerBar;
      g.divisions = n;
      break;
    case Strength:
      g.strength = v;
      break;
    case Swing:
      g.swing = v;
      break;
    case Offset:
      g.offset = v;
      break;
    case Jitter:
      g.jitter = v;
      break;
    case Dynamics:
      g.dynamics = n;
      break;
    case Seed:
      g.seed = n;
      break;
    case Group:
      g.group = v;
      break;
    case Source:
      next.track = n - 1;
      break;
    case Cycle:
      next.cycle = n;
      break;
    case Accent:
      g.accent = v;
      break;
    case Length:
      g.length = v;
      break;
    case First:
      next.first = n;
      break;
    case End:
      next.end = n;
      break;
  }
  update(c, std::move(next));
}
void GroovePanel::promptValue(Context& c, int field) {
  if (field >= fields()) {
    c.flash = "7 Learn enables the source controls";
    return;
  }
  field_ = field;
  const auto lim = bounds(field);
  promptNumber(
      c, std::string(labels[field]) + (lim.discrete ? "" : " (%)"), lim.value, lim.lo, lim.hi,
      [this, field](Context& ctx, double value) { adjust(ctx, field, value); }, lim.discrete);
}
void GroovePanel::preview(Context& c, bool before) {
  if (c.session.take() || c.session.followsClock()) {
    c.flash = "Finish recording and turn off F10 before previewing";
    return;
  }
  if (!before && !next_) {
    c.flash = error_;
    return;
  }
  const int start = origin_ + range_.from;
  PlayRequest req{start, LoopMode::Range, start, origin_ + range_.end};
  if (before)
    c.session.previewSong(*song_, req);
  else {
    auto song = *song_;
    song.patterns[pattern_].notes = next_->notes;
    c.session.previewSong(song, req);
  }
  before_ = before;
  if (range_.track == range_.lastTrack) {
    if (auto issue = auditionProblem(c, range_.track); !issue.empty()) c.flash = issue + " after Esc";
  }
}

bool GroovePanel::handle(Context& c, const Event& e) {
  if (!active() || e == key('?') || e == key('p')) return false;
  if (c.session.songVersion() != song_) {
    close(c);
    c.flash = "Song changed · reopen Groove";
    return true;
  }
  auto is = [&](char ch) { return e == key(ch); };
  try {
    if (e == Event::Escape) {
      close(c);
      c.flash = "Kept the original timing";
    } else if (e == Event::Return) {
      if (!next_) {
        c.flash = error_;
        return true;
      }
      if (!next_->changed) {
        c.flash = "No notes would change · Esc closes";
        return true;
      }
      auto out = *song_;
      out.patterns[pattern_].notes = next_->notes;
      c.session.stopSongPreview();
      if (change(c, std::move(out), "Groove · " + std::string(modes[edit_.mode]))) {
        c.flash = "Adjusted " + std::to_string(next_->changed) + " notes · Ctrl+Z restores the take";
        close(c);
      }
    } else if (is(' ') || is('o'))
      preview(c, is('o'));
    else if (e == Event::CtrlZ || e == Event::CtrlY) {
      auto& src = e == Event::CtrlZ ? undo_ : redo_;
      auto& dst = e == Event::CtrlZ ? redo_ : undo_;
      if (src.empty()) {
        c.flash = "No more groove edits";
        return true;
      }
      dst.push_back(edit_);
      edit_ = src.back();
      src.pop_back();
      c.session.stopSongPreview();
      rebuild();
    } else if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::Tab || e == Event::TabReverse) {
      int d = e == Event::ArrowUp || e == Event::TabReverse ? -1 : 1;
      field_ = (field_ + fields() + d) % fields();
    } else if (e == Event::PageUp || e == Event::PageDown || is('<') || is('>') || e == Event::Home ||
               e == Event::End) {
      if (next_) {
        int d = is('<') || e == Event::PageUp ? -1 : 1;
        int step = is('<') || is('>') ? 1 : std::max(1, c.height - 12);
        int last = static_cast<int>(next_->preview.size()) - 1;
        focus_ = e == Event::Home ? 0 : e == Event::End ? last : std::clamp(focus_ + step * d, 0, last);
      }
    } else if (auto n = nudgeOf(e); n.direction || is('+') || is('=') || is('-')) {
      int d = n.direction ? n.direction : is('-') ? -1 : 1;
      adjust(c, field_, bounds(field_).value + d * (n.coarse ? 10 : 1));
    } else if (is('0')) {
      field_ = Strength;
      update(c, start_);
    } else if (is('r')) {
      adjust(c, Seed, (edit_.spec.seed + 1) % 65536);
    } else if (is('x')) {
      if (key_ < 0) {
        c.flash = "Choose a cell with a pitch before opening Groove";
        return true;
      }
      auto next = edit_;
      next.oneKey = !next.oneKey;
      update(c, std::move(next));
    } else if (is('[') || is(']')) {
      if (edit_.mode != Learn) preset(c, Learn);
      auto next = edit_;
      int count = static_cast<int>(song_->patterns.size());
      next.source = (next.source + count + (is(']') ? 1 : -1)) % count;
      next.first = 0;
      const auto& src = song_->patterns[next.source];
      next.end = src.rows;
      for (int i = 0; i < c.session.trackCount(); ++i) {
        int t = (next.track + i) % c.session.trackCount();
        if (hasAttacks(src, t)) {
          next.track = t;
          break;
        }
      }
      update(c, std::move(next));
      field_ = Source;
    } else {
      for (int i = 0; i <= Learn; ++i)
        if (is(static_cast<char>('1' + i))) {
          preset(c, static_cast<Mode>(i));
          return true;
        }
      for (int i = 0; i < Count; ++i)
        if (is(keys[i]) || (is('/') && field_ == i)) {
          promptValue(c, i);
          return true;
        }
      c.flash = "Enter applies Groove · Esc returns to the tracker";
    }
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}

Hints GroovePanel::hints() const {
  return {{"1–7", "Preset"},
          {"↑↓", "Field"},
          {"←→", "Adjust"},
          {"/", "Type"},
          {"Spc", "Hear"},
          {"o", "Original"},
          {"⏎", "Apply"},
          {"Esc", "Cancel"},
          {"F8", "Stop"},
          {"x", "Only the starting pitch or all keys"},
          {"< >", "Inspect previous / next attack"},
          {"PgUp PgDn", "Scroll attacks"},
          {"Home End", "First or last attack"},
          {"d", "Grid steps per beat"},
          {"q", "Quantize strength %"},
          {"s", "Swing %"},
          {"m", "Move %"},
          {"j", "Timing variation %"},
          {"v", "Velocity variation"},
          {"n", "Seed"},
          {"r", "Next seed"},
          {"g", "Chord grouping window %"},
          {"7", "Learn from another track"},
          {"[ ]", "Learn from another pattern"},
          {"t", "Source track"},
          {"f e", "First and end rows in source"},
          {"c", "Steps per cycle"},
          {"a", "Borrow velocity %"},
          {"l", "Borrow gate %"},
          {"0", "Reset"},
          {"^Z ^Y", "Undo or redo settings"}};
}

Element GroovePanel::changes(Context& c, int width, int height) {
  if (!next_)
    return vbox(
        {filler(), paragraph(error_) | color(palette::record) | center,
         text(edit_.mode == Learn ? "t source track · [ ] source pattern" : "d grid · q strength · Esc to cancel") |
             center | color(palette::dim),
         filler()});
  const auto& hits = next_->preview;
  const int count = static_cast<int>(hits.size());
  const int lines = std::max(1, height - 2);
  const int first = std::clamp(focus_ - lines / 2, 0, std::max(0, count - lines));
  bool wide = width >= 68;
  bool compact = width < 44;
  const int fixed = compact ? 24 : 30;
  int plot = std::max(5, width - fixed - (wide ? 10 : 0));
  if (plot % 2 == 0) --plot;
  auto cell = [](std::string s, int w, Color ink) {
    return (text(fit(s, w)) | align_right | color(ink)) | size(WIDTH, EQUAL, w);
  };
  auto header =
      hbox({cell("T Key ", 8, palette::dim), cell("Before", 8, palette::lilac), cell("After", 8, palette::value),
            (text(plot >= 13 ? "←  Grid  →" : "Grid") | center | color(palette::dim)) | size(WIDTH, EQUAL, plot),
            compact ? text("") : cell("ΔVel", 6, palette::dim), wide ? cell("Gate", 10, palette::dim) : text("")});
  Elements list{header};
  const double grid = double(song_->rowsPerBeat) / edit_.spec.divisions;
  const auto& transport = c.module.transport();
  int live = transport.playing.load() && transport.preview.load() ? transport.global.load() - origin_ : -1;
  for (int i = first; i < std::min(first + lines, count); ++i) {
    const auto& b = hits[i].before;
    const auto& n = hits[i].after;
    bool on = focus_ == i;
    bool playing = live == (before_ ? b.row : n.row);
    auto left =
        hbox({text(playing ? "▶"
                   : on    ? "›"
                           : " ") |
                  color(playing ? palette::green : palette::accent),
              text(std::to_string(n.track + 1) + " ") | color(palette::dim),
              text(fit(noteName(n.note), 5)) | color(on ? palette::accent : palette::text) | size(WIDTH, EQUAL, 5)});
    // Compare both attacks with the nearest original grid line. A marker
    // at either extreme also indicates that the move exceeded half a step.
    int center = plot / 2;
    const double anchor = std::round((at(b) - range_.from) / grid) * grid + range_.from;
    auto location = [&](double t) { return center + static_cast<int>(std::round((t - anchor) * (plot - 3) / grid)); };
    int from = std::clamp(location(at(b)), 1, plot - 2);
    int to = std::clamp(location(at(n)), 0, plot - 1);
    Elements bar;
    for (int x = 0; x < plot; ++x) {
      if (x == to)
        bar.push_back(text(x == 0 ? "◀" : x == plot - 1 ? "▶" : "●") | color(palette::value) | bold);
      else if (x == from)
        bar.push_back(text("○") | color(palette::lilac));
      else if (x > std::min(from, to) && x < std::max(from, to))
        bar.push_back(text("━") | color(palette::lilac));
      else
        bar.push_back(text(x == center  ? "┊"
                           : x % 3 == 1 ? "·"
                                        : " ") |
                      color(x == center ? palette::faint : palette::border));
    }
    int dv = n.velocity - b.velocity;
    auto line =
        hbox({left, cell(decimal(at(b), 3), 8, palette::lilac), cell(decimal(at(n), 3), 8, palette::value),
              hbox(std::move(bar)),
              compact ? text("") : cell(dv ? signedValue(dv, 0) : "·", 6, dv ? palette::accent : palette::dim),
              wide ? cell(decimal(n.gate, 3), 10, n.gate != b.gate ? palette::accent : palette::dim) : text("")});
    if (on) line = line | bgcolor(palette::raised) | bold;
    list.push_back(c.item(
        line,
        [this, i](Context&) {
          if (next_ && i < static_cast<int>(next_->preview.size())) focus_ = i;
        },
        {}, std::nullopt));
  }
  list.push_back(filler());
  const auto& hit = hits[focus_];
  const auto& b = hit.before;
  const auto& n = hit.after;
  int64_t diff = timing_->frameAt(origin_ + at(n)) - timing_->frameAt(origin_ + at(b));
  auto delta = signedValue(static_cast<double>(diff) * 1000. / kSampleRate, 2);
  std::string detail = std::to_string(focus_ + 1) + "/" + std::to_string(count) + "  " + delta + " ms  v " +
                       std::to_string(b.velocity) + "→" + std::to_string(n.velocity) + "  g " + decimal(b.gate, 2) +
                       "→" + decimal(n.gate, 2);
  list.push_back(text(" " + fit(detail, width - 1)) | color(palette::text));
  return vbox(std::move(list));
}

Element GroovePanel::render(Context& c) {
  const auto& target = song_->patterns[pattern_];
  const bool narrow = c.width < 76;
  const int side = std::clamp(c.width / 3, 22, 34);
  const int width = std::max(28, c.width - side - 2), height = std::max(4, c.height - 9);
  auto button = [&](char ch, std::string s, Color ink, bool on = false) {
    return c.button(badge(s, ink, on), key(ch));
  };
  const std::string tracks = std::to_string(range_.track + 1) +
                             (range_.lastTrack > range_.track ? "–" + std::to_string(range_.lastTrack + 1) : "");
  const std::string rows = std::to_string(range_.from) + "–" + std::to_string(range_.end - 1);
  auto count = 0;
  for (const auto& section : song_->order)
    if (section.pattern == target.id) count += section.repeat;
  auto title =
      hbox({badge("TIMING & GROOVE", palette::accent),
            text(" " + fit(target.id, std::max(5, c.width - 67)) + " · T" + tracks + " · rows " + rows) | bold,
            filler(), count > 1 ? text("×" + std::to_string(count) + " linked ") | color(palette::acid) : text(""),
            button('x', edit_.oneKey ? "x " + noteName(key_) : "x All keys", palette::lilac, edit_.oneKey)});
  Elements modesRow;
  for (int i = 0; i <= Learn; ++i) {
    char ch = static_cast<char>('1' + i);
    modesRow.push_back(
        button(ch, std::string(1, ch) + (narrow ? "" : " ") + modes[i], palette::accent, i == edit_.mode));
    if (c.width >= 91 && i < Learn) modesRow.push_back(filler());
  }
  Elements controls;
  int visible = std::max(1, height - (edit_.mode == Learn ? 1 : 0));
  int begin = std::clamp(field_ - visible / 2, 0, std::max(0, fields() - visible));
  for (int i = begin; i < std::min(fields(), begin + visible); ++i) {
    auto b = bounds(i);
    auto value = decimal(b.value, 2) + (b.discrete ? "" : "%");
    auto line = hbox({text(" " + std::string(1, keys[i]) + " ") | color(field_ == i ? palette::accent : palette::dim),
                      text(labels[i]), filler(), text(value + " ")}) |
                color(field_ == i ? palette::accent : palette::text);
    if (field_ == i) line = line | inverted | bold;
    controls.push_back(c.value(line, [this, i](Context&) { field_ = i; }, key(keys[i])));
  }
  controls.push_back(filler());
  if (edit_.mode == Learn) {
    auto& p = song_->patterns[edit_.source];
    controls.push_back(hbox({button('[', "[", palette::lilac), filler(),
                             text(fit(p.id + " " + p.name, side - 8)) | color(palette::lilac), filler(),
                             button(']', "]", palette::lilac)}));
  } else if (visible >= 11) {
    controls.push_back(text(" ○ Original") | color(palette::lilac));
    controls.push_back(text(" ● After") | color(palette::value));
    controls.push_back(button('7', "7 Learn from track", palette::accent));
  }
  auto chart = pane(fit("Attacks  < > · " + std::to_string(next_ ? next_->attacks : 0) + " groups", width - 2),
                    changes(c, width, height), palette::value) |
               flex;
  auto editor =
      pane(edit_.mode == Learn ? "Learn timing" : modes[edit_.mode], vbox(std::move(controls)), palette::accent) |
      size(WIDTH, EQUAL, side);
  const auto& transport = c.module.transport();
  bool playing = transport.playing.load() && transport.preview.load();
  std::string stats = next_ ? std::to_string(next_->changed) + " notes change" : "Review settings";
  if (next_ && next_->limited) stats += " · " + std::to_string(next_->limited) + " at edge";
  auto status = hbox({button(' ', playing && !before_ ? "Playing" : "Space Hear", palette::green, playing && !before_),
                      button('o', "o Original", palette::lilac, playing && before_), filler(),
                      text(stats + " ") | color(next_ && next_->limited ? palette::acid : palette::dim),
                      c.button(badge("↵ Apply", palette::accent, false), Event::Return)});
  return vbox({title, hbox(std::move(modesRow)), hbox({chart, editor}) | flex,
               text(" " + fit(tips[field_], c.width - 2)) | color(palette::dim), status});
}
}  // namespace ion::ui
