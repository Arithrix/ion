#pragma once

#include "studio/voice_leading.h"
#include "ui/screens.h"

namespace ion::ui {
class VoicePanel {
 public:
  enum class Action { Stay, Apply, Cancel, Pass };
  bool open(Context& c, int slot, bool backing);
  void close(Context& c);
  Action handle(Context& c, const ftxui::Event& e);
  ftxui::Element render(Context& c);
  Hints hints() const;
  int selected() const { return slot_; }
  bool backing() const { return backing_; }

 private:
  Harmony original_, stage_;
  std::vector<Voiced> voices_;
  RegisterPlan baseline_, keys_;
  VoiceSettings opts_;
  struct Step {
    std::vector<Chord> draft;
    int slot, voice;
  };
  std::vector<Step> undo_, redo_;
  bool backing_ = false, autoHear_ = true;
  int slot_ = 0, voice_ = 0;
  std::string info_;
  enum class Preview { Chord, Note, Pair, Loop };
  int playStart_ = 0;
  bool hearingBase_ = false;
  std::vector<int> playSlots_;
  void hear(Context& c, Preview excerpt, bool original = false);
  void select(int slot, int voice);
  void update();
  void remember(std::vector<Step>& stack);
  void revert(Context& c, bool redo);
  void commit(Context& c, Harmony next, std::string message, int focusKey = -1);
  void fit(Context& c, bool all);
  void move(Context& c, int direction, int kind);
  bool pinned(int i) const;
  ftxui::Element map(Context& c, int live);
};
}  // namespace ion::ui
