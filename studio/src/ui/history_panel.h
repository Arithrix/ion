#pragma once

#include "project/history.h"
#include "ui/review_player.h"

namespace ion::ui {
class HistoryPanel {
 public:
  void open(Context& c);
  bool handle(Context& c, const ftxui::Event& key);
  ftxui::Element render(Context& c);
  Hints hints() const;
  bool busy() const { return player_.busy(); }
  void tick(Context& c) { player_.tick(c); }

 private:
  void refresh(Context& c, std::string id = {});
  void select(Context& c, int index);
  void review(Context& c);
  void updateDetails();
  void changePattern(Context& c, int step);
  bool name(Context& c, const ftxui::Event& key);
  std::vector<VersionInfo> entries_;
  int selected_ = 0, filter_ = 0, scroll_ = 0, width_ = 0;
  Session::ExternalReview view_;
  Recall scope_;
  ReviewPlayer player_;
  std::string message_, label_;
  std::vector<std::string> details_, lines_;
  bool expanded_ = false, naming_ = false, keep_ = false;
};
}  // namespace ion::ui
