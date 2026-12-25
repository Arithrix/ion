#pragma once

#include <string>
#include <vector>

#include "ui/screens.h"

namespace ion::ui {
class ControlPicker {
 public:
  void open(Context& c, const std::string& current);
  void close() { open_ = false; }
  bool active() const { return open_; }
  // An empty result leaves the caller's target alone.
  std::string handle(Context& c, const ftxui::Event& event);
  ftxui::Element render(Context& c);
  Hints hints() const;

 private:
  struct Row {
    ParamRef ref;
    int group = 0;
    int cc = -1;
    bool local = false, song = false;
    std::string key, label, search;
  };
  bool open_ = false;
  int selection_ = 0, scope_ = -1, group_ = 0;
  std::string search_;
  std::vector<Row> rows_;
  std::vector<int> filtered_;
  void filter();
};
}  // namespace ion::ui
