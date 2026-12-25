#pragma once

#include <memory>
#include <vector>

#include "studio/spectrum.h"
#include "ui/screens.h"

namespace ion::ui {
// One inspector shared by the Mixer and Bus screens. It never routes or
// changes the monitored audio. Only explicit EQ edits affect the project.
class SpectrumPanel {
 public:
  bool visible() const { return open_; }
  int scope() const { return scope_; }
  bool handle(Context& c, const ftxui::Event& e, int initialScope, int initialBand = 2);
  void leave(Context& c);
  Hints hints() const;
  ParamRef focused() const;
  ftxui::Element render(Context& c);

 private:
  bool open_ = false, frozen_ = false, showPeaks_ = false;
  int scope_ = kMasterScope, band_ = 2, field_ = 1;
  uint64_t generation_ = 0;
  SpectrumPoint point_ = SpectrumPoint::Output;
  SpectrumChannel channel_ = SpectrumChannel::Stereo;
  std::unique_ptr<SpectrumWindow> window_;
  std::unique_ptr<SpectrumBins> pinned_;
  std::string pinnedName_;
  std::vector<double> peaks_, trace_;
  double probe_ = 0;
  struct Drag {
    int x = 0, y = 0, band = -1;
    float hz = 0, db = 0;
    uint64_t step = 0;
  } drag_;
  void select(Context& c, int scope);
  void selectBand(int band);
  void sync(Context& c);
  void clearTrace();
  ParamRef ref(int index) const;
  ftxui::Element graph(Context& c, int columns, int rows, bool update);
};
}  // namespace ion::ui
