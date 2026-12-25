#pragma once

#include <future>
#include <memory>
#include <optional>

#include "studio/stretch.h"
#include "ui/screens.h"

namespace ion::ui {
class StretchPanel {
 public:
  ~StretchPanel();
  void open(Context& c, int index);
  bool active() const { return active_; }
  bool busy() const { return job_.valid(); }
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  struct Job {
    StretchAudio result;
    std::unique_ptr<StretchFile> file;
  };
  bool active_ = false, loop_ = false, processed_ = false, writing_ = false;
  bool songClip_ = false;
  int index_ = 0, field_ = 0;
  uint64_t generation_ = 0;
  double maxRows_ = 0;
  StretchSettings settings_;
  StretchAudio ready_;
  std::optional<StretchPlan> plan_;
  std::string error_;
  std::shared_ptr<StretchProgress> progress_;
  std::future<Job> job_;
  void refresh(Context& c);
  void start(Context& c, bool write);
  void listen(Context& c, bool processed, bool loop);
  void close(Context& c);
  void set(Context& c, int field, double value);
};
}  // namespace ion::ui
