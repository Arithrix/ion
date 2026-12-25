#pragma once

#include <optional>

#include "project/session.h"
#include "ui/screens.h"

namespace ion::ui {
class PassPanel {
 public:
  bool visible() const { return page_ != Page::Closed; }
  void leave(Context& c);
  void tick(Context& c);
  bool handle(Context& c, const ftxui::Event& e);
  bool audition(Context& c);
  ftxui::Element render(Context& c);
  Hints hints(Context& c) const;

 private:
  enum class Page { Closed, Setup, Capture, Library, Comp };
  Page page_ = Page::Closed;
  uint64_t generation_ = 0;
  int start_ = 0, end_ = 1, count_ = 4, lead_ = 1, track_ = 0, field_ = 0;
  int firstDest_ = 0, destTrack_ = 0;
  int browsing_ = 0, hover_ = 0, row_ = 0, anchor_ = -1;
  bool loop_ = true, backing_ = false, replace_ = false, listenComp_ = false, waiting_ = false;
  std::vector<PassSet> files_;
  std::optional<PassSet> source_;
  CompPick picks_;
  std::vector<CompPick> undo_, redo_;
  std::optional<CompGrid> grid_;
  CompInspection state_;
  std::shared_ptr<const Song> layout_;
  int order_ = -1, repeat_ = -1;
  std::string problem_;
  SampleLoader::Ptr sample_;
  std::vector<float> peaks_;
  int visibleStart_ = 0;

  void setup(Context& c);
  void browse(Context& c);
  void open(Context& c, PassSet source, bool fresh);
  void refresh(Context& c, bool recall);
  void load(Context& c);
  void record(Context& c);
  void play(Context& c, bool comp);
  void apply(Context& c, bool overwrite);
  void choose(Context& c, int value, bool all = false);
  void edit(Context& c, CompPick p);
  void undo(Context& c, bool redo);
  void adjust(Context& c, int dir, bool coarse);
  void exact(Context& c);
  void move(int to, bool mark = false);
  int links(Context& c) const;
  int lo() const;
  int hi() const;
  ftxui::Element setupPage(Context& c);
  ftxui::Element capturePage(Context& c);
  ftxui::Element libraryPage(Context& c);
  ftxui::Element editPage(Context& c);
};
}  // namespace ion::ui
