#pragma once

#include "project/proposal.h"
#include "ui/review_player.h"
#include "ui/studio.h"

namespace ion::ui {
// A full-window review keeps agent choices separate from the player's
// document. The checked candidate is handed back to Session on Enter.
class ProposalPanel {
 public:
  void open(Context& c);
  bool handle(Context& c, const ftxui::Event& key);
  ftxui::Element render(Context& c);
  Hints hints() const;
  void poll(Context& c, bool reset);
  int pending() const { return pending_; }
  bool busy() const { return player_.busy(); }
  void tick(Context& c) { player_.tick(c); }

 private:
  void select(Context& c, int index);
  void refill(Context& c, bool keep = false);
  void updateDetails();
  std::vector<ProposalInfo> items_;
  Session::ExternalReview view_;
  ReviewPlayer player_;
  std::string error_;
  std::vector<std::string> detailRows_;
  std::vector<std::string> lines_;
  int wrappedWidth_ = 0, messageEnd_ = 0, conflictEnd_ = 0;
  bool advanced_ = false;
  std::filesystem::file_time_type time_{};
  int selected_ = 0, offset_ = 0, pending_ = 0;
  bool archived_ = false, details_ = false;
};
}  // namespace ion::ui
