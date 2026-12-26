#pragma once

#include <future>
#include <optional>
#include <set>
#include <vector>

#include "library/multisample.h"
#include "studio/harmony.h"
#include "studio/sounds.h"
#include "ui/screens.h"

namespace ion {
class FmLibrary;
}
namespace ion::ui {

// One list of everything a track can play: the sampler editors, drum kits,
// the built-in and saved sounds, the DX7 library and sampled instruments.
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
    enum class Kind { Editor, Preset, Kit, SavedKit, Voice, Sampled } kind;
    EngineType engine;
    const SynthSound* preset = nullptr;
    int index = 0;        // of the kit, voice or sampled instrument
    std::string name{}, key{};
    std::string id() const { return preset ? preset->id : key.empty() ? engineKey(engine) : key; }
  };
  std::vector<std::string> kits_;
  std::vector<MultisampleEntry> sampled_;
  std::future<std::vector<MultisampleEntry>> reading_;
  uint64_t libraryAt_ = 0;
  mutable std::optional<SynthSound> voice_;  // the DX7 voice under the cursor
  std::vector<Row> visible_;
  std::vector<Voiced> draft_;
  std::set<std::string> stars_;

  const Row* selection() const;
  const SynthSound* sound() const;
  const FmLibrary* library_ = nullptr;
  void gather(Context& c);  // what was still being read when the page opened
  void playRow(Context& c);
  ftxui::Element about(Context& c, const Row& row, int width) const;
  void select(Context& c, int index);
  void filter(Context& c, const std::string& preferred = {});
  void hear(Context& c, Hear mode);
  void save(Context& c);
  void star(Context& c);
  bool fresh(Context& c);
};
}  // namespace ion::ui
