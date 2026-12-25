#pragma once

#include <future>
#include <vector>

#include "library/drum_sounds.h"
#include "studio/harmony.h"
#include "studio/setup.h"
#include "ui/screens.h"

namespace ion::ui {
class SetupPanel {
 public:
  bool active() const { return open_; }
  bool busy() const { return listening_ || waiting_ || job_.valid(); }
  void open(Context& c);
  void tick(Context& c);
  void stop(Context& c);
  void close(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;

 private:
  enum class Mode { Key, Chord, Controller };
  bool open_ = false, listening_ = false, waiting_ = false, example_ = true;
  int track_ = 0, chord_ = 0, pad_ = 0;
  uint64_t generation_ = 0;
  SetupSelection choice_;
  std::array<Occupied, kTrackCount> occupied_{};
  std::vector<Voiced> chords_;
  std::future<int> job_;
  std::array<bool, kDrumKits.size()> ready_{};
  Mode mode_ = Mode::Key;
  std::string status_;
  bool free(int track) const { return occupied_[track] == Occupied::Free; }
  void select(Context& c, int track);
  void choose(Context& c, int setup);
  void changed(Context& c);
  void audition(Context& c, Mode mode);
  void prepare();
  void commit(Context& c, bool chords);
  ftxui::Element row(Context& c, int track, int width);
};
}  // namespace ion::ui
