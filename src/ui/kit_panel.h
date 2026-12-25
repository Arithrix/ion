#pragma once

#include <future>

#include "studio/kits.h"
#include "ui/screens.h"

namespace ion::ui {
class KitPanel {
 public:
  bool active() const { return visible_; }
  bool busy() const { return waiting_ || job_.valid() || live_; }
  void open(Context& c);
  void stop(Context& c);
  void close(Context& c);
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  bool visible_ = false, live_ = false, waiting_ = false, confirm_ = false, started_ = false, startPattern_ = false;
  int track_ = 0, velocity_ = 102;
  uint64_t generation_ = 0;
  KitSelection edit_;
  std::optional<KitSelection> heard_;
  std::array<uint8_t, DrumEngine::kPads> pending_{};
  std::future<int> job_;
  std::array<bool, kDrumKits.size()> ready_{};
  std::string notice_;
  int pad() const;
  void warm();
  void fire(Context& c);
  void audition(Context& c, bool strike);
  void original(Context& c);
  void update(Context& c, KitSelection settings, bool strike = false);
  void commit(Context& c);
  ftxui::Element pads(Context& c, const KitPlan& plan, int width);
  ftxui::Element kits(Context& c, int width);
  ftxui::Element details(Context& c, const KitPlan& plan, int width);
};
}  // namespace ion::ui
