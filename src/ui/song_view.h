#pragma once

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "studio/overview.h"
#include "ui/screens.h"

namespace ion::ui {
class SongView {
 public:
  bool visible() const { return shown_; }
  void toggle(Context& c);
  void leave(Context& c);
  void tick(Context& c);
  void refresh(Context& c);
  bool moving() const { return move_.has_value(); }
  bool event(Context& c, const ftxui::Event& e);
  bool audition(Context& c);
  Hints hints() const;
  Hints guide() const;
  ftxui::Element render(Context& c);

 private:
  struct Move {
    int index;
    Clip source;
    int track, start;
    std::shared_ptr<const Song> version;
  };
  struct Clipboard {
    std::vector<Clip> clips;
    double first = 0, length = 0;
  };
  bool shown_ = false;
  uint64_t generation_ = 0;
  int zoom_ = 0, left_ = 0, top_ = 0, span_ = 0, width_ = 0, snap_ = 0, anchor_ = -1;
  int focus_ = -1;
  int gridWidth_ = 0, labelWidth_ = 0;
  bool center_ = false;
  int loading_ = -1;
  std::unique_ptr<Timeline> plan_;
  std::weak_ptr<const Song> version_;
  PlaybackOverview map_;
  std::vector<int64_t> ends_;
  Clipboard clipboard_;
  std::optional<Move> move_;

  void build(Context& c);
  void seek(Context& c, int row, bool mark = false);
  int step(Context& c) const;
  int at(int x) const;
  int xAt(int row) const;
  int column(int x) const;
  std::pair<int, int> range(Context& c) const;
  std::vector<int> overlapping(Context& c) const;
  int focused(Context& c) const;
  void next(Context& c, int dir);
  void openClip(Context& c);
  void edit(Context& c, char action);
  void copy(Context& c, bool cut, bool erase);
  void paste(Context& c);
  void markCue(Context& c, bool task);
  void startMove(Context& c);
  void finishMove(Context& c, bool commit, bool copy);
  bool moveEvent(Context& c, const ftxui::Event& e);
  void selectAt(Context& c, int track, int row);
  ftxui::Element header(Context& c);
  ftxui::Element strip(Context& c, int track, int height);
  ftxui::Element footer(Context& c);
};
}  // namespace ion::ui
