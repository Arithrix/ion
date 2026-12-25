#pragma once

#include "studio/cue.h"
#include "ui/app.h"
#include "ui/screens.h"

namespace ion::ui {

class CuePanel {
 public:
  void open(Context& ctx);
  bool handle(Context& ctx, const ftxui::Event& e);
  ftxui::Element render(Context& ctx);
  Hints hints() const;
  std::optional<ScreenId> destination;
  bool editing() const { return field_ != Field::None; }

 private:
  enum class Field { None, Search, Marker, Task, Inbox, Title, Detail, Owner, Reply, Position };
  Field field_ = Field::None;
  std::string input_, query_, selected_, notice_, pendingDelete_;
  int page_ = 0, index_ = 0, anchor_ = 0, scroll_ = 0, recordedRow_ = 0;
  bool track_ = false, started_ = false, help_ = false, briefing_ = false;
  std::weak_ptr<const Song> seen_;
  std::vector<int> rows_;
  void refresh(Context& ctx, bool force = false);
  void choose(Context& ctx, int i);
  const Cue* current(Context& ctx) const;
  int focus(Context& ctx) const;
  void prompt(Context& ctx, Field field, std::string initial = {});
  void submit(Context& ctx);
  void edit(Context& ctx, Cue cue, const std::string& label, bool erase = false);
  void add(Context& ctx, std::string title, bool task, int row);
  void play(Context& ctx, bool loop);
  void seek(Context& ctx, int row);
  std::string promptLabel() const;
};
}  // namespace ion::ui
