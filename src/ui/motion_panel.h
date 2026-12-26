#pragma once

#include "studio/motion.h"
#include "ui/curve_graph.h"

namespace ion::ui {
class MotionPanel {
 public:
  bool active() const { return active_; }
  void open(Context& c, LaneAddress target, int rows, CurveDisplay current, double at, std::optional<double> mark);
  void close(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  enum Field { A, B, Cycles, Split, Seed, First, Last, FieldCount };
  struct Settings {
    double from = 0, through = 0;
    Motion spec;
    bool operator==(const Settings&) const = default;
  } edit_, start_;
  bool active_ = false, replace_ = false, before_ = false;
  int field_ = A, rows_ = 0;
  double origin_ = 0;
  float base_ = 0;
  LaneAddress address_;
  ParamInfo info_{};
  std::optional<Lane> source_, background_;
  std::optional<MotionResult> next_;
  std::vector<Settings> undo_, redo_;
  std::string error_;

  bool visible(int field) const;
  void rebuild();
  void update(Context& c, Settings changed);
  void number(Context& c, int field);
  void adjust(Context& c, int d, bool coarse);
  void preview(Context& c, bool before);
};
}  // namespace ion::ui
