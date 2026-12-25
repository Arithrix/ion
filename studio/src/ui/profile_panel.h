#pragma once

#include <nlohmann/json.hpp>

#include "ui/screens.h"

namespace ion::ui {
// Live in the export screen. Only an explicit pin retains a previous report.
class ProfilePanel {
 public:
  using Report = nlohmann::json;
  void refresh(const Report& report);
  void close(Context& c);
  void audition(Context& c, const Report& report, bool stale);
  bool onEvent(Context& c, const ftxui::Event& event, const Report& report, bool stale);
  ftxui::Element render(Context& c, const Report& report, bool stale);
  Hints hints() const;

 private:
  int cursor_ = 0, metric_ = 0, zoom_ = 0, first_ = 0;
  bool auditioning_ = false;
  Report pin_;
  bool aligned_ = false;
  bool find(const Report& profile, bool difference);
  int targetRow(const Report& report) const;
  ftxui::Element plot(Context& c, const Report& report);
};
}  // namespace ion::ui
