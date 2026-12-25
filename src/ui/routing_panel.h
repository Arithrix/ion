#pragma once

#include <bitset>

#include "ui/screens.h"

namespace ion::ui {
std::string groupName(const Session& session, int scope);

// Staged routing matrix. Arrow keys and single clicks only move the cursor.
// A single apply can route a checked set of tracks as one undo step.
class RoutingPanel {
 public:
  void enter(Context& c);
  void leave() { open_ = false; }
  bool visible() const { return open_; }
  int destination() const { return dest_ ? kFirstGroup + dest_ - 1 : kMasterScope; }
  bool handle(Context& c, const ftxui::Event& event);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  void sync(Context& c);
  void pick(Context& c, int track);
  void apply(Context& c);
  void name(Context& c);
  bool open_ = false;
  int dest_ = 0;
  std::bitset<kMaxTracks> checked_{};
  int first_ = 0;
  uint64_t generation_ = 0;
};
}  // namespace ion::ui
