#pragma once

#include "ui/screens.h"

namespace ion::ui {

// An entry uses the same event as the shortcut or clickable hint. Multi-key
// reference rows never guess which of the listed commands to invoke.
class Guide {
 public:
  struct Result {
    bool close = false;
    bool global = false;
    std::optional<ftxui::Event> action;
  };
  void open(const Hints& local, bool search, int gateMs);
  Result handle(const ftxui::Event& e, int height);
  ftxui::Element render(Context& c);

 private:
  struct Row {
    int group;
    Hint hint;
    std::string query;
    std::optional<ftxui::Event> action;
  };
  std::vector<Row> rows_;
  std::vector<int> view_;
  std::string search_;
  bool typing_ = false;
  int selected_ = 0, tab_ = 0;

  void update();
  void turn(int tab);
  static int page(int height);
};
}  // namespace ion::ui
