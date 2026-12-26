#pragma once

#include <array>
#include <functional>
#include <span>

#include "studio/song.h"
#include "ui/screens.h"
#include "ui/tracker_holds.h"

namespace ion::ui {

class TrackerInspector {
 public:
  // Keep the eight strips visible in automatic mode. The user can also
  // choose a narrower scrolling tracker and leave the panel open.
  bool fresh(Context& c) const;
  int width(Context& c) const;
  void toggle(Context& c);
  void toggleHolds(Context& c);
  void update(Context& c);
  const TrackerHold& hold(int track, int row) const {
    return showHolds_ && track < static_cast<int>(holds_.size()) ? holds_[track][row] : empty_;
  }
  const TrackerHold& source(int track, int row) const { return holds_[track][row]; }
  void jump(Context& c, int direction);
  ftxui::Element startBar(Context& c);
  ftxui::Element render(Context& c, std::span<const int> indices, int voice, bool entry, bool block,
                        const std::function<void(int)>& selectVoice);

 private:
  struct Row {
    int peak = 0;
    bool cut = false, audio = false, first = false, global = false;
    bool event() const { return peak || cut || first; }
  };
  std::vector<std::array<Row, kMaxRows>> activity_ = std::vector<std::array<Row, kMaxRows>>(kNewTracks);
  std::weak_ptr<const Song> version_;
  int order_ = -1, repeat_ = -1;
  std::optional<bool> visible_;
  std::vector<int> pitches_;
  std::string chord_;
  TrackerHolds holds_{};
  TrackerHold empty_;
  bool showHolds_ = true;
  void point(Context& c, int track, int row);
  ftxui::Element strip(Context& c, int track, int columns);
  ftxui::Element welcome(Context& c, int w, int h);
};
}  // namespace ion::ui
