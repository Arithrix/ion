#pragma once

#include "studio/curves.h"
#include "ui/screens.h"

namespace ion::ui {
class CurveTools {
 public:
  using Jump = std::function<void(Context&, double)>;
  std::optional<double> mark;
  bool handle(Context& c, const ftxui::Event& e, const LaneAddress& lane, double at, Shape next, const Jump& jump);
  std::string status(double at) const;

 private:
  CurveBlock clipboard_{};
};
}  // namespace ion::ui
