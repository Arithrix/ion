#pragma once

#include <atomic>
#include <future>
#include <memory>

#include "studio/reference.h"
#include "ui/studio.h"

namespace ion::ui {
class ReviewPlayer {
 public:
  ~ReviewPlayer();
  void reset(Context& c, bool draft = false);
  void leave(Context& c);
  void tick(Context& c);
  bool busy() const { return job_.valid() || playing_; }
  bool handle(Context& c, const ftxui::Event& key, const Session::ExternalReview& review);
  ftxui::Element render(Context& c, int width, bool original, const char* alternative = "Proposal");
  int height(int width) const;

 private:
  void stop(Context& c);
  void hear(Context& c, const Session::ExternalReview& review);
  void use(Context& c);
  int start_ = 0, cursor_ = 0, track_ = 0, order_ = 0, bars_ = 4, barRows_ = 16;
  bool draft_ = false, alternative_ = true, matched_ = false, playing_ = false;
  std::string error_;
  std::shared_ptr<const Comparison> audio_;
  std::atomic<bool> cancel_{false};
  std::future<std::shared_ptr<const Comparison>> job_;
};
}  // namespace ion::ui
