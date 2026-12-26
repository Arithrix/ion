#include "ui/curve_tools.h"

#include <algorithm>
#include <cmath>

#include "studio/controls.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
const ParamInfo* info(Context& c, const LaneAddress& target) {
  auto ref = findControl(c.session, target.target);
  return ref ? c.session.paramInfo(*ref) : nullptr;
}

bool edit(Context& c, const LaneAddress& target, double first, double last, CurveOptions options) {
  auto song = c.session.song();
  try {
    int count = editCurve(song, target, info(c, target), first, last, options);
    if (!change(c, std::move(song), "Automation · " + target.target)) return false;
    c.flash = std::string(options.action == CurveEdit::Thin ? "Removed " : "Edited ") + std::to_string(count) +
              (count == 1 ? " point" : " points");
    return true;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
    return false;
  }
}
}  // namespace

std::string CurveTools::status(double at) const {
  if (mark) return "Marked " + decimal(std::min(*mark, at)) + " … " + decimal(std::max(*mark, at));
  if (!clipboard_.points.empty()) return "Copied " + std::to_string(clipboard_.points.size());
  return {};
}

bool CurveTools::handle(Context& c, const Event& e, const LaneAddress& lane, double at, Shape next, const Jump& jump) {
  auto key = [&](char k) { return e == Event::Character(k); };
  if (key('z') || (mark && e == Event::Escape)) {
    if (mark)
      mark.reset();
    else {
      mark = at;
      c.flash = "Mark set · move the cursor · y copy · Ctrl+X cut · Esc cancels";
    }
    return true;
  }
  const auto first = std::min(mark.value_or(at), at), last = std::max(mark.value_or(at), at);
  const auto& s = c.session.song();
  const int rows = lane.pattern.empty() ? s.totalRows() : pattern(c).rows;
  try {
    if (key('G') && mark) {
      int start = lane.pattern.empty() ? 0 : s.startRow(c.cursor.order, c.cursor.repeat);
      int a = start + std::min(rows - 1, static_cast<int>(first)),
          b = start + std::min(rows, static_cast<int>(last) + 1);
      c.session.play({a, LoopMode::Range, a, b});
    } else if (key('y') || e == Event::CtrlX) {
      auto source = copyCurve(s, lane, first, last, info(c, lane));
      if (e == Event::CtrlX && !edit(c, lane, first, last, {CurveEdit::Remove})) return true;
      clipboard_ = std::move(source);
      mark.reset();
      c.flash = status(at) + " · V paste · H replace · mark a new range to stretch";
    } else if (key('V') || e == Event::CtrlV || key('H')) {
      if (mark && last == first && clipboard_.span > 0) {
        c.flash = "Select a wider range · z clears the mark";
        return true;
      }
      auto dest = s;
      pasteCurve(dest, lane, info(c, lane), first, clipboard_, key('H'),
                 mark ? std::optional(last - first) : std::nullopt);
      if (change(c, std::move(dest), "Paste automation")) {
        mark.reset();
        jump(c, first);
        c.flash = "Pasted " + std::to_string(clipboard_.points.size()) + " points · Ctrl+Z undoes";
      }
    } else if (key('t')) {
      const auto block = copyCurve(s, lane, first, last, info(c, lane));
      promptNumber(c, "Move points · new start row", first, 0, rows - block.span,
                   [this, lane, first, last, jump](Context& ctx, double dest) {
                     try {
                       auto song = ctx.session.song();
                       auto* pi = info(ctx, lane);
                       auto range = copyCurve(song, lane, first, last, pi);
                       editCurve(song, lane, pi, first, last, {CurveEdit::Remove});
                       pasteCurve(song, lane, pi, dest, range);
                       if (change(ctx, std::move(song), "Move automation")) {
                         mark.reset();
                         jump(ctx, dest);
                         ctx.flash = "Moved to " + decimal(dest) + " · Ctrl+Z undoes";
                       }
                     } catch (const std::exception& ex) {
                       ctx.flash = ex.what();
                     }
                   });
    } else if (key('h')) {
      const auto* pi = info(c, lane);
      double limit = pi ? double(pi->max) - pi->min : 1e6;
      promptNumber(c, mark ? "Thin selection · tolerance in native units" : "Thin lane · tolerance in native units", 0,
                   0, limit, [lane, a = mark ? first : 0., b = mark ? last : double(rows)](Context& ctx, double tol) {
                     edit(ctx, lane, a, b, {CurveEdit::Thin, Shape::Linear, tol});
                   });
    } else if (key('u') || key('o')) {
      bool scale = key('u');
      promptNumber(c, scale ? "Multiply selected point values" : "Offset selected point values", scale ? 1 : 0, -1e6,
                   1e6, [lane, first, last, scale](Context& ctx, double amount) {
                     edit(ctx, lane, first, last,
                          {CurveEdit::Scale, Shape::Linear, 0, scale ? amount : 1., scale ? 0. : amount});
                   });
    } else if (key('r') && mark)
      edit(c, lane, first, last, {CurveEdit::Reverse});
    else if (key('c') && mark)
      edit(c, lane, first, last, {CurveEdit::Shape, next});
    else if (mark && (key('x') || e == Event::Delete)) {
      if (edit(c, lane, first, last, {CurveEdit::Remove})) mark.reset();
    } else
      return false;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}
}  // namespace ion::ui
