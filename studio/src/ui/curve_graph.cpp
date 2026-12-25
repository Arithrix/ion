#include "ui/curve_graph.h"

#include <algorithm>
#include <cmath>
#include <ftxui/dom/canvas.hpp>

namespace ion::ui {
using namespace ftxui;
double CurveWindow::row(double fraction) const {
  return std::lerp(first, last, std::clamp(fraction, 0., 1.));
}
CurveWindow CurveZoom::view(double cursor, int rows) {
  const double width = width_ > 0 ? std::min(width_, double(rows)) : rows;
  if (cursor < left_ || cursor > left_ + width) left_ = cursor - width * .5;
  left_ = std::clamp(left_, 0., rows - width);
  return {left_, left_ + width};
}
void CurveZoom::change(double cursor, int rows, int direction) {
  double w = view(cursor, rows).span();
  width_ = direction == 0 ? 0. : std::max(1., direction > 0 ? w / 2 : w * 2);
  if (width_ >= rows) width_ = 0;
  left_ = cursor - width_ * .5;
}

float CurveDisplay::value(double row) const {
  if (!info) return base;
  auto read = [&](const Lane* l, double at, float from) {
    if (!l || l->points.empty() || at < l->points.front().row) return from;
    const auto& points = l->points;
    if (info->curve == Curve::Toggle || info->curve == Curve::Choice) {
      const auto next =
          std::upper_bound(points.begin(), points.end(), at, [](double x, const Point& p) { return x < p.row; });
      return clampValue(*info, std::prev(next)->value);
    }
    return clampValue(*info, laneValue(points, at, from));
  };
  auto foundation = underlying && underlying->enabled ? read(underlying, row + origin, base) : base;
  return read(lane, row, foundation);
}

Element CurveDisplay::render(int width, int height, int beat, CurveWindow view, double cursor,
                             std::optional<double> playhead, std::optional<double> mark) const {
  const int w = 2 * width, h = 4 * height;
  Canvas graph(w, h);
  auto xAt = [&](double row) {
    return std::clamp(static_cast<int>(std::lround((row - view.first) * (w - 1) / view.span())), 0, w - 1);
  };
  auto yAt = [&](float v) {
    const auto normalized = info ? toNormalized(*info, clampValue(*info, v)) : .5f;
    return h - 1 - std::clamp(static_cast<int>(std::lround(normalized * static_cast<float>(h - 1))), 0, h - 1);
  };
  double grid = beat;
  while (grid * (w - 1) / view.span() < 9) grid *= 2;
  while (grid * (w - 1) / view.span() > 28 && grid > .125) grid *= .5;
  for (double row = std::ceil(view.first / grid) * grid; row <= view.last; row += grid) {
    const auto ink = std::fmod(row, beat) == 0 ? palette::border : palette::borderSubtle;
    for (int y = 0; y < h; y += 3) graph.DrawPoint(xAt(row), y, true, ink);
  }
  for (int j = 1; j <= 3; ++j)
    for (int x = 0; x < w; x += 3) graph.DrawPoint(x, (h - 1) * j / 4, true, palette::border);
  if (mark) {
    auto a = xAt(*mark), b = xAt(cursor);
    if (a > b) std::swap(a, b);
    for (int x = a; x <= b; ++x) {
      graph.DrawPoint(x, 0, true, palette::lilac);
      graph.DrawPoint(x, h - 1, true, palette::lilac);
    }
    if (view.contains(*mark)) graph.DrawPointLine(xAt(*mark), 0, xAt(*mark), h - 1, palette::lilac);
  }
  if (info) {
    int last = 0;
    for (int x = 0; x < w; ++x) {
      const auto at = view.row(double(x) / (w - 1));
      int y = yAt(value(at));
      auto ink = !lane || !lane->enabled                                 ? palette::faint
                 : lane->points.empty() || at < lane->points.front().row ? palette::dim
                                                                         : palette::value;
      if (x) graph.DrawPointLine(x - 1, last, x, y, ink);
      last = y;
    }
    if (lane) {
      const auto& points = lane->points;
      auto it = std::lower_bound(points.begin(), points.end(), view.first,
                                 [](const Point& p, double row) { return p.row < row; });
      // Collapse very dense lanes horizontally so zooming out a whole project
      // never emits a million overlapping circles into one terminal frame.
      while (it != points.end() && it->row <= view.last) {
        const auto x = xAt(it->row);
        graph.DrawPointCircleFilled(x, yAt(it->value), 1, palette::lilac);
        ++it;
        if (it != points.end() && it->row <= view.last && xAt(it->row) == x) {
          if (x == w - 1) break;
          const auto next = view.row((x + .5) / (w - 1));
          it = std::lower_bound(it, points.end(), next, [](const Point& p, double row) { return p.row < row; });
        }
      }
    }
  }
  if (playhead && view.contains(*playhead))
    graph.DrawPointLine(xAt(*playhead), 0, xAt(*playhead), h - 1, palette::green);
  graph.DrawPointLine(xAt(cursor), 0, xAt(cursor), h - 1, palette::accent);
  if (info) graph.DrawPointCircleFilled(xAt(cursor), yAt(value(cursor)), 2, palette::accent);
  return canvas(std::move(graph));
}
}  // namespace ion::ui
