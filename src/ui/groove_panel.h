#pragma once

#include "studio/groove.h"
#include "studio/timing.h"
#include "ui/screens.h"

namespace ion::ui {
class GroovePanel {
 public:
  bool active() const { return song_ != nullptr; }
  void open(Context& c, GrooveRange range, int key);
  void close(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  enum Field {
    Divisions,
    Strength,
    Swing,
    Offset,
    Jitter,
    Dynamics,
    Seed,
    Group,
    Source,
    Cycle,
    Accent,
    Length,
    First,
    End,
    Count
  };
  enum Mode { Grid, Tight, Shuffle, Late, Push, Loose, Learn };
  struct Settings {
    Groove spec;
    Mode mode = Tight;
    int source = 0, track = 0, cycle = 16, first = 0, end = 1;
    bool oneKey = false;
    bool operator==(const Settings&) const = default;
  } edit_, start_;
  struct Limits {
    double value, lo, hi;
    bool discrete;
  };
  std::shared_ptr<const Song> song_;
  std::unique_ptr<Timeline> timing_;
  GrooveRange range_;
  int pattern_ = 0, origin_ = 0, key_ = -1, field_ = Strength, focus_ = 0;
  bool before_ = false;
  std::optional<GrooveResult> next_;
  std::vector<Settings> undo_, redo_;
  std::string error_;
  int fields() const;
  void rebuild();
  void update(Context& c, Settings settings);
  Limits bounds(int field) const;
  void adjust(Context& c, int field, double v);
  void promptValue(Context& c, int field);
  void preset(Context& c, Mode mode);
  void preview(Context& c, bool before);
  ftxui::Element changes(Context& c, int width, int height);
};
}  // namespace ion::ui
