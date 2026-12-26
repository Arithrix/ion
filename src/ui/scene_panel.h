#pragma once

#include <deque>

#include "studio/scenes.h"
#include "ui/screens.h"

namespace ion::ui {
class ScenePanel {
 public:
  bool visible() const { return static_cast<bool>(source_); }
  void open(Context& c);
  void close(Context& c);
  void stop(Context& c);
  bool event(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  struct Edit {
    ScenePlan plan;
    int row = 0, preset = 0;
  };
  std::deque<Edit> past_, future_;
  Edit edit_;
  std::shared_ptr<const Song> source_;
  PatternTracks used_;
  std::array<PatternInventory::Track, kMaxTracks> info_{};
  std::optional<PlacedPattern> review_;
  std::string error_;
  int pass_ = 0, strip_ = 0, pattern_ = 0, left_ = 0;
  int preview_ = -2;  // -1 whole run, -2 off
  void preset(int index);
  void remember(Context& c);
  void toggle(Context& c, int row, int strip);
  void play(Context& c, bool whole, bool restart = false);
  void select(Context& c, int row);
  void confirm(Context& c);
};
}  // namespace ion::ui
