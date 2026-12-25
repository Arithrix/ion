#pragma once

#include <set>
#include <vector>

#include "studio/harmony.h"
#include "studio/sounds.h"
#include "ui/screens.h"

namespace ion::ui {

class SoundPanel {
 public:
  bool active() const { return open_; }
  bool live() const { return listen_; }
  void open(Context& c);
  void close(Context& c);
  void stop(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  bool open_ = false, listen_ = false, follow_ = true, confirm_ = false, compatible_ = false, starred_ = false;
  uint64_t generation_ = 0;
  int track_ = 0, pitch_ = 60, slot_ = 0, selected_ = 0, family_ = 0, engine_ = 0, bad_ = 0;
  int minimum_ = 1, velocity_ = 86;
  enum class Hear { Keys, Note, Chord } mode_ = Hear::Keys;
  std::string query_, current_, preview_;
  std::vector<std::string> families_;
  std::vector<SynthSound> all_;
  struct Row {
    EngineType engine;
    const SynthSound* preset;  // null opens a sampler editor, without inventing a patch
    std::string id() const { return preset ? preset->id : engineKey(engine); }
  };
  std::vector<Row> visible_;
  std::vector<Voiced> draft_;
  std::set<std::string> stars_;

  const Row* selection() const;
  const SynthSound* sound() const;
  void select(Context& c, int index);
  void filter(Context& c, const std::string& preferred = {});
  void hear(Context& c, Hear mode);
  void save(Context& c);
  void star(Context& c);
  bool fresh(Context& c);
};
}  // namespace ion::ui
