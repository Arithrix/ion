#pragma once

#include "studio/chord_take.h"
#include "ui/screens.h"

namespace ion::ui {
class ChordTakePanel {
 public:
  enum class Action { Handled, Pass, Accept, Cancel };
  void open(Context& c, Chord shape, bool pads, bool withSong, const PadLayout* page = nullptr);
  Action handle(Context& c, const ftxui::Event& event);
  void tick(Context& c, bool finish = false);
  void cancel(Context& c);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  ChordTake take_;
  Chord shape_;
  std::optional<PadLayout> page_;
  int selected_ = 0, previewStart_ = -1;
  bool timed_ = false, backing_ = false;
  std::vector<Voiced> voices_;
  std::vector<Chord> slots_;

  void refresh(Context& c);
  void preview(Context& c, bool single, bool loop);
};
}  // namespace ion::ui
