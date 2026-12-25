#pragma once
#include <future>

#include "studio/beat_guide.h"
#include "ui/screens.h"

namespace ion::ui {
class TimingPanel {
 public:
  void init(Context& c);
  void toggle(Context& c);
  void tick(Context& c);
  void save(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;
  static ftxui::Element countdown(Context& c);

 private:
  void edit(Context& c, int step);
  void apply(Context& c);
  void load(Context& c, const std::string& path, bool restore = false);
  int field_ = 0, previous_ = 1;
  bool dirty_ = false, restore_ = false, ignore_ = false;
  std::string pending_, notice_;
  std::future<ClickSample> task_;
};
}  // namespace ion::ui
