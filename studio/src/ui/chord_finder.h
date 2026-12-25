#pragma once

#include "studio/chord_search.h"
#include "ui/screens.h"

namespace ion {
struct Song;
namespace ui {
class ChordFinder {
 public:
  enum class Action { Handled, Pass, Preview, Original, Pin, Fit, Accept, Cancel };
  void open(Context& c, const Chord& start, int slot);
  void leave(Context& c);
  void tick(Context& c);
  bool listening() const { return token_ != 0; }
  void sync(Context& c, int slot);
  const Chord* selected() const;
  Action handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c, ftxui::Element backing);

 private:
  enum class ListenTo { Off, Keep, High, Low };
  ListenTo mode_ = ListenTo::Off;
  std::bitset<128> held_, group_;
  std::uint32_t token_ = 0;
  int channel_ = 0;
  bool fit_ = false;
  ChordFilter filter_;
  Chord start_;
  int pitch_ = 0, index_ = 0, slot_ = -1;
  std::vector<int> anchor_;
  std::shared_ptr<const Song> version_;
  std::vector<ChordResult> results_;
  void refresh(Context& c, bool preserve = false);
  void setMode(Context& c, ListenTo next);
  void keep(Context& c, std::span<const int> notes);
};
}  // namespace ui
}  // namespace ion
