#pragma once

#include "studio/steps.h"
#include "ui/screens.h"

namespace ion::ui {
class StepTextPanel {
 public:
  bool active() const { return static_cast<bool>(song_); }
  void open(Context& c, int first, int end, int pitch);
  void close(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  struct Buffer {
    StepLine line;
    size_t caret = 0;
  } edit_;
  enum Field { Hit, Stride, Repeat, Velocity, Gate, Chance, Ratchet, Delay, Count };
  struct Limits {
    double value, low, high;
    bool whole;
  };
  bool editing_ = true, before_ = false, dirty_ = false;
  int id_ = 0, origin_ = 0, from_ = 0, end_ = 1, pitch_ = 60, field_ = 0, focus_ = 0, links_ = 0;
  std::shared_ptr<const Song> song_;
  std::optional<StepEdit> result_;
  std::vector<Buffer> undo_, redo_;
  std::string error_;
  Limits limits(int field) const;
  void adjust(Context& c, int field, double value);
  void exact(Context& c, int field);
  void load(Context& c, bool one);
  void checkpoint(Context& c);
  void changed(Context& c);
  void rebuild();
  void preview(Context& c, bool original);
  void commit(Context& c);
  bool type(Context& c, const ftxui::Event& e);
  ftxui::Element input(Context& c);
  ftxui::Element notes(Context& c, int width);
};
}  // namespace ion::ui
