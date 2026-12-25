#pragma once

#include "studio/tones.h"
#include "ui/screens.h"

namespace ion::ui {
class ChordBuilder {
 public:
  enum class Action { Handled, Preview, Compare, Accept, Cancel, Pass };
  void open(const Harmony& h, const Chord& start);
  Action handle(Context& ctx, const ftxui::Event& event, Chord& choice);
  ftxui::Element render(Context& ctx, const Chord& choice, const Voiced& sounded, const Voiced& original,
                        ftxui::Element backing);
  Hints hints() const;

 private:
  struct State {
    Chord chord;
    int cursor;
  };
  Chord original_;
  int cursor_ = 0;
  std::vector<State> history_;
};
}  // namespace ion::ui
