#pragma once

#include "midi/alsa_seq_out.h"
#include "studio/midi_routing.h"
#include "ui/screens.h"

namespace ion::ui {
class MidiPanel {
 public:
  void open(Context& c, AlsaSeqOutput* port);
  bool handle(Context& c, const ftxui::Event& event);
  ftxui::Element render(Context& c);
  Hints hints() const;
  bool jump = false;

 private:
  enum class Page { Routing, Controllers, Devices, Help };
  void listen(Context& c, bool virtualOnly);
  void destinations();
  bool set(Context& c, MidiRouting settings);
  void assign(Context& c, int value);
  void changeBy(Context& c, int delta);
  void select(Context& c, int index, int field);
  void activate(Context& c);
  int current(const Context& c) const;
  std::string explain(const Context& c) const;
  ftxui::Element routes(Context& c);
  ftxui::Element knobs(Context& c);
  ftxui::Element devices(Context& c);
  ftxui::Element help(Context& c);
  ftxui::Element cell(Context& c, int index, int column, const std::string& label, int width);
  AlsaSeqOutput* port_ = nullptr;
  std::vector<AlsaSeqOutput::Port> outputs_;
  Page page_ = Page::Routing;
  int field_ = 0, slot_ = 0, device_ = 0, first_ = 0;
  bool entering_ = false;
  std::string text_, notice_;
};
}  // namespace ion::ui
