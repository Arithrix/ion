#pragma once

#include <functional>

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
    std::function<void()> run;
  };
  // Something the app offers besides keys: a page, a track, a track edit.
  enum Group { Here, Pages, Tracks, Studio, Keys };
  struct Command {
    Group group;
    Hint hint;
    std::function<void()> run;
  };
  void open(const Hints& local, std::vector<Command> commands, bool search);
  Result handle(const ftxui::Event& e, int height);
  ftxui::Element render(Context& c);

 private:
  struct Row {
    int group;
    Hint hint;
    std::string query;
    std::optional<ftxui::Event> action;
    std::function<void()> run;
    bool runs() const { return action || run; }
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
