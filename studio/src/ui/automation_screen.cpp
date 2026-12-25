#include <algorithm>
#include <cmath>
#include <utility>

#include "studio/automation.h"
#include "studio/check.h"
#include "studio/controls.h"
#include "ui/control_picker.h"
#include "ui/curve_graph.h"
#include "ui/curve_tools.h"
#include "ui/motion_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
const char* curve(Shape s) {
  return s == Shape::Linear ? "linear" : s == Shape::Smooth ? "smooth" : "hold";
}
class Automation final : public Screen {
  ControlPicker picker_;
  CurveZoom zoom_;
  uint64_t strokeGroup_ = 0;
  double lastDrawn_ = 0;
  Shape pencil_ = Shape::Linear;
  CurveTools tools_;
  MotionPanel motion_;
  bool global_ = false, returning_ = true;
  AutomationWrite writer_;
  int divisions_ = 4;
  std::string key_;
  uint64_t generation_ = 0;
  double at_ = 0;
  Shape shape_ = Shape::Linear;
  std::vector<Lane>& lanes(Context& c, Song& s) const { return global_ ? s.lanes : pattern(c, s).lanes; }
  const std::vector<Lane>& lanes(Context& c) const { return global_ ? c.session.song().lanes : pattern(c).lanes; }
  const Lane* lane(Context& c) const {
    for (const auto& l : lanes(c))
      if (l.target == key_) return &l;
    return nullptr;
  }
  int length(Context& c) const { return global_ ? c.session.song().totalRows() : pattern(c).rows; }
  std::optional<ParamRef> target(Context& c) const { return findControl(c.session, key_); }
  void sync(Context& c) {
    if (generation_ != c.session.projectGeneration()) {
      generation_ = c.session.projectGeneration();
      key_.clear();
      zoom_ = {};
      tools_ = {};
      writer_ = {};
      global_ = false;
      picker_.close();
      motion_.close(c);
    }
    if (key_.empty() || returning_ || !c.cursor.automationKey.empty()) {
      returning_ = false;
      if (!c.cursor.automationKey.empty()) key_ = std::exchange(c.cursor.automationKey, {});
      if (key_.empty()) key_ = lanes(c).empty() ? scopeKey(c.track) + ".fader" : lanes(c).front().target;
      move(c, global_ ? c.cursor.global(c.session) : c.cursor.row);
    }
    at_ = std::clamp(at_, 0., static_cast<double>(length(c)));
    if (tools_.mark && *tools_.mark > length(c)) tools_.mark.reset();
  }
  const Point* point(Context& c) const {
    if (auto* l = lane(c)) {
      auto it = std::lower_bound(l->points.begin(), l->points.end(), at_,
                                 [](const Point& p, double row) { return p.row < row; });
      if (it != l->points.end() && it->row == at_) return &*it;
    }
    return nullptr;
  }
  CurveDisplay display(Context& c) const {
    CurveDisplay d;
    d.lane = lane(c);
    if (auto ref = target(c)) {
      d.info = c.session.paramInfo(*ref);
      d.base = c.session.param(*ref);
    }
    if (!global_) {
      d.origin = c.session.song().startRow(c.cursor.order, c.cursor.repeat);
      for (const auto& l : c.session.song().lanes)
        if (l.target == key_) {
          d.underlying = &l;
          break;
        }
    }
    return d;
  }
  float value(Context& c) const { return display(c).value(at_); }
  void add(Context& c, float v, Shape shape, uint64_t group = 0, bool replaceSegment = false) {
    const auto ref = target(c);
    if (!ref) {
      c.flash = "Target unavailable · choose another with n";
      return;
    }
    const auto* pi = c.session.paramInfo(*ref);
    if (pi->curve == Curve::Choice || pi->curve == Curve::Toggle) shape = Shape::Hold;
    Song s = c.session.song();
    auto& list = lanes(c, s);
    auto it = std::find_if(list.begin(), list.end(), [&](auto& l) { return l.target == key_; });
    if (it == list.end()) {
      list.push_back({key_, {}});
      it = list.end() - 1;
    }
    if (replaceSegment && lastDrawn_ != at_) {
      auto [first, last] = std::minmax(lastDrawn_, at_);
      std::erase_if(it->points, [&](const Point& p) { return p.row > first && p.row < last; });
    }
    putPoint(*it, {at_, clampValue(*pi, v), shape});
    if (change(c, std::move(s), "Automation · " + key_) && group) {
      c.session.commitEdit(group);
      lastDrawn_ = at_;
    }
  }
  void drain(Context& c, bool finish) {
    auto report = writer_.drain(c.session, c.module, shape_, divisions_, finish);
    if (report.row) move(c, *report.row);
    if (!report.warning.empty()) c.flash = report.warning;
  }
  void setRecord(Context& c, bool enabled) {
    if (!enabled) {
      c.flash = "Automation capture off";
      drain(c, true);
      return;
    }
    try {
      const auto ref = target(c);
      if (!ref) {
        c.flash = "Target unavailable · n chooses a control";
        return;
      }
      bool mapped = false, wheelTaken = false;
      for (const auto& e : c.session.ccMappings()) {
        if (e.mapping.target == *ref) mapped = true;
        if (ref->isExpression() && ref->index == kExpressionBase + kMidiWheel && e.mapping.cc == 1 &&
            (e.mapping.channel == kAnyChannel || e.mapping.channel == c.session.track(ref->scope).channel) &&
            e.mapping.target != *ref && c.session.paramInfo(e.mapping.target))
          wheelTaken = true;
      }
      if (wheelTaken && !mapped) {
        c.flash = "CC1 already controls another parameter · edit its mapping first";
        return;
      }
      if (!mapped && !ref->isExpression()) {
        c.flash = "No control mapped · l to learn a knob, then F9 to write";
        return;
      }
      if (auto* l = lane(c); l && !l->enabled) {
        c.flash = "Lane bypassed · b enables it";
        return;
      }
      writer_.arm(c.session, c.module, key_, global_ ? -1 : c.cursor.patternIndex(c.session));
      c.flash = std::string(ref->isExpression() ? "MIDI" : "CC") +
                (global_ ? " write across song · F9 to disarm" : " write into this pattern · includes linked repeats");
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  }
  void nextLane(Context& c, int d) {
    const auto& list = lanes(c);
    if (list.empty()) {
      c.flash = "No lanes yet · n chooses a target";
      return;
    }
    int i = 0;
    for (const auto& l : list) {
      if (l.target == key_) break;
      ++i;
    }
    int n = static_cast<int>(list.size());
    key_ = list[(i == n ? 0 : (i + d + n) % n)].target;
  }
  void move(Context& c, double row) {
    at_ = std::clamp(row, 0., static_cast<double>(length(c)));
    if (!global_)
      c.cursor.row = std::min(static_cast<int>(at_), pattern(c).rows - 1);
    else {
      const auto& s = c.session.song();
      int offset = std::min(static_cast<int>(at_), s.totalRows() - 1);
      for (int i = 0; i < static_cast<int>(s.order.size()); ++i) {
        const auto& item = s.order[i];
        int rows = s.patterns[s.index(item.pattern)].rows;
        if (offset < rows * item.repeat) {
          c.cursor.order = i;
          c.cursor.repeat = offset / rows;
          c.cursor.row = offset % rows;
          break;
        }
        offset -= rows * item.repeat;
      }
    }
    if (const auto* p = point(c)) shape_ = p->shape;
  }

 public:
  bool active() const override { return writer_.armed(); }
  void locate(Context& c, const Finding& issue) override {
    sync(c);
    const auto& at = issue.at;
    key_ = at.target;
    global_ = at.globalLane;
    zoom_ = {};
    tools_.mark.reset();
    move(c, global_ ? at.absolute : at.row);
  }
  void leave(Context& c) override {
    if (writer_.armed()) setRecord(c, false);
    picker_.close();
    motion_.close(c);
    tools_.mark.reset();
    returning_ = true;
  }
  bool reviewing() const override { return motion_.active(); }
  bool beforeGlobal(Context& c, const Event& e) override {
    if (!motion_.active()) return false;
    sync(c);
    return motion_.handle(c, e);
  }
  bool capturesText(Context&) override { return picker_.active(); }
  bool audition(Context& c) override { return studioSpace(c); }
  std::optional<ParamRef> focusedParam(Context& c) override {
    sync(c);
    return target(c);
  }
  void tick(Context& c) override {
    if (!writer_.armed()) return;
    sync(c);
    drain(c, false);
  }
  bool onEvent(Context& c, const Event& e) override {
    sync(c);
    if (motion_.active()) return motion_.handle(c, e);
    if (picker_.active()) {
      auto chosen = picker_.handle(c, e);
      if (!chosen.empty()) {
        key_ = std::move(chosen);
        if (auto ref = target(c); ref && ref->scope < kTrackCount) c.track = ref->scope;
        move(c, at_);
      }
      return true;
    }
    auto key = [&](char k) { return e == Event::Character(k); };
    if (key('d')) {
      if (writer_.armed()) setRecord(c, false);
      motion_.open(c, {global_ ? std::string{} : pattern(c).id, key_}, length(c), display(c), at_, tools_.mark);
      return true;
    }
    const bool retarget = e == Event::Tab || e == Event::TabReverse || key('f') || key('g') || key('<') || key('>') ||
                          key('n') || key('/') || key('Y');
    if (writer_.armed() && (retarget || key('b') || key('X') || key('z') || key('h') || key('t') || key('y') ||
                            key('V') || key('H') || key('u') || key('o') || e == Event::CtrlV || e == Event::CtrlX))
      setRecord(c, false);
    if (retarget || key('X') || e == Event::F9) tools_.mark.reset();
    auto ref = target(c);
    auto* pi = ref ? c.session.paramInfo(*ref) : nullptr;
    const auto* p = point(c);
    auto next = static_cast<Shape>((static_cast<int>(p ? p->shape : shape_) + 1) % 3);
    if (pi && (pi->curve == Curve::Toggle || pi->curve == Curve::Choice)) next = Shape::Hold;
    LaneAddress address{global_ ? std::string{} : pattern(c).id, key_};
    if (tools_.handle(c, e, address, at_, next, [this](Context& ctx, double at) { move(ctx, at); })) {
      if (key('c')) shape_ = next;
      return true;
    }
    if (e == Event::Tab || e == Event::TabReverse)
      nextLane(c, e == Event::Tab ? 1 : -1);
    else if (key('+') || key('=') || key('-') || key('0'))
      zoom_.change(at_, length(c), key('0') ? 0 : key('-') ? -1 : 1);
    else if (key('[') || key(']')) {
      const auto span = zoom_.view(at_, length(c)).span();
      move(c, at_ + (key('[') ? -1 : 1) * span * .5);
    } else if (key('n') || key('/')) {
      picker_.open(c, key_);
    } else if (key('Y')) {
      const int control = ref && ref->isExpression() && ref->scope == c.track
                              ? (ref->index - kExpressionBase + 1) % kExpressionCount
                              : 0;
      key_ = c.session.paramKey(expressionRef(c.track, control));
      c.flash = c.session.paramLabel(expressionRef(c.track, control)) + " · Y cycles · F9 records";
    } else if (key('f'))
      key_ = scopeKey(c.track) + ".fader";
    else if (key('g')) {
      const auto start = c.session.song().startRow(c.cursor.order, c.cursor.repeat);
      global_ = !global_;
      move(c, global_ ? at_ + start : at_ - start);
    } else if (key('<') || key('>')) {
      c.cursor.moveOrder(c.session, key('<') ? -1 : 1);
      move(c, global_ ? c.cursor.global(c.session) : c.cursor.row);
    } else if (key('j'))
      promptNumber(c, "Point row", at_, 0, length(c), [this](Context& ctx, double v) { move(ctx, v); });
    else if (e == Event::ArrowUp || e == Event::ArrowDown || e == kShiftUp || e == kShiftDown)
      move(c, at_ + ((e == Event::ArrowUp || e == kShiftUp) ? -1 : 1) *
                        ((e == kShiftUp || e == kShiftDown) ? 1. / divisions_ : 1.));
    else if (e == Event::Home)
      move(c, 0);
    else if (e == Event::End)
      move(c, length(c));
    else if (e == Event::PageUp || e == Event::PageDown) {
      auto* l = lane(c);
      if (!l) return true;
      double dest = e == Event::PageUp ? 0 : length(c);
      for (auto& a : l->points) {
        if (e == Event::PageUp && a.row < at_) dest = a.row;
        if (e == Event::PageDown && a.row > at_) {
          dest = a.row;
          break;
        }
      }
      move(c, dest);
    } else if (auto delta = nudgeOf(e); delta.direction && pi)
      add(c, stepValue(*pi, value(c), delta.direction, delta.coarse), p ? p->shape : shape_);
    else if (key('c')) {
      shape_ = next;
      if (p) add(c, p->value, shape_);
    } else if (e == Event::Return && pi) {
      promptNumber(
          c, key_ + " · raw value", value(c), pi->min, pi->max,
          [this](Context& ctx, double v) { add(ctx, static_cast<float>(v), point(ctx) ? point(ctx)->shape : shape_); },
          pi->curve == Curve::Toggle || pi->curve == Curve::Choice);
    } else if (key('a') || e == Event::Insert)
      add(c, value(c), shape_);
    else if (key('Q')) {
      if (writer_.armed()) drain(c, false);
      divisions_ = divisions_ == 8 ? 1 : divisions_ * 2;
      c.flash = "CC and drawing grid · " +
                (divisions_ == 1 ? std::string("one row") : "1/" + std::to_string(divisions_) + " row");
    } else if (e == Event::F9)
      setRecord(c, !writer_.armed());
    else if (e == Event::Delete || key('x') || key('b') || key('X')) {
      Song s = c.session.song();
      auto& list = lanes(c, s);
      for (auto& l : list)
        if (l.target == key_) {
          if (key('b'))
            l.enabled = !l.enabled;
          else if (key('X'))
            l.points.clear();
          else
            std::erase_if(l.points, [&](const Point& pt) { return pt.row == at_; });
        }
      std::erase_if(list, [&](const Lane& l) { return l.target == key_ && l.points.empty(); });
      change(c, std::move(s), "Automation · edit lane");
    } else
      return false;
    return true;
  }
  Hints hints(Context&) override {
    if (motion_.active()) return motion_.hints();
    if (picker_.active()) return picker_.hints();
    return {{"↑↓", "Row"},
            {"←→", "Value"},
            {"⏎", "Set"},
            {"c", "Curve"},
            {"Tab", "Lane"},
            {"g", "Song/grid"},
            {"n", "Target"},
            {"d", "Draw shape · sweeps, steps, waves and random motion"},
            {"j", "Fractional row"},
            {"a", "Insert point"},
            {"x", "Delete point or selection"},
            {"z", "Mark range of points"},
            {"y", "Copy point or range"},
            {"^X", "Cut point or range"},
            {"V", "Paste · stretch to selection"},
            {"H", "Paste and replace"},
            {"t", "Move point or range"},
            {"G", "Loop marked rows"},
            {"r", "Reverse marked points"},
            {"h", "Thin selection or lane"},
            {"u", "Multiply selected values"},
            {"o", "Offset selected values"},
            {"X", "Remove entire lane"},
            {"b", "Bypass lane"},
            {"l", "Learn controller"},
            {"F9", "Record mapped CC or direct MIDI expression"},
            {"Y", "Pitch bend, mod wheel or channel pressure"},
            {"Q", "Change CC and drawing grid"},
            {"f", "Selected track fader"},
            {"PgUp PgDn", "Jump by point"},
            {"Shift ↑ ↓", "Step by drawing grid"},
            {"+", "Zoom in on cursor"},
            {"-", "Zoom out"},
            {"0", "Fit all rows"},
            {"[ ]", "Move by half a view"},
            {"Home End", "First / last row"},
            {"?", "Guide"}};
  }
  Element render(Context& c) override {
    sync(c);
    if (motion_.active()) return motion_.render(c);
    if (picker_.active()) return picker_.render(c);
    const auto* l = lane(c);
    auto ref = target(c);
    auto* pi = ref ? c.session.paramInfo(*ref) : nullptr;
    auto* p = point(c);
    const int end = length(c);
    const int sidebar = c.width >= 100 ? 32 : 24;
    const int w = std::max(4, c.width - sidebar - 2);
    const int h = std::max(2, c.height - 9);
    const auto view = zoom_.view(at_, end);
    const auto& play = c.module.transport();
    std::optional<double> live;
    if (play.playing.load() && !play.preview.load())
      live = play.global.load() - (global_ ? 0 : c.session.song().startRow(c.cursor.order, c.cursor.repeat));
    auto graph = display(c).render(w, h, c.session.song().rowsPerBeat, view, at_, live, tools_.mark);
    Hit hit;
    auto draw = [this, w, h, view](Context& ctx, int x, int y, bool start) {
      if (start) {
        if (writer_.armed()) setRecord(ctx, false);
        strokeGroup_ = ctx.session.newEditGroup();
        pencil_ = shape_;
      }
      if (auto r = target(ctx)) {
        const auto& info = *ctx.session.paramInfo(*r);
        const auto row = view.row(double(x) / (w - 1));
        move(ctx, std::clamp(std::round(row * divisions_) / divisions_, view.first, view.last));
        const auto fraction = std::clamp(1.f - static_cast<float>(y) / static_cast<float>(h - 1), 0.f, 1.f);
        add(ctx, fromNormalized(info, fraction), pencil_, strokeGroup_, !start);
      }
    };
    hit.at = [draw](Context& ctx, int x, int y) { draw(ctx, x, y, true); };
    hit.stroke = [draw](Context& ctx, int x, int y) { draw(ctx, x, y, false); };
    hit.open.reset();
    auto drawing = c.hit(std::move(graph), std::move(hit));
    Elements list;
    const int visible = std::max(1, (c.height - 9) / 2);
    int idx = 0;
    for (auto& lane : lanes(c)) {
      if (lane.target == key_) break;
      ++idx;
    }
    int start = std::clamp(idx - visible / 2, 0, std::max(0, static_cast<int>(lanes(c).size()) - visible));
    for (int i = start; i < std::min(start + visible, static_cast<int>(lanes(c).size())); ++i) {
      const auto& a = lanes(c)[i];
      auto label = std::string(a.enabled ? " ● " : " ○ ") + fit(a.target, sidebar - 6);
      list.push_back(c.item(
          text(label) | color(a.target == key_ ? palette::accent : palette::dim),
          [this, key = a.target](Context& ctx) {
            if (writer_.armed()) setRecord(ctx, false);
            tools_.mark.reset();
            key_ = key;
            move(ctx, at_);
          },
          {}, std::nullopt));
    }
    if (lanes(c).empty()) {
      list.push_back(c.button(text(" n  Find a control") | color(palette::accent) | bold, Event::Character('n')));
      list.push_back(text(" U on any control") | color(palette::value));
      list.push_back(text(" to target it here") | color(palette::dim));
    }
    list.push_back(separator());
    list.push_back(text(" Row     Value  Curve") | color(palette::dim));
    if (l) {
      auto it =
          std::lower_bound(l->points.begin(), l->points.end(), at_, [](const Point& a, double r) { return a.row < r; });
      start = std::clamp(static_cast<int>(it - l->points.begin()) - visible / 2, 0,
                         std::max(0, static_cast<int>(l->points.size()) - visible));
      for (int i = start; i < std::min(start + visible, static_cast<int>(l->points.size())); ++i) {
        const auto& a = l->points[i];
        auto line = hbox({text(" " + decimal(a.row)) | size(WIDTH, EQUAL, 8),
                          text(decimal(a.value)) | size(WIDTH, EQUAL, 7), text(curve(a.shape))}) |
                    color(a.row == at_ ? palette::accent : palette::text);
        list.push_back(c.item(line, [this, row = a.row](Context& ctx) { move(ctx, row); }));
      }
    }
    list.push_back(filler());
    auto title = pi ? c.session.paramLabel(*ref) : "Unavailable target";
    auto zoom = hbox({text(decimal(view.first)), filler(),
                      c.button(text(" − ") | color(palette::accent), Event::Character('-')),
                      c.button(text(decimal(view.span()) + " rows"), Event::Character('0')),
                      c.button(text(" + ") | color(palette::accent), Event::Character('+')), filler(),
                      text(decimal(view.last))}) |
                color(palette::dim);
    auto left = pane(fit(title, std::max(10, c.width - sidebar - 6)), vbox({drawing, zoom}), palette::value) | flex;
    auto right = pane("Lanes · " + std::to_string(lanes(c).size()), vbox(list), false) | size(WIDTH, EQUAL, sidebar);
    auto top =
        hbox({c.button(badge(global_ ? "SONG" : "PATTERN", palette::lilac, false), Event::Character('g')),
              c.button(text(" " + fit(key_, 30) + " ") | bold | color(palette::value), Event::Character('n')), filler(),
              c.button(badge(divisions_ == 1 ? "Q row" : "Q 1/" + std::to_string(divisions_), palette::dim, false),
                       Event::Character('Q')),
              text(l && !l->enabled ? " bypassed " : "") | color(palette::record),
              c.button(badge(ref && ref->isExpression() ? (writer_.armed() ? "● MIDI WRITE" : "F9 MIDI")
                                                        : (writer_.armed() ? "● CC WRITE" : "F9 CC"),
                             writer_.armed() ? palette::record : palette::dim, writer_.armed()),
                       Event::F9)});
    return vbox({studioBar(c, "AUTOMATION"), top, hbox({left, right}) | flex,
                 hbox({badge("Row " + decimal(at_), palette::accent, false),
                       badge(pi ? formatValue(*pi, value(c)) : "—", palette::value, false),
                       badge(curve(p ? p->shape : shape_), palette::lilac, false),
                       text(p ? "  ◆ point" : "  ◇ interpolated") | color(palette::dim), filler(),
                       text(tools_.status(at_) + " ") | color(tools_.mark ? palette::lilac : palette::dim)})});
  }
};
}  // namespace
std::unique_ptr<Screen> makeAutomationScreen() {
  return std::make_unique<Automation>();
}
}  // namespace ion::ui
