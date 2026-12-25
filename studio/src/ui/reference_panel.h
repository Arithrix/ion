#pragma once

#include <atomic>
#include <future>
#include <optional>

#include "studio/mix_reference.h"
#include "ui/screens.h"

namespace ion::ui {
class ReferencePanel {
 public:
  ~ReferencePanel();
  bool visible() const { return visible_; }
  bool active() const { return job_.valid() || playing_; }
  void open(Context& c, const std::string& file = {});
  void leave(Context& c);
  void stop(Context& c);
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;

 private:
  void invalidate(Context& c);
  void choose(Context& c);
  void measure(Context& c, bool play);
  void play(Context& c);
  ftxui::Element levels(Context& c);
  ftxui::Element bands(Context& c);
  bool visible_ = false, playing_ = false, alternative_ = false, matched_ = true, spectrum_ = false, autoplay_ = false;
  SpectrumChannel channel_ = SpectrumChannel::Stereo;
  int band_ = 0, row_ = 0, bars_ = 4;
  double offset_ = 0.;
  uint64_t generation_ = 0;
  std::string path_, error_;
  std::optional<MixReference> result_;
  std::atomic<bool> cancel_{false};
  std::future<MixReference> job_;
};
}  // namespace ion::ui
