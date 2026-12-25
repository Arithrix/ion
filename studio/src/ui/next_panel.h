#pragma once

#include "studio/next_chord.h"
#include "studio/pads.h"
#include "studio/song.h"
#include "ui/screens.h"

namespace ion::ui {
class NextPanel {
 public:
  enum class Action { Stay, Close, Load, Pass };
  void open(Context& c, int slot, bool backing);
  void close(Context& c);
  void tick(Context& c);
  Action handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;
  bool capturing() const { return token_ != 0; }
  bool backing() const { return backing_; }
  int kept() const { return kept_; }
  int replacement() const { return request_.replace ? request_.index : -1; }
  const Chord& choice() const { return list_.choices.at(index_).result.chord; }

 private:
  enum class Listen { Change, Single, Draft, Original, Tone };
  bool backing_ = false;
  int index_ = 0, kept_ = -1, start_ = 0;
  uint32_t token_ = 0;
  int channel_ = -1;
  NextRequest request_;
  std::shared_ptr<const Song> version_;
  NextList list_;
  std::vector<Voiced> prospect_;
  int displayed_ = -1, tone_ = 0;
  std::string error_;
  std::vector<std::pair<int, int>> playing_;
  Listen mode_ = Listen::Change;
  void refresh(Context& c);
  void refreshPads(Context& c);
  void capture(Context& c, bool enable);
  void sync(Context& c);
  void focus(Context& c, int index, bool sound);
  void listen(Context& c, Listen part);
  void keep(Context& c);
  void position(Context& c, int index, bool replace);
  ftxui::Element draft(Context& c, int width, int height);
};
}  // namespace ion::ui
