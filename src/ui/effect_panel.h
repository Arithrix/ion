#pragma once

#include "studio/effect_preset.h"
#include "ui/screens.h"

namespace ion::ui {
class EffectPanel {
 public:
  bool visible() const { return open_; }
  void open(Context& c, int scope, int slot);
  void leave(Context& c);
  void save(Context& c, int scope, int slot);
  bool handle(Context& c, const ftxui::Event& e);
  bool sync(Context& c);
  ftxui::Element render(Context& c);
  Hints hints() const;

 private:
  void select(Context& c, int index);
  void preview(Context& c);
  void setBlend(Context& c, int percent);
  std::vector<EffectPreset> bank_;
  std::vector<int> filtered_;
  bool open_ = false;
  int scope_ = 0, slot_ = 0, index_ = 0, offset_ = 0, blend_ = 100, factorySize_ = 0, skipped_ = 0;
  uint64_t generation_ = 0;
  EffectType type_ = EffectType::None;
  std::string search_;
  void filter(Context& c, const std::string& text);
  const EffectPreset& current() const { return bank_.at(filtered_.at(index_)); }
};
}  // namespace ion::ui
