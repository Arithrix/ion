#pragma once

#include <array>
#include <future>

#include "studio/print.h"
#include "ui/screens.h"

namespace ion::ui {
class PrintPanel {
 public:
  ~PrintPanel();
  bool active() const { return active_; }
  bool busy() const { return worker_.valid() || playing_; }
  void open(Context& c, int first, int end);
  void stop(Context& c);
  void close(Context& c);
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;

 private:
  enum Field { Source, Tap, First, End, Tail, Lead, Output, Strip, Pad, Layer, Mute, Count };
  struct Job {
    std::shared_ptr<Comparison> audio;
    std::array<float, 1024> peaks{};
    std::unique_ptr<PrintFile> file;
  };
  struct Bounds {
    double value, low, high;
  };
  bool enabled(int field) const;
  Bounds bounds(int field) const;
  void set(Context& c, int field, double v);
  void refresh(Context& c);
  void invalidate(Context& c);
  void start(Context& c, bool write);
  void play(Context& c);
  void publish(Context& c);
  ftxui::Element waveform(Context& c, int width);
  std::string detail() const;

  bool active_ = false, playing_ = false, writing_ = false;
  int field_ = Source, first_ = 0, end_ = 1, rows_ = 1, tracks_ = kNewTracks;
  PrintSource source_;
  PrintTarget target_;
  std::string error_, invalid_, document_;
  std::optional<PrintPlan> plan_;
  Job preview_;
  std::atomic<bool> cancel_{false};
  std::future<Job> worker_;
};
}  // namespace ion::ui
