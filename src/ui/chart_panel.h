#pragma once

#include <memory>

#include "studio/chart.h"
#include "ui/screens.h"

namespace ion::ui {
class ChartPanel {
 public:
  enum class Action { Stay, Pass, Close, Apply, Parts };
  bool open(Context& c, int slot, bool backing);
  void stop(Context& c);
  void close(Context& c);
  int selected() const { return focus_; }
  bool backing() const { return backing_; }
  Action handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  struct Buffer {
    Chart chart;
    size_t caret = 0;
    int slot = 0;
  };
  enum class Listen { Draft, Original, Slot, Added };
  Buffer edit_;
  std::shared_ptr<const Song> song_;
  std::optional<ChartResult> trial_;
  std::vector<Voiced> voices_;
  std::vector<int> starts_;
  std::vector<Buffer> undo_, redo_;
  int track_ = 0, focus_ = 0, origin_ = 0, peak_ = 0, sounding_ = -1;
  bool typing_ = true, dirty_ = true, guest_ = false, backing_ = false, running_ = false;
  Listen listening_ = Listen::Draft;
  Action confirm_ = Action::Stay;
  std::string notice_, error_;
  void checkpoint(Context& c);
  void invalidate(Context& c);
  void rebuild();
  void followCaret();
  void recall(Context& c, bool reference);
  void hear(Context& c, Listen what);
  void select(Context& c, int slot);
  Action keep(Context& c, Action action);
  int position(Context& c) const;
  ftxui::Element rows(Context& c, int active, int height);
};
}  // namespace ion::ui
