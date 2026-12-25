#pragma once

#include "project/session.h"
#include "ui/screens.h"

namespace ion::ui {
class PunchPanel {
 public:
  bool visible() const { return shown_; }
  void leave(Context& c);
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints(const Context& c) const;
  ftxui::Element render(Context& c);

 private:
  void open(Context& c);
  void selectCue(Context& c, int direction);
  void set(Context& c, int field, int value);
  int value(int field) const;
  std::pair<int, int> bounds(int field) const;
  int leadStart() const;
  void arm(Context& c);
  void audition(Context& c);
  ftxui::Element ruler(Context& c, int width);
  ftxui::Element waveform(const Take& take, int width);
  Punch range_;
  int field_ = 1, cue_ = -1;
  bool shown_ = false, waiting_ = false;
  uint64_t generation_ = 0;
  std::weak_ptr<const Song> version_;
  std::unique_ptr<Timeline> grid_;
  int tracks_ = kNewTracks;
  std::string notice_;
};
}  // namespace ion::ui
