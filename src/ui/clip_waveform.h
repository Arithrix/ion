#pragma once

#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "studio/timeline.h"
#include "ui/screens.h"

namespace ion::ui {
class ClipWaveform {
 public:
  struct View {
    double from, end;
    double row(double fraction) const;
    double length() const { return end - from; }
    bool contains(double at) const { return at >= from && at <= end; }
  };

  void load(Context& c, const Clip& clip);
  void focus(double row);
  void zoom(int direction);
  void snap();
  std::string snapText() const;
  void at(Context& ctx, double row, bool quantize = false);
  void move(Context& ctx, int direction, bool coarse = false);
  double cursor() const { return cursor_; }
  void mark();
  bool marked() const { return mark_.has_value(); }
  std::pair<double, double> range() const;
  const AudioRegion* region() const;
  void hear(Context& c, bool loop);
  ftxui::Element pane(Context& c, int height);
  void release();

 private:
  static constexpr int block = 128;
  struct Peak {
    std::array<float, 2> value{};
    void include(Peak p);
    void read(const Sample& source, int64_t from, int64_t end);
  };
  std::shared_ptr<const Sample> sample_;
  std::vector<Peak> peaks_;
  Peak sourcePeak_;
  std::unique_ptr<Timeline> grid_;
  double bpm_ = 0, swing_ = 0;
  int beat_ = 0, rows_ = 0;
  Clip clip_;
  bool songClip_ = false;
  std::weak_ptr<const Song> loaded_;
  double cursor_ = 0, left_ = 0, fraction_ = 1;
  std::optional<double> mark_;
  int snap_ = 0;

  View full() const;
  View view() const;
  Peak peak(int64_t first, int64_t end) const;
  Peak column(const AudioRegion& a, int64_t from, int64_t end) const;
  ftxui::Element graph(Context& c, int width, int height, View window) const;
};
}  // namespace ion::ui
