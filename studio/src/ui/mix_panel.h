#pragma once

#include "studio/mix.h"
#include "ui/screens.h"

namespace ion::ui {
// Shared by Mixer and Bus. Transport and screen navigation stay available.
class MixPanel {
 public:
  bool visible() const { return open_; }
  bool handle(Context& c, const ftxui::Event& event);
  void leave(Context& c);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  MixSelection range_;
  int index_ = 0, offset_ = 0;
  bool open_ = false;
  uint64_t generation_ = 0;
  void sync(Context& c);
  void select(Context& c, int index);
  void update(Context& c);
  void enterName(Context& c, bool rename);
  void confirm(Context& c, bool erase);
};
}  // namespace ion::ui
