#pragma once

#include <chrono>
#include <future>

#include "library/sample_index.h"
#include "ui/repair_panel.h"
#include "ui/screens.h"

namespace ion::ui {
class SamplePanel {
 public:
  ~SamplePanel();
  void open(Context& c, bool forClips, const std::string& repairFile = {});
  void tick(Context& c, bool visible);
  bool busy() const { return task_.valid(); }
  bool active() const { return busy() || pending_ || repairing_; }
  void settle(Context& c);
  bool handle(Context& c, const ftxui::Event& event);
  ftxui::Element render(Context& c);
  Hints hints() const;
  enum class Jump { None, Instrument, Clips, Reference };
  std::filesystem::path referenceFile;
  Jump jump = Jump::None;

 private:
  RepairPanel repair_;
  std::string repairFile_;
  bool repairing_ = false, openRepair_ = false;
  void repair(Context& c);
  enum class Mode { Browse, Query, Folder, Tags, Replace, Help };
  enum class Target { Clip, SongClip, Sampler, Drums };
  struct Loaded {
    ScanReport report;
    std::vector<SampleEntry> rows;
    std::vector<int> ordering;
    SampleOrder by = SampleOrder::Name;
    std::string notice;
  };
  void read(Context& c, std::vector<std::filesystem::path> roots = {}, bool refresh = false);
  void update(Context& c, bool keep = true, bool load = true);
  void choose(Context& c, int choice, bool play = false);
  void preview(Context& c, bool play);
  void target(Context& c, int track, bool forceClip = false);
  void star(Context& c);
  void mark(Context& c);
  void type(Context& c, const ftxui::Event& e);
  bool apply(Context& c, bool confirm);
  bool close(Context& c);
  SampleEntry* selected();
  int visible(int height) const;
  ftxui::Element files(Context& c, int width);
  ftxui::Element inspector(Context& c, int width);
  ftxui::Element help(Context& c);
  std::string destination(const Context& c) const;

  std::vector<SampleEntry> rows_;
  std::vector<int> hits_;
  std::vector<int> ordering_;
  std::vector<uint16_t> sounds_;  // soundWords(rows_)
  SampleOrder by_ = SampleOrder::Name;
  bool pending_ = false;
  std::chrono::steady_clock::time_point lastKey_;
  std::vector<std::filesystem::path> marked_;
  std::filesystem::path like_;  // listed by how alike they sound to this one
  SampleFilter filter_;
  int index_ = 0, category_ = 0, track_ = 0, pad_ = 0, row_ = 0, absolute_ = 0, pattern_ = 0;
  std::string edit_, notice_, problem_, folder_;
  bool scanning_ = false, automatic_ = false;
  uint64_t generation_ = 0;
  Mode mode_ = Mode::Browse;
  Target target_ = Target::Clip;
  std::shared_ptr<ScanProgress> progress_;
  std::future<Loaded> task_;
};
}  // namespace ion::ui
