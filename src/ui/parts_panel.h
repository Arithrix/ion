#pragma once

#include <optional>

#include "studio/chord_parts.h"
#include "ui/screens.h"

namespace ion::ui {
class PartsPanel {
 public:
  enum class Action { Stay, Close, Pass };
  bool open(Context& c, int slot);
  void close(Context& c);
  void stop(Context& c);
  Action handle(Context& c, const ftxui::Event& e);
  Hints hints() const;
  ftxui::Element render(Context& c);

 private:
  struct History {
    PartPlan plan;
    int preset;
  };
  enum class Listen { Parts, Solo, Original, Slot, Backing };
  std::vector<History> undo_, redo_;
  PartPlan plan_;
  std::optional<PartScore> score_;
  std::optional<PartWrite> write_;
  std::vector<Voiced> voiced_;
  std::string notice_, problem_, placement_;
  int main_ = 0, first_ = 0, track_ = 0, field_ = 0, preset_ = 1, slot_ = 0, voice_ = 0, start_ = 0;
  bool picking_ = false, confirm_ = false, guest_ = false;
  std::bitset<kMaxPlayVoices> mask_;
  std::bitset<kMaxTracks> vacant_;
  Listen listening_ = Listen::Parts;
  void rebuild(Context& c);
  void revise(Context& c, PartPlan plan, int preset = -1);
  void usePreset(Context& c, int index);
  void adjust(Context& c, int direction, bool coarse);
  void hear(Context& c, Listen which);
  void fitTracks(Context& c);
  bool commit(Context& c);
  void pick();
  void editPicks(Context& c, const ftxui::Event& e);
  int end() const;
  int displaySlot(Context& c) const;
  std::string warning(Context& c) const;
  ftxui::Element strip(Context& c, int t, int width);
  ftxui::Element chord(Context& c, int slot, int width);
};
}  // namespace ion::ui
