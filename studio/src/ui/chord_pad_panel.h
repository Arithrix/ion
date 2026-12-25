#pragma once
#include <array>
#include <bitset>
#include <memory>

#include "studio/pads.h"
#include "ui/screens.h"

namespace ion {
struct Song;
}
namespace ion::ui {
class ChordPadPanel {
 public:
  enum class Action { Handled, Pass, Select, Record, Close };
  void open(Context& c, const Chord& choice, bool backing, bool live);
  void resume(Context& c);
  void suspend(Context& c);
  void close(Context& c);
  void tick(Context& c);
  Action handle(Context& c, const ftxui::Event& e);
  bool active() const { return token_ != 0; }
  bool learning() const { return learn_ != 0; }
  bool backing() const { return backing_; }
  const PadLayout& layout() const { return layout_; }
  const Chord& choice() const { return layout_[selected_].chord.value(); }
  Hints hints() const;
  Hints guide() const;
  ftxui::Element render(Context& c);

 private:
  int selected_ = 0, page_ = 0, track_ = -1, channel_ = -1, learn_ = 0, learned_ = 0;
  uint32_t token_ = 0;
  bool backing_ = false, live_ = false;
  Chord current_;
  std::optional<ChordPad> clipboard_;
  std::bitset<128> held_, taken_;
  std::weak_ptr<const Song> version_;
  PadSource source_ = PadSource::Personal;
  PadLayout layout_{}, pending_{};
  ChordPads bank_{};
  std::array<Voiced, kChordPadCount> voices_;
  std::vector<int> previous_;
  std::vector<Voiced> draft_;
  int maxVoices_ = 0;

  void refresh(Context& c, bool force = false);
  void setLive(Context& c, bool enabled);
  void startLearn(Context& c, bool many);
  void endLearn(Context& c, bool commit);
  void hear(Context& c);
  void append(Context& c);
  void save(Context& c, PadLayout personal, const std::string& label, bool show = true);
  void fill(Context& c);
  void setPitch(Context& c);
  void changePage(Context& c, int direction, bool cycle);
  void movePad(Context& c, int direction);
  ftxui::Element tile(Context& c, int index, int width, int height);
};
}  // namespace ion::ui
