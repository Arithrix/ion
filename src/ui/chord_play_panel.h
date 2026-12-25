#pragma once

#include "studio/chord_play.h"
#include "ui/screens.h"

namespace ion::ui {
class ChordPlayPanel {
 public:
  enum class Action { Handled, Hear, Compare, Loop, Draft, Backing, Fit, Accept, Cancel, Pass };
  void open(const Chord& start);
  bool all() const { return all_; }
  Action handle(Context& ctx, const ftxui::Event& e, Chord& choice, int voices);
  ftxui::Element render(Context& ctx, const Chord& chord, const Voiced& voice, int slot, int playingRow, bool loop,
                        ftxui::Element backing);
  Hints hints() const;

 private:
  struct Edit {
    ChordPlay play;
    ChordPlay custom;
    int rows;
    int column;
  };
  ChordPlay custom_;
  int column_ = 0, voice_ = 1;
  bool all_ = false;
  std::vector<Edit> undo_, redo_;
  void clamp(const Chord& chord, int voices);
};
}  // namespace ion::ui
