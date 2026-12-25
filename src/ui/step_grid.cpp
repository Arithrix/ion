#include "ui/step_grid.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "engine/drum/drum_engine.h"
#include "ui/note_fields.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
using namespace notes;
namespace {
int trigger(Context& c, int pad) {
  return static_cast<int>(
      std::lround(c.session.param(engineParamRef(c.track, DrumEngine::param(pad, DrumEngine::kNote)))));
}
bool validKey(int n) {
  return n >= 0 && n <= 127;
}
std::string noteLabel(int n) {
  return validKey(n) ? noteName(n) : "out";
}
int barSize(Context& c) {
  const auto& s = c.session.song();
  return s.rowsPerBeat * s.beatsPerBar;
}
}  // namespace

void StepGrid::open(Context& c, int index) {
  visible_ = true;
  track_ = -1;
  sync(c, index);
}

int StepGrid::close(Context& c) {
  if (!visible_) return -1;
  sync(c);
  visible_ = false;
  mark_.reset();
  drag_ = {};
  return attack(c);
}

int StepGrid::keyAt(Context& c, int source) const {
  const auto& events = pattern(c).notes;
  if (source >= 0 && source < static_cast<int>(events.size()) && events[source].note >= 0) return events[source].note;
  if (kit_) return trigger(c, c.pad[c.track]) - transpose_;
  int best = defaults_.note;
  int dist = kMaxRows + 1;
  for (const auto& n : events) {
    if (n.track != c.track || n.note < 0) continue;
    if (std::abs(n.row - c.cursor.row) < dist) {
      dist = std::abs(n.row - c.cursor.row);
      best = n.note;
    }
  }
  return best;
}

void StepGrid::sync(Context& c, int source) {
  const auto& p = pattern(c);
  if (generation_ != c.session.projectGeneration()) {
    generation_ = c.session.projectGeneration();
    clipboard_ = {};
    ghosts_ = -1;
    track_ = -1;
  }
  const auto& song = c.session.song();
  const auto offset = song.order[c.cursor.order].transpose;
  const bool drums = c.session.track(c.track).engine == EngineType::Drum;
  const bool changed = track_ != c.track || kit_ != drums;
  const bool switched = changed || order_ != c.cursor.order || offset != transpose_;
  if (switched) {
    track_ = c.track;
    order_ = c.cursor.order;
    transpose_ = offset;
    kit_ = drums;
    if (changed) {
      mode_ = drums ? GridLayout::Kit : GridLayout::Piano;
      tool_ = drums ? Tool::Paint : Tool::Draw;
      bars_.reset();
    }
    pitch_ = keyAt(c, source);
    voice_ = scroll_ = 0;
    mark_.reset();
    drag_ = {};
  }
  std::array<int, DrumEngine::kPads> pads{};
  if (drums)
    for (int i = 0; i < DrumEngine::kPads; ++i) pads[i] = trigger(c, i);
  axis_ = gridAxis(p, c.track, transpose_, song.harmony, mode_, pads, pitch_);
  pitch_ = axis_.lanes[current()].key;
  if (switched) scroll_ = std::max(0, current() - std::max(1, c.height - 14) / 2);
  if (mark_ && (mark_->row >= p.rows || axis_.index[mark_->key] < 0)) mark_.reset();
  const auto matches = cell(c);
  if (source >= 0) {
    auto found = std::find(matches.begin(), matches.end(), source);
    if (found != matches.end()) voice_ = static_cast<int>(found - matches.begin());
  }
  voice_ = matches.empty() ? 0 : voice_ % static_cast<int>(matches.size());
  const auto& hit = axis_.lanes[current()].pads;
  if (!hit.empty() && std::find(hit.begin(), hit.end(), c.pad[c.track]) == hit.end()) c.pad[c.track] = hit.front();
}

GridBox StepGrid::box(Context& c) const {
  const int lane = current();
  if (!mark_) return {c.track, c.cursor.row, c.cursor.row + 1, lane, lane, voice_};
  const int start = axis_.nearest(mark_->key);
  return {c.track, std::min(mark_->row, c.cursor.row), std::max(mark_->row, c.cursor.row) + 1, std::min(lane, start),
          std::max(lane, start)};
}
std::vector<int> StepGrid::cell(Context& c) const {
  auto lane = current();
  return gridIndices(pattern(c), axis_, {c.track, c.cursor.row, c.cursor.row + 1, lane, lane});
}
int StepGrid::attack(Context& c) const {
  auto ids = cell(c);
  return ids.empty() ? -1 : ids[static_cast<std::size_t>(voice_) % ids.size()];
}
void StepGrid::focusDelay(Context& c, double delay) {
  auto ids = cell(c);
  for (int i = 0; i < static_cast<int>(ids.size()); ++i)
    if (pattern(c).notes[ids[i]].delay == delay) voice_ = i;
}
void StepGrid::focus(Context& c, int row, int lane) {
  c.cursor.row = std::clamp(row, 0, pattern(c).rows - 1);
  lane = std::clamp(lane, 0, static_cast<int>(axis_.lanes.size()) - 1);
  const auto& line = axis_.lanes[lane];
  pitch_ = line.key;
  voice_ = 0;
  if (!line.pads.empty()) c.pad[c.track] = line.pads.front();
  if (c.module.transport().playing.load()) c.cursor.follow = false;
}
void StepGrid::preview(Context& c) {
  const int i = attack(c);
  listen_(c, pitch_, i < 0 ? defaults_.velocity : pattern(c).notes[i].velocity);
}
void StepGrid::toggle(Context& c) {
  if (attack(c) >= 0) {
    mark_.reset();
    remove(c);
    return;
  }
  if (!validKey(pitch_ + transpose_)) {
    c.flash = "Section transpose would silence this key";
    return;
  }
  auto next = c.session.song();
  auto n = defaults_;
  n.row = c.cursor.row;
  n.track = c.track;
  n.note = pitch_;
  pattern(c, next).notes.push_back(n);
  if (change(c, std::move(next), "Grid · note")) {
    mark_.reset();
    listen_(c, pitch_, n.velocity);
  }
}
void StepGrid::adjust(Context& c, double v, bool relative) {
  sync(c);
  const auto ids = gridIndices(pattern(c), axis_, box(c));
  auto edit = [&](Note& n) { setField(n, field_, v + (relative ? fieldValue(n, field_) : 0)); };
  if (ids.empty()) {
    if (mark_) {
      c.flash = "No attacks in selection";
      return;
    }
    edit(defaults_);
    c.flash = "Entry default · " + std::string(fields[field_]) + " " + decimal(fieldValue(defaults_, field_), 3);
    return;
  }
  auto next = c.session.song();
  auto& p = pattern(c, next);
  for (int i : ids) edit(p.notes[i]);
  const auto target = p.notes[ids.front()];
  if (change(c, std::move(next), "Grid · " + std::string(fields[field_])) && !mark_) {
    focusDelay(c, target.delay);
  }
}

void StepGrid::copy(Context& c, bool cut) {
  auto block = copyGrid(pattern(c), axis_, box(c));
  if (block.notes.empty()) {
    c.flash = "No attacks to copy";
    return;
  }
  clipboard_ = std::move(block);
  if (cut) remove(c);
  mark_.reset();
  c.flash = std::string(cut ? "Cut " : "Copied ") + std::to_string(clipboard_.notes.size()) +
            " attacks · V pastes at top left";
}
void StepGrid::paste(Context& c) {
  if (clipboard_.notes.empty()) {
    c.flash = "Select and copy grid notes with y first";
    return;
  }
  auto next = c.session.song();
  pasteGrid(pattern(c, next), axis_, clipboard_, c.track, c.cursor.row, current());
  if (change(c, std::move(next), "Grid · paste")) {
    mark_.reset();
    voice_ = 0;
  }
}
void StepGrid::remove(Context& c) {
  const auto area = box(c);
  if (gridIndices(pattern(c), axis_, area).empty()) {
    c.flash = "No attacks selected";
    return;
  }
  auto next = c.session.song();
  eraseGrid(pattern(c, next), axis_, area);
  if (change(c, std::move(next), "Grid · clear")) {
    mark_.reset();
    voice_ = 0;
  }
}
void StepGrid::move(Context& c, int rows, int lanes) {
  auto next = c.session.song();
  const auto area = box(c);
  const int start = attack(c);
  const double delay = start >= 0 ? pattern(c).notes[start].delay : 0;
  moveGrid(pattern(c, next), axis_, area, rows, lanes);
  if (!change(c, std::move(next), "Grid · move")) return;
  if (mark_) {
    mark_->row += rows;
    mark_->key = axis_.lanes[axis_.nearest(mark_->key) + lanes].key;
  }
  focus(c, c.cursor.row + rows, current() + lanes);
  if (!mark_) focusDelay(c, delay);
}

bool StepGrid::event(Context& c, const Event& e) {
  auto key = [&](char k) { return e == Event::Character(k); };
  try {
    sync(c);
    drag_ = {};
    if (e == Event::Escape && mark_)
      mark_.reset();
    else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::ArrowUp || e == Event::ArrowDown) {
      const int rows = e == Event::ArrowLeft ? -1 : e == Event::ArrowRight ? 1 : 0;
      const int lanes = e == Event::ArrowUp ? -1 : e == Event::ArrowDown ? 1 : 0;
      focus(c, c.cursor.row + rows, current() + lanes);
    } else if (e == kShiftLeft || e == kShiftRight || e == kShiftUp || e == kShiftDown)
      move(c, e == kShiftLeft ? -1 : e == kShiftRight ? 1 : 0, e == kShiftUp ? -1 : e == kShiftDown ? 1 : 0);
    else if (e == Event::Home || e == Event::End)
      focus(c, e == Event::Home ? 0 : pattern(c).rows - 1, current());
    else if (e == Event::PageUp || e == Event::PageDown)
      focus(c, c.cursor.row + (e == Event::PageUp ? -1 : 1) * geometry(c).columns, current());
    else if (key('z'))
      preview(c);
    else if (key('a')) {
      const auto ids = cell(c);
      if (!ids.empty()) voice_ = (voice_ + 1) % static_cast<int>(ids.size());
    } else if (key('b')) {
      if (mark_)
        mark_.reset();
      else {
        mark_ = Position{c.cursor.row, pitch_};
        c.cursor.follow = false;
      }
    } else if (key('y') || key('x') || e == Event::CtrlX)
      copy(c, !key('y'));
    else if (key('V') || e == Event::CtrlV)
      paste(c);
    else if (e == Event::Delete || e == Event::Backspace)
      remove(c);
    else if (e == Event::Return)
      toggle(c);
    else if (key('d')) {
      tool_ = static_cast<Tool>((static_cast<int>(tool_) + 1) % 4);
      if (tool_ != Tool::Move) mark_.reset();
      static const char* how[] = {
          "Draw · click a key, drag right for gate", "Paint · drag hits across rows or start on a hit to erase",
          "Move · drag the attack or marked block", "Mark · drag a box, then y copies or Shift + arrows moves"};
      c.flash = how[static_cast<int>(tool_)];
    } else if (key('h')) {
      mode_ = mode_ == GridLayout::Piano          ? GridLayout::Scale
              : mode_ == GridLayout::Scale        ? GridLayout::Used
              : mode_ == GridLayout::Used && kit_ ? GridLayout::Kit
                                                  : GridLayout::Piano;
      mark_.reset();
      sync(c);
      scroll_ = std::max(0, current() - std::max(1, c.height - 14) / 2);
    } else if (key('i')) {
      do {
        ++ghosts_;
        if (ghosts_ > c.session.trackCount()) ghosts_ = -1;
      } while (ghosts_ == c.track);
      c.flash = ghosts_ < 0 ? "Guide off"
                : ghosts_ == c.session.trackCount()
                    ? "Guide · all other strips"
                    : "Guide · " + trackLabel(c, ghosts_) + " on strip " + std::to_string(ghosts_ + 1);
    } else if (key('t')) {
      bars_ = !bars_.value_or(!kit_ || c.height >= 30);
    } else if (key('[') || key(']') || key('0')) {
      if (key('0'))
        zoom_ = 0;
      else {
        const auto cols = geometry(c).columns;
        int width = 4;
        while (width < cols && width < 128) width *= 2;
        zoom_ = key('[') ? std::min(128, width * (width <= cols ? 2 : 1)) : std::max(4, width / 2);
      }
    } else if (key('k')) {
      promptNumber(
          c, "Jump to sounding MIDI key", std::clamp(pitch_ + transpose_, 0, 127), 0, 127,
          [this](Context& ctx, double n) {
            sync(ctx);
            const int wanted = static_cast<int>(n) - transpose_;
            if (!validKey(wanted)) {
              ctx.flash = "Outside this section's transposed range";
              return;
            }
            if (axis_.index[wanted] < 0) {
              mode_ = GridLayout::Piano;
              mark_.reset();
              sync(ctx);
            }
            focus(ctx, ctx.cursor.row, axis_.index[wanted]);
            scroll_ = std::max(0, current() - std::max(1, ctx.height - 14) / 2);
          },
          true);
    } else if (e == Event::Tab || e == Event::TabReverse)
      field_ = 1 + (field_ + (e == Event::Tab ? 0 : 3)) % 5;
    else if (key('+') || key('=') || key('-')) {
      constexpr double steps[] = {1, 1, .1, .01, 1, 1};
      adjust(c, steps[field_] * (key('-') ? -1 : 1), true);
    } else if (key('/')) {
      int i = attack(c);
      const auto& n = i < 0 ? defaults_ : pattern(c).notes[i];
      promptNumber(
          c, fields[field_], fieldValue(n, field_), minimum[field_], maximum[field_],
          [this](Context& ctx, double v) { adjust(ctx, v, false); }, field_ != 2 && field_ != 3);
    } else if (key('g')) {
      auto area = box(c);
      if (!mark_) {
        auto view = geometry(c);
        area.first = view.start;
        area.end = std::min(pattern(c).rows, view.start + view.columns);
      }
      const int base = c.session.song().startRow(c.cursor.order, c.cursor.repeat);
      c.session.play({base + area.first, LoopMode::Range, base + area.first, base + area.end});
    } else if (key('!') || e == Event::Insert) {
      c.flash = "G returns to Tracker to insert releases or whole rows";
    } else
      return false;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}

void StepGrid::begin(Context& c, Geometry view, int x, int y, bool bars) {
  sync(c);
  drag_ = {};
  drag_.group = c.session.newEditGroup();
  drag_.view = view;
  drag_.track = c.track;
  drag_.order = c.cursor.order;
  drag_.expected = drag_.original = c.session.songVersion();
  drag_.axis = axis_;
  drag_.tool = tool_;
  drag_.voice = voice_;
  drag_.box = box(c);
  c.cursor.follow = false;
  stroke(c, x, y, bars, true);
}

void StepGrid::stroke(Context& c, int x, int y, bool bars, bool press) {
  const auto& view = drag_.view;
  if (!drag_.group) return;
  if (c.session.songVersion() != drag_.expected || c.cursor.order != drag_.order || c.track != drag_.track) {
    drag_ = {};
    c.flash = "Grid changed · drag again";
    return;
  }
  const int col = x / view.size;
  const int row = view.start + col;
  const int lane = bars ? current() : view.top + y;
  if (col < 0 || col >= view.columns || row >= pattern(c).rows || lane < 0 ||
      lane >= static_cast<int>(drag_.axis.lanes.size()))
    return;
  if (press) {
    drag_.row = drag_.lastRow = row;
    drag_.lane = drag_.lastLane = lane;
  } else if (!bars && row == drag_.lastRow && lane == drag_.lastLane)
    return;
  try {
    if (bars)
      values(c, row, y, press);
    else if (drag_.tool == Tool::Draw)
      draw(c, row, lane, press);
    else if (drag_.tool == Tool::Paint)
      paint(c, row, lane, press);
    else if (drag_.tool == Tool::Move)
      shift(c, row, lane, press);
    else {
      if (press) mark_ = Position{row, drag_.axis.lanes[lane].key};
      focus(c, row, lane);
    }
    drag_.lastRow = row;
    drag_.lastLane = lane;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
    drag_ = {};
  }
}

bool StepGrid::commit(Context& c, Song s, const std::string& label) {
  if (!change(c, std::move(s), label)) {
    drag_.group = 0;
    return false;
  }
  c.session.commitEdit(drag_.group);
  drag_.expected = c.session.songVersion();
  return true;
}

void StepGrid::draw(Context& c, int row, int lane, bool press) {
  if (press) {
    mark_.reset();
    bool same = row == c.cursor.row && lane == current();
    focus(c, row, lane);
    if (same) voice_ = drag_.voice;
    if (attack(c) < 0) {
      if (!validKey(pitch_ + transpose_)) throw std::invalid_argument("Section transpose would silence this key");
      auto next = c.session.song();
      auto n = defaults_;
      n.track = c.track;
      n.note = pitch_;
      n.row = row;
      pattern(c, next).notes.push_back(n);
      if (!commit(c, std::move(next), "Grid · draw")) return;
    }
    preview(c);
    return;
  }
  // The attack stays put. Holding to the right draws its end at a grid line.
  auto idx = attack(c);
  if (idx < 0) return;
  auto next = c.session.song();
  auto& n = pattern(c, next).notes[idx];
  n.gate = std::max(.001, std::max(1, row - drag_.row + 1) - n.delay);
  commit(c, std::move(next), "Grid · gate");
}

void StepGrid::paint(Context& c, int row, int lane, bool press) {
  if (press) {
    mark_.reset();
    drag_.erase = !gridIndices(pattern(c), drag_.axis, {c.track, row, row + 1, lane, lane}).empty();
  }
  auto next = c.session.song();
  auto& events = pattern(c, next).notes;
  const auto& lanes = drag_.axis.lanes;
  const int start = drag_.lastRow;
  const int top = drag_.lastLane;
  const int length = std::max(std::abs(row - start), std::abs(lane - top));
  std::vector<Note> added;
  for (int i = press ? 0 : 1; i <= length; ++i) {
    const double amount = static_cast<double>(i) / std::max(1, length);
    const int at = start + static_cast<int>(std::round((row - start) * amount));
    const int key = lanes[top + static_cast<int>(std::round((lane - top) * amount))].key;
    auto here = [&](const Note& n) { return n.track == c.track && n.row == at && n.note == key; };
    if (drag_.erase) {
      const auto hits = std::count_if(events.begin(), events.end(), here);
      if (hits > 1) throw std::invalid_argument("Multiple delayed hits · select a voice with a then Delete");
      std::erase_if(events, here);
    } else if (std::none_of(events.begin(), events.end(), here)) {
      if (!validKey(key + transpose_)) throw std::invalid_argument("Section transpose would silence this key");
      auto note = defaults_;
      note.track = c.track;
      note.row = at;
      note.note = key;
      added.push_back(note);
    }
  }
  events.insert(events.end(), added.begin(), added.end());
  if (commit(c, std::move(next), drag_.erase ? "Grid · erase" : "Grid · paint")) {
    c.cursor.row = row;
    pitch_ = lanes[lane].key;
    voice_ = 0;
    if (!added.empty() && (press || drag_.lastLane != lane)) listen_(c, pitch_, defaults_.velocity);
  }
}

void StepGrid::shift(Context& c, int row, int lane, bool press) {
  if (press) {
    const auto& a = drag_.box;
    bool keep = mark_ && row >= a.first && row < a.end && lane >= a.top && lane <= a.bottom;
    if (!keep) {
      bool same = row == c.cursor.row && lane == current();
      mark_.reset();
      focus(c, row, lane);
      if (same) voice_ = drag_.voice;
      drag_.box = box(c);
    }
    if (gridIndices(pattern(c), axis_, drag_.box).empty())
      throw std::invalid_argument("Drag an attack or a marked block");
    return;
  }
  const auto& source = drag_.box;
  const auto& axis = drag_.axis;
  const int dy = lane - drag_.lane, dx = row - drag_.row;
  auto next = *drag_.original;
  // Always compute a move against the initial placement, including after
  // crossing an occupied cell. Never erase the intended destination.
  try {
    moveGrid(pattern(c, next), axis, source, dx, dy);
  } catch (const std::invalid_argument& ex) {
    c.flash = ex.what();
    return;
  }
  if (!commit(c, std::move(next), "Grid · move")) return;
  if (source.voice < 0) mark_ = Position{source.first + dx, axis.lanes[source.top + dy].key};
  c.cursor.row = source.end - 1 + dx;
  pitch_ = axis.lanes[source.bottom + dy].key;
  voice_ = 0;
}

double StepGrid::ceiling(Context& c) const {
  return field_ == 2 ? static_cast<double>(c.session.song().rowsPerBeat) : maximum[field_];
}
void StepGrid::values(Context& c, int row, int y, bool press) {
  const int height = drag_.view.bars;
  const double pos = height <= 1 ? 1. : 1. - y / static_cast<double>(height - 1);
  const double value = std::lerp(minimum[field_], ceiling(c), pos);
  const int start = press ? row : drag_.lastRow;
  auto next = c.session.song();
  auto& p = pattern(c, next);
  int changed = 0;
  for (int r = std::min(start, row); r <= std::max(start, row); ++r) {
    const auto ids = gridIndices(p, drag_.axis, {c.track, r, r + 1, drag_.lane, drag_.lane, drag_.voice});
    if (ids.empty()) continue;
    const double amount = start == row ? 1. : (r - start) / static_cast<double>(row - start);
    setField(p.notes[ids.front()], field_, std::lerp(drag_.value, value, amount));
    ++changed;
  }
  drag_.value = value;
  if (!changed && press) c.flash = "Draw on the bars below existing attacks";
  if (!changed || commit(c, std::move(next), "Grid · " + std::string(fields[field_]))) {
    c.cursor.row = row;
    mark_.reset();
  }
}

Hints StepGrid::hints() const {
  return {{"G", "Tracker"}, {"⏎", "Hit"},      {"d", "Tool"},   {"h", "Lanes"}, {"t", "Bars"},
          {"Tab", "Field"}, {"z", "Hear"},     {"Spc", "Play"}, {"b", "Box"},   {"g", "Loop"},
          {"F9", "MIDI"},   {"+ - /", "Edit"}, {"[ ]", "Zoom"}};
}

Hints StepGrid::guide() const {
  return {{"G", "Return to the tracker at this attack"},
          {"⏎", "Add a hit or remove this attack"},
          {"z", "Hear the key or drum pad"},
          {"d", "Mouse tool · Draw gate, Paint, Move or Mark"},
          {"h", "Piano, scale, used pitches or kit lanes"},
          {"i", "Guide notes from another strip"},
          {"t", "Show or hide the editable bars"},
          {"Tab", "Velocity, gate, delay, chance or roll"},
          {"+ -", "Adjust field for selection or empty-cell default"},
          {"/", "Type field value"},
          {"a", "Select next delayed hit of the same key"},
          {"b", "Mark a block from here · arrows extend"},
          {"Shift+arrows", "Move an attack or marked block"},
          {"y", "Copy to the grid clipboard"},
          {"x", "Cut grid selection"},
          {"V", "Paste at this corner · preserve other voices"},
          {"Del", "Clear selected attacks"},
          {"g", "Loop marked rows or this page"},
          {"[ ]", "Zoom out or in"},
          {"0", "Fit a bar to the grid"},
          {"PgUp PgDn", "Previous or next page"},
          {"k", "Jump to sounding key"},
          {"j", "Jump to row"},
          {"1 – 8", "Select strip"},
          {"< >", "Change section"},
          {"u", "Isolate this repeat"},
          {"F9", "Record MIDI on the tracker"},
          {"Q", "Quantize incoming MIDI"},
          {"J", "One strip or all MIDI channels"},
          {"Y", "Expression recording mode"},
          {"f", "Follow playback"},
          {"e", "Choose an instrument"},
          {"Esc", "Clear mark or return to Tracker"}};
}

StepGrid::Geometry StepGrid::geometry(Context& c) {
  int label = mode_ == GridLayout::Kit ? std::clamp(c.width / 5, 12, 27) : c.width >= 100 ? 12 : 8;
  const int available = std::max(4, c.width - label);
  int cols = std::max(1, std::min({zoom_ > 0 ? zoom_ : std::max(4, barSize(c)), available / 2, 128}));
  const int size = std::max(2, std::min(8, available / cols));
  if (available - size * cols <= 10) label += available - size * cols;
  const int start = c.cursor.row / cols * cols;
  int bars = bars_.value_or(!kit_ || c.height >= 30) && c.height >= 19 ? std::clamp((c.height - 10) / 4, 3, 7) : 0;
  const int height =
      std::max(1, std::min({64, c.height - 7 - (bars ? bars + 1 : 0), static_cast<int>(axis_.lanes.size())}));
  const int lane = current();
  scroll_ = std::clamp(scroll_, std::max(0, lane - height + 1), lane);
  scroll_ = std::min(scroll_, static_cast<int>(axis_.lanes.size()) - height);
  return {start, scroll_, cols, height, size, label, bars};
}

namespace {
struct GridCell {
  int first = -1, count = 0;
  int held = 0;
  bool ghost = false;
};
std::string copies(const char* glyph, int amount) {
  std::string result;
  for (int i = 0; i < amount; ++i) result += glyph;
  return result;
}
bool blackKey(int midi) {
  switch ((midi + 48) % 12) {
    case 1:
    case 3:
    case 6:
    case 8:
    case 10:
      return true;
    default:
      return false;
  }
}
std::string marker(const Note& n, int count, int size, bool kit, int held) {
  if (count > 1) return size > 2 ? "×" + std::to_string(count) : "×";
  if (!n.chance) return "⊘";
  if (n.ratchet > 1) return size > 2 ? "×" + std::to_string(n.ratchet) : "≡";
  if (n.chance < 100) return "◈";
  const int start = std::clamp(static_cast<int>(std::floor(n.delay * size)), 0, size - 1);
  const int tail = std::clamp(static_cast<int>(std::round((n.gate + n.delay) * size)), start + 1, size);
  auto lead = copies("━", std::min(held, start)) + copies(" ", std::max(0, start - held));
  if (n.delay > .005)
    lead += "▸";
  else
    lead += kit && n.velocity >= 105 ? "◆" : kit && n.velocity < 70 ? "•" : "●";
  return kit ? lead : lead + copies("━", tail - start - 1);
}

std::string chordLabel(const Harmony& h, std::vector<int> pitches) {
  std::sort(pitches.begin(), pitches.end());
  pitches.erase(std::unique(pitches.begin(), pitches.end()), pitches.end());
  if (pitches.size() < 2) return {};
  if (!h.smooth && pitches.size() <= 12 && pitches.back() - pitches.front() <= 36) {
    const auto shape = captureChord(h, pitches);
    if (shape.quality != "custom") return voiceChord(h, shape).name;
  }
  const auto matches = identifyChord(pitches);
  return matches.empty() ? std::string{} : matches.front().name;
}
}  // namespace

Element StepGrid::render(Context& c, bool armed) {
  sync(c);
  const auto view = geometry(c);
  const auto& p = pattern(c);
  const auto& song = c.session.song();
  const int beat = song.rowsPerBeat;
  const int bar = barSize(c);
  const bool drums = mode_ == GridLayout::Kit;
  const int selected = current();
  const auto selection = box(c);
  const int key = pitch_ + transpose_;
  const int width = view.columns * view.size;
  const auto& tr = c.module.transport();
  const int playing = tr.playing.load() && !tr.preview.load() && tr.order.load() == c.cursor.order ? tr.row.load() : -1;
  const auto ids = cell(c);
  const int idx = attack(c);
  const auto& currentNote = idx >= 0 ? p.notes[idx] : defaults_;
  const bool small = c.width < 76;
  auto button = [&](std::string label, char k, Color ink) {
    return c.button(text(std::move(label)) | color(ink), Event::Character(k));
  };
  static const char* tools[] = {"Draw", "Paint", "Move", "Mark"};
  static const char* modes[] = {"Piano", "Scale", "Used", "Kit"};
  Elements info = {button(" G ← ", 'G', palette::accent),
                   text(std::to_string(c.track + 1) + " " +
                        fit(trackLabel(c, c.track), small            ? 7
                                                    : c.width >= 100 ? 18
                                                                     : 11) +
                        " ") |
                       color(palette::text) | bold,
                   button(" h " + std::string(modes[static_cast<int>(mode_)]) + " ", 'h', palette::lilac),
                   button(" d " + std::string(tools[static_cast<int>(tool_)]) + " ", 'd', palette::accent),
                   button(" t Bars ", 't', view.bars ? palette::value : palette::dim),
                   button(" [ ", '[', palette::accent),
                   button(std::to_string(view.columns) + "r", '0', palette::text),
                   button(" ] ", ']', palette::accent)};
  if (c.width >= 78)
    info.push_back(button(" i " +
                              (ghosts_ < 0              ? std::string("Off")
                               : ghosts_ == c.session.trackCount() ? "All"
                                                        : "T" + std::to_string(ghosts_ + 1)) +
                              " ",
                          'i', ghosts_ < 0 ? palette::dim : palette::lilac));
  if (c.width >= 100) {
    info.push_back(
        button(c.cursor.follow ? " f Follow " : " f Free ", 'f', c.cursor.follow ? palette::green : palette::dim));
    info.push_back(button(" k " + noteLabel(key) + " ", 'k', palette::text));
  }
  info.push_back(filler());
  info.push_back(
      c.button(badge(armed ? "● MIDI" : "○ MIDI", armed ? palette::record : palette::dim, armed), Event::F9));

  std::vector<std::vector<GridCell>> cells(view.height, std::vector<GridCell>(view.columns));
  std::vector<bool> cuts(view.columns);
  std::vector<int> nextAttack(view.height, view.columns);
  int nextCut = view.columns;
  std::vector<int> sounding;
  // Traverse from the end to clip the displayed tails at subsequent
  // retriggers and strip releases. Probability remains visible on the hit.
  for (int i = static_cast<int>(p.notes.size()) - 1; i >= 0; --i) {
    const auto& n = p.notes[i];
    const bool guide = n.track != c.track && (ghosts_ == n.track || ghosts_ == c.session.trackCount());
    if (n.track != c.track && !guide) continue;
    int col = n.row - view.start;
    if (col >= view.columns) continue;
    if (n.note < 0) {
      if (col >= 0 && !guide) cuts[col] = true;
      if (!guide && n.chance > 0) nextCut = col;
      continue;
    }
    if (!guide && n.row == c.cursor.row && validKey(n.note + transpose_)) sounding.push_back(n.note + transpose_);
    int line = axis_.index[n.note] - view.top;
    if (line < 0 || line >= view.height) continue;
    if (col >= 0) {
      auto& dest = cells[line][col];
      if (guide)
        dest.ghost = true;
      else {
        if (dest.first != idx || idx < 0) dest.first = i;
        ++dest.count;
        if (idx == i) dest.first = i;
      }
    }
    if (!drums && !guide && n.chance > 0) {
      const double release = col + n.delay + n.gate;
      const int end = std::min({nextCut, nextAttack[line], static_cast<int>(std::ceil(release - 1e-8))});
      if (n.ratchet == 1)
        for (int j = std::max(col + 1, 0); j < end; ++j)
          cells[line][j].held = std::clamp(static_cast<int>(std::round((release - j) * view.size)), 0, view.size);
      nextAttack[line] = col;
    }
  }

  auto paper = [&](int r) {
    return r == playing    ? Color::RGB(0x24, 0x41, 0x36)
           : r >= p.rows   ? palette::bg
           : r % bar == 0  ? palette::borderSubtle
           : r % beat == 0 ? palette::raised
                           : palette::surface;
  };
  Elements ruler = {text(" Row " + padded(view.start, 3)) | color(palette::accent) | size(WIDTH, EQUAL, view.label)};
  for (int col = 0; col < view.columns; ++col) {
    const int r = col + view.start;
    std::string label;
    if (r < p.rows) {
      if (cuts[col])
        label = view.size >= 3 ? "OFF" : "!";
      else if (r == playing)
        label = "▶";
      else if (view.size >= 3 || r % beat == 0 || col == 0 || c.cursor.row == r)
        label = padded(r % 100, 2);
      if (view.size >= 4 && r >= 100 && label.size() == 2) label = padded(r, 3);
    }
    auto title = text(label) |
                 color(r == c.cursor.row ? palette::bg
                       : cuts[col]       ? palette::record
                       : r == playing    ? palette::green
                       : r % bar == 0    ? palette::accent
                       : r % beat == 0   ? palette::text
                                         : palette::dim) |
                 size(WIDTH, EQUAL, view.size) | bgcolor(r == c.cursor.row ? palette::accent : paper(r));
    if (r < p.rows) title = c.item(title, [this, r](Context& ctx) { focus(ctx, r, current()); }, {}, std::nullopt);
    ruler.push_back(title);
  }
  Elements labels, rows;
  for (int y = 0; y < view.height; ++y) {
    const int lane = view.top + y;
    const auto& line = axis_.lanes[lane];
    const int midi = line.key + transpose_;
    const bool here = lane == selected;
    std::string label = here ? "›" : " ";
    Color ink = line.inKey ? palette::text : palette::dim;
    if (drums) {
      if (!line.pads.empty()) {
        const int first = line.pads.front();
        label += padded(first + 1, 2) + (line.pads.size() > 1 ? "+" : " ");
        auto name = c.session.padName(c.track, first);
        if (name.empty()) {
          name = "—";
          ink = palette::faint;
        } else if (c.session.padStatus(c.track, first) == Session::PadStatus::Failed)
          ink = palette::record;
        label += noteLabel(midi) + " " + name;
      } else {
        label += " ? " + noteLabel(midi) + " unassigned";
        ink = palette::record;
      }
    } else {
      label += !validKey(midi) ? "!" : midi % 12 == song.harmony.key ? "◆" : line.inKey ? "·" : " ";
      label += " " + noteLabel(midi);
      if (view.label >= 12) label += "  " + padded(line.key, 3);
    }
    auto name = hbox({text(fit(label, view.label - 1)), filler(), text("│")}) | size(WIDTH, EQUAL, view.label) |
                color(here ? palette::bg : ink) |
                bgcolor(here                        ? palette::accent
                        : !drums && !blackKey(midi) ? palette::raised
                                                    : palette::bg);
    labels.push_back(c.item(
        name,
        [this, lane](Context& ctx) {
          focus(ctx, ctx.cursor.row, lane);
          preview(ctx);
        },
        {}, std::nullopt));
    Elements strip;
    for (int col = 0; col < view.columns; ++col) {
      const int r = col + view.start;
      const auto& at = cells[y][col];
      const bool cursor = here && r == c.cursor.row;
      const bool marked =
          mark_ && lane >= selection.top && lane <= selection.bottom && r >= selection.first && r < selection.end;
      const auto background = cursor               ? palette::accent
                              : marked             ? Color::RGB(0x43, 0x35, 0x57)
                              : r == playing       ? paper(r)
                              : here && r < p.rows ? Color::RGB(0x25, 0x31, 0x40)
                              : r == c.cursor.row  ? palette::borderSubtle
                                                   : paper(r);
      Color foreground = palette::border;
      std::string glyph;
      if (at.first >= 0) {
        const auto& n = p.notes[at.first];
        glyph = marker(n, at.count, view.size, drums, at.held);
        foreground = n.chance == 0                     ? palette::record
                     : n.ratchet > 1 || n.chance < 100 ? palette::lilac
                     : n.velocity > 105                ? palette::accent
                     : n.velocity > 64                 ? palette::value
                                                       : palette::dim;
      } else if (at.held) {
        glyph = copies("━", at.held);
        foreground = palette::value;
      } else if (at.ghost) {
        glyph = "○";
        foreground = palette::lilac;
      } else if (r < p.rows) {
        glyph = cursor ? "+" : r % bar == 0 ? "┊" : r % beat == 0 ? "∙" : "·";
        foreground = marked ? palette::lilac : r % beat == 0 ? palette::faint : palette::border;
      }
      strip.push_back(text(glyph) | size(WIDTH, EQUAL, view.size) | color(cursor ? palette::bg : foreground) |
                      bgcolor(background));
    }
    rows.push_back(hbox(strip));
  }
  auto surface = [&](Element content, bool bars) {
    Hit hit;
    hit.open.reset();
    hit.at = [this, view, bars](Context& ctx, int x, int y) { begin(ctx, view, x, y, bars); };
    hit.stroke = [this, bars](Context& ctx, int x, int y) { stroke(ctx, x, y, bars, false); };
    return c.hit(std::move(content) | size(WIDTH, EQUAL, width), std::move(hit));
  };
  Elements body = {studioBar(c, drums ? "DRUM GRID" : "PIANO ROLL"), hbox(info) | bgcolor(palette::surface),
                   hbox(ruler), hbox({vbox(labels), surface(vbox(rows), false)})};
  body.push_back(filler());
  if (view.bars) {
    std::string legend = " " + std::string(fields[field_]) + " · " + noteLabel(key) + "   ";
    if (mark_) {
      const auto count = gridIndices(p, axis_, selection).size();
      legend += std::to_string(count) + " selected · Shift+arrows move";
    } else if (sounding.size() >= 2 && !kit_) {
      const auto name = chordLabel(song.harmony, std::move(sounding));
      if (!name.empty()) legend += name + "   ";
    }
    if (axis_.hiddenPads > 0)
      legend += std::to_string(axis_.hiddenPads) + " pads outside transpose range";
    else if (transpose_ != 0)
      legend += "Stored " + noteLabel(pitch_) + " → " + noteLabel(key);
    else if (ids.size() > 1)
      legend += "a Hit " + std::to_string(voice_ + 1) + "/" + std::to_string(ids.size());
    else if (kit_ && !axis_.lanes[selected].pads.empty()) {
      legend += "Pad";
      for (int pad : axis_.lanes[selected].pads) legend += " " + std::to_string(pad + 1);
    }
    body.push_back(
        hbox({text(fit(legend, std::max(10, c.width - 25))) | color(palette::lilac),
              separator() | flex | color(palette::border), text(" Drag to edit · Tab field ") | color(palette::dim)}));
    Elements levels, verticals;
    const double max = ceiling(c);
    for (int y = 0; y < view.bars; ++y) {
      std::string label = y == 0 ? " " + decimal(max, 3) : y == view.bars - 1 ? " " + decimal(minimum[field_], 3) : "";
      levels.push_back(text(label) | color(palette::dim) | size(WIDTH, EQUAL, view.label));
      Elements bars;
      for (int col = 0; col < view.columns; ++col) {
        auto& at = cells[selected - view.top][col];
        int r = col + view.start;
        std::string level;
        if (at.first >= 0) {
          const double value = fieldValue(p.notes[at.first], field_);
          const double amount = std::clamp((value - minimum[field_]) / (max - minimum[field_]), 0., 1.);
          const double v = amount * view.bars - (view.bars - 1 - y);
          if (value > max && y == 0)
            level = "↑";
          else if (v > 0 || y == view.bars - 1)
            level = copies(v >= .8 ? "█" : v >= .45 ? "▅" : v >= .2 ? "▃" : "▁", std::max(1, view.size - 1));
        }
        bars.push_back(text(level) | size(WIDTH, EQUAL, view.size) |
                       color(r == c.cursor.row ? palette::accent : palette::value) | bgcolor(paper(r)));
      }
      verticals.push_back(hbox(bars));
    }
    body.push_back(hbox({vbox(levels), surface(vbox(verticals), true)}));
  }
  Elements details = {text(" " + noteLabel(key) + " ") | color(palette::value) | bold};
  if (c.width >= 78) details.push_back(text(idx >= 0 ? "Hit   " : "Entry ") | color(palette::dim));
  for (int i = 1; i <= 5; ++i) {
    auto label = std::string(fields[i]) + " " + decimal(fieldValue(currentNote, i), 3);
    details.push_back(c.item(
        badge(label, i == field_ ? palette::accent : palette::value, i == field_), [this, i](Context&) { field_ = i; },
        {}, Event::Character('/')));
  }
  details.push_back(filler());
  int uses = 0;
  for (const auto& entry : song.order)
    if (entry.pattern == p.id) uses += entry.repeat;
  if (uses > 1)
    details.push_back(button(" " + std::to_string(uses) + " uses · u isolate ", 'u', palette::accent));
  else if (c.width >= 94)
    details.push_back(text(" / Enter value  + − Adjust ") | color(palette::dim));
  body.push_back(hbox(details) | bgcolor(palette::surface));
  return vbox(body);
}

}  // namespace ion::ui
