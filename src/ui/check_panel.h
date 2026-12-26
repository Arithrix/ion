#pragma once

#include "studio/check.h"
#include "ui/screens.h"

namespace ion::ui {
class CheckPanel {
 public:
  void open(Context& c);
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;
  std::optional<Finding> destination;
  std::string repairFile;

 private:
  void update(Context& c);
  void filter();
  void select(int index);
  const Finding* current() const;
  int visited(int height) const;
  ProjectCheck report_;
  std::vector<int> filtered_;
  std::string query_, message_;
  int through_ = 2, selected_ = 0, track_ = -1, scroll_ = 0, end_ = 0;
  bool typing_ = false;
};
}  // namespace ion::ui
