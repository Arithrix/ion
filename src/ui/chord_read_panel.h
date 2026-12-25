#pragma once

#include <memory>

#include "studio/chord_read.h"
#include "ui/screens.h"

namespace ion::ui {
class ChordReadPanel {
 public:
  enum class Result { Handled, Pass, Cancel, Accept };
  void open(Context& c);
  void close(Context& c);
  int newSlot() const { return newSlot_; }
  Result handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  std::shared_ptr<const Song> song_;
  ChordSource source_;
  ChordReading reading_;
  int order_ = 0, repeat_ = 0, focus_ = 0, mark_ = -1, newSlot_ = 0;
  int previewRow_ = 0;
  bool backing_ = true, replace_ = false, confirm_ = false;
  std::string error_, hearing_;
  int first() const;
  int count() const;
  void refresh(Context& c);
  void preview(Context& c, bool original, bool single, bool loop);
  void move(int index);
  bool keep(Context& c, ChordDestination dest, const std::string& name = {});
};
}  // namespace ion::ui
