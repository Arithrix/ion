#pragma once

#include <optional>

#include "studio/song.h"
#include "ui/screens.h"

namespace ion::ui {
struct CurveWindow {
  double first = 0, last = 0;
  double span() const { return last - first; }
  bool contains(double row) const { return row >= first && row <= last; }
  double row(double fraction) const;
};

class CurveZoom {
 public:
  CurveWindow view(double cursor, int rows);
  void change(double cursor, int rows, int direction);

 private:
  double left_ = 0, width_ = 0;
};

// One lane, in project units. The base may be supplied by the underlying
// arrangement lane before this pattern's first point.
struct CurveDisplay {
  const ParamInfo* info = nullptr;
  const Lane* lane = nullptr;
  const Lane* underlying = nullptr;
  float base = 0;
  double origin = 0;
  float value(double row) const;
  ftxui::Element render(int width, int height, int beat, CurveWindow view, double cursor,
                        std::optional<double> playhead, std::optional<double> mark) const;
};
}  // namespace ion::ui
