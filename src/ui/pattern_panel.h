#pragma once

#include <optional>
#include <string>
#include <vector>

#include "studio/pattern_pool.h"
#include "ui/screens.h"

namespace ion::ui {
class PatternPanel {
 public:
  void open(Context& c, const std::string& preset = {});
  void leave(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;
  bool jump = false;

 private:
  enum class Input { Browse, Search, Rename, Replace, Erase };
  enum class Preview { None, Solo, Current, Candidate };
  Input input_ = Input::Browse;
  Preview audition_ = Preview::None;
  std::vector<PatternInventory> bank_;
  std::vector<int> matches_;
  int selected_ = 0, first_ = 0, visit_ = 0, filter_ = 0;
  PatternTracks tracks_;
  bool fit_ = false, loop_ = false;
  std::string query_, name_, notice_;
  std::optional<PlacedPattern> pending_;

  int index() const;
  int visible(int height) const;
  void update(Context& c, const std::string& id = {});
  void select(Context& c, int choice);
  void moveVisit(int delta);
  std::pair<int, int> occurrence(const Song& s) const;
  void stop(Context& c);
  void listen(Context& c, Preview preview);
  PlacePattern replace(Context& c) const;
  bool confirm(Context& c);
  bool openTracker(Context& c, int order, int repeat, const std::string& flash);
  bool type(Context& c, const ftxui::Event& e);
  void mark(Context& c, int track);
  ftxui::Element tracks(Context& c, const Pattern& p, const PatternInventory& info, int width);
  ftxui::Element list(Context& c, int width);
};
}  // namespace ion::ui
