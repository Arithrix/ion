#pragma once
#include <chrono>
#include <map>
#include <optional>

#include "project/media.h"
#include "ui/screens.h"

namespace ion::ui {
// A temporary list of replacements. The containing browser keeps the
// underlying index immutable until this panel returns.
class RepairPanel {
 public:
  void open(Context& c, std::span<const SampleEntry> rows, const std::string& focus);
  void tick(Context& c, bool settle = false);
  enum class Result { Stay, Browser, Applied };
  Result handle(Context& c, const ftxui::Event& event);
  ftxui::Element render(Context& c);
  Hints hints() const;

 private:
  struct Change {
    int index;
    int uses;
    std::string to;
    bool shortWindow;
  };
  enum class Mode { Files, Query, Review, Discard };
  const MediaAsset* current() const;
  void refresh(Context& c, const std::string& focus);
  void filter(Context& c, const std::string& focus);
  void select(Context& c, int pos);
  void find(Context& c);
  void choose(Context& c, int pos);
  void stage(Context& c, const MediaAsset& a, const MediaMatch& match);
  void unique(Context& c);
  bool apply(Context& c);
  ftxui::Element review(Context& c);
  ftxui::Element references(Context& c, int width);
  ftxui::Element replacements(Context& c, int width);
  std::span<const SampleEntry> rows_;
  std::optional<MediaMatches> index_;
  std::vector<MediaAsset> files_;
  std::vector<int> visible_;
  std::vector<MediaMatch> candidates_;
  std::map<std::string, Change> staged_;
  std::string query_, savedQuery_, message_;
  std::chrono::steady_clock::time_point lastKey_;
  Mode mode_ = Mode::Files;
  int selected_ = 0, match_ = 0, use_ = 0, review_ = 0, missing_ = 0;
  bool onlyBroken_ = true, loading_ = false, pending_ = false;
};
}  // namespace ion::ui
