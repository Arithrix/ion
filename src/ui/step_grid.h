#pragma once

#include <functional>
#include <optional>

#include "studio/note_grid.h"
#include "ui/screens.h"

namespace ion::ui {

// A second view of Tracker's active strip. The tracker owns MIDI capture,
// the audition gate and the entry defaults, so toggling the grid is cheap.
class StepGrid {
 public:
  using Listen = std::function<void(Context&, int, int)>;
  StepGrid(Note& defaults, Listen listen) : defaults_(defaults), listen_(std::move(listen)) {}

  void open(Context& c, int index);
  int close(Context& c);
  bool visible() const { return visible_; }
  bool event(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c, bool armed);
  Hints guide() const;
  Hints hints() const;

 private:
  enum class Tool { Draw, Paint, Move, Mark };
  struct Position {
    int row, key;
  };
  struct Geometry {
    int start, top, columns, height, size, label, bars;
  };
  struct Stroke {
    uint64_t group = 0;
    Geometry view{};
    int row = 0, lane = 0;
    int lastRow = 0, lastLane = 0;
    int track = 0, order = 0;
    bool erase = false;
    int voice = 0;
    Tool tool = Tool::Draw;
    std::shared_ptr<const Song> expected;
    std::shared_ptr<const Song> original;
    GridAxis axis{};
    GridBox box{};
    double value = 0;
  };

  Note& defaults_;
  Listen listen_;
  bool visible_ = false;
  bool kit_ = false;
  std::optional<bool> bars_;
  int track_ = -1, order_ = -1;
  int pitch_ = 60, voice_ = 0;
  int zoom_ = 0, scroll_ = 0, field_ = 1, ghosts_ = -1;
  int transpose_ = 0;
  uint64_t generation_ = 0;
  GridLayout mode_ = GridLayout::Piano;
  Tool tool_ = Tool::Draw;
  GridAxis axis_{};
  std::optional<Position> mark_;
  GridBlock clipboard_;
  Stroke drag_{};

  void sync(Context& c, int source = -1);
  void focus(Context& c, int row, int lane);
  int current() const { return axis_.nearest(pitch_); }
  GridBox box(Context& c) const;
  std::vector<int> cell(Context& c) const;
  int attack(Context& c) const;
  void focusDelay(Context& c, double delay);
  int keyAt(Context& c, int source) const;
  void preview(Context& c);
  void toggle(Context& c);
  void adjust(Context& c, double v, bool relative);
  void copy(Context& c, bool cut);
  void paste(Context& c);
  void remove(Context& c);
  void move(Context& c, int rows, int lanes);
  void begin(Context& c, Geometry view, int x, int y, bool bars);
  void stroke(Context& c, int x, int y, bool bars, bool press);
  void draw(Context& c, int row, int lane, bool press);
  void paint(Context& c, int row, int lane, bool press);
  void shift(Context& c, int row, int lane, bool press);
  void values(Context& c, int row, int y, bool press);
  bool commit(Context& c, Song s, const std::string& label);
  Geometry geometry(Context& c);
  double ceiling(Context& c) const;
};
}  // namespace ion::ui
