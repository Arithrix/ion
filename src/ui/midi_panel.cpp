#include "ui/midi_panel.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
auto character(char k) {
  return Event::Character(k);
}
int wrap(int n, int size) {
  return (n + size) % size;
}
auto show(int n) {
  return std::to_string(n);
}
const char* clockLabel(ClockSend mode) {
  return mode == ClockSend::Off ? "Off" : mode == ClockSend::Transport ? "Run" : "Pulse";
}
auto portDescription(AlsaSeqOutput* port) {
  if (!port) return std::string("Disabled for this run");
  if (!port->open()) return std::string("Closed · e opens a virtual port · d selects a destination");
  const auto name = port->destination().empty() ? "Virtual" : port->destination();
  return port->address() + "  →  " + name;
}
Element box(std::string label, int width, Color col) {
  return text(" " + fit(label, std::max(0, width - 1))) | size(WIDTH, EQUAL, width) | color(col);
}
}  // namespace
void MidiPanel::open(Context& c, AlsaSeqOutput* port) {
  c.session.cancelLearn();
  port_ = port;
  notice_.clear();
  page_ = Page::Routing;
  field_ = slot_ = 0;
  entering_ = jump = false;
}

void MidiPanel::destinations() {
  if (!port_) {
    notice_ = "MIDI disabled · start without --no-midi to connect";
    return;
  }
  if (port_->open()) {
    notice_ = "e closes the current port before switching devices";
    return;
  }
  notice_.clear();
  page_ = Page::Devices;
  outputs_ = AlsaSeqOutput::listOutputs(notice_);
  device_ = 0;
}
void MidiPanel::listen(Context&, bool virtualOnly) {
  if (!port_) {
    notice_ = "MIDI disabled · start without --no-midi to connect";
    return;
  }
  if (port_->open()) {
    port_->stop();
    notice_ = "Output disconnected · song routes kept";
    return;
  }
  const auto address = virtualOnly || !device_ ? "" : outputs_[device_ - 1].address();
  if (!port_->start(address, notice_)) return;
  page_ = Page::Routing;
  notice_ = address.empty() ? "Connect ion out to a destination in your patchbay" : "Output connected";
}
void MidiPanel::select(Context& c, int index, int field) {
  if (entering_) return;
  if (page_ == Page::Routing)
    c.track = std::clamp(index, 0, c.session.trackCount() - 1);
  else if (page_ == Page::Controllers)
    slot_ = std::clamp(index, 0, kMidiOutSlots - 1);
  else if (page_ == Page::Devices)
    device_ = std::clamp(index, 0, static_cast<int>(outputs_.size()));
  field_ = field;
  notice_.clear();
}
bool MidiPanel::set(Context& c, MidiRouting settings) {
  if (auto error = midiRoutingError(settings)) {
    notice_ = error;
    return false;
  }
  if (c.session.song().midiOut == settings) return true;
  auto next = c.session.song();
  next.midiOut = settings;
  std::string error;
  if (!c.session.setSong(std::move(next), "MIDI output", error)) {
    notice_ = error;
    return false;
  }
  return true;
}
int MidiPanel::current(const Context& c) const {
  const auto& route = c.session.song().midiOut.tracks[c.track];
  if (page_ == Page::Controllers) {
    if (!field_) return route.cc[slot_];
    return static_cast<int>(std::lround(c.session.param(midiOutputRef(c.track, slot_))));
  }
  switch (field_) {
    case 0:
      return route.channel;
    case 1:
      return route.transpose;
    case 2:
      return route.program;
    case 3:
      return route.thru;
    default:
      return !route.notesOnly;
  }
}

void MidiPanel::assign(Context& c, int value) {
  auto out = c.session.song().midiOut;
  auto& route = out.tracks[c.track];
  if (page_ == Page::Controllers) {
    if (field_) {
      if (value < 0 || value > 127) {
        notice_ = "Knob range 0..127";
        return;
      }
      c.session.setParam(midiOutputRef(c.track, slot_), static_cast<float>(value));
      return;
    }
    if (!validOutgoingCC(value)) {
      notice_ = "CC 2–63, 65–119 or 0 to disconnect";
      return;
    }
    route.cc[slot_] = static_cast<uint8_t>(value);
  } else {
    switch (field_) {
      case 0:
        if (value < 0 || value > 16) {
          notice_ = "Output channel 1–16 or 0 to disconnect";
          return;
        }
        route.channel = static_cast<uint8_t>(value);
        break;
      case 1:
        if (value < -48 || value > 48) {
          notice_ = "Transpose −48 to +48 semitones";
          return;
        }
        route.transpose = static_cast<int8_t>(value);
        break;
      case 2:
        if (value < 0 || value > 128) {
          notice_ = "Program 1–128 or 0 for unchanged";
          return;
        }
        route.program = static_cast<uint8_t>(value);
        break;
      case 3:
        route.thru = value != 0;
        break;
      default:
        route.notesOnly = value == 0;
        break;
    }
  }
  set(c, out);
}
void MidiPanel::changeBy(Context& c, int delta) {
  auto n = current(c);
  auto& settings = c.session.song().midiOut;
  if (page_ == Page::Routing && field_ >= 3) {
    assign(c, !n);
    return;
  }
  if (!field_) {
    const bool cc = page_ == Page::Controllers;
    const auto& values = settings.tracks[c.track].cc;
    auto free = [&](int value) {
      if (cc) return validOutgoingCC(value) && std::find(values.begin(), values.end(), value) == values.end();
      return std::none_of(settings.tracks.begin(), settings.tracks.end(), [&](auto& r) { return value == r.channel; });
    };
    int step = delta < 0 ? -1 : 1;
    for (int i = n + step; i >= 0 && i <= (cc ? 119 : 16); i += step) {
      if (!i || free(i)) {
        assign(c, i);
        return;
      }
    }
  } else if (page_ == Page::Routing && field_ == 1)
    assign(c, std::clamp(n + delta, -48, 48));
  else
    assign(c, std::clamp(n + delta, 0, page_ == Page::Controllers ? 127 : 128));
}
void MidiPanel::activate(Context& c) {
  if (page_ == Page::Routing && field_ == 0) {
    if (current(c))
      assign(c, 0);
    else {
      auto free = c.session.track(c.track).channel + 1;
      for (const auto& route : c.session.song().midiOut.tracks)
        if (route.channel == free) {
          changeBy(c, 1);
          return;
        }
      assign(c, free);
    }
  } else if (page_ == Page::Routing && field_ >= 3)
    assign(c, !current(c));
  else {
    entering_ = true;
    text_.clear();
  }
}
bool MidiPanel::handle(Context& c, const Event& e) {
  auto key = [&](char k) { return e == character(k); };
  auto& session = c.session;
  if (entering_) {
    if (e == Event::Escape || e == Event::Return) {
      entering_ = false;
      if (e == Event::Return && !text_.empty() && text_ != "-") {
        int n = 0;
        auto result = std::from_chars(text_.data(), text_.data() + text_.size(), n);
        if (result.ec == std::errc()) assign(c, n);
      }
    } else if (e == Event::Backspace || e == Event::CtrlU) {
      if (e == Event::CtrlU)
        text_.clear();
      else if (!text_.empty())
        text_.pop_back();
    } else if (e.is_character() && e.character().size() == 1 && text_.size() < 4) {
      char ch = e.character().front();
      if ((ch >= '0' && ch <= '9') || (ch == '-' && text_.empty())) text_ += ch;
    }
    return true;
  }
  if (e == Event::Escape && session.learning()) {
    session.cancelLearn();
    return true;
  }
  if (page_ == Page::Help) {
    if (e == Event::Escape || key('?') || e == Event::Return) page_ = Page::Routing;
    return true;
  }
  if (e == Event::Escape || key('q') || e == Event::CtrlO) {
    session.cancelLearn();
    if (page_ == Page::Routing || e == Event::CtrlO) return false;
    page_ = Page::Routing;
    field_ = 0;
    notice_.clear();
    return true;
  }
  notice_.clear();
  if (page_ == Page::Devices) {
    if (key('r')) destinations();
    if (e == Event::ArrowUp || e == Event::ArrowDown) select(c, device_ + (e == Event::ArrowDown ? 1 : -1), 0);
    if (e == Event::Return) listen(c, false);
    return true;
  }
  if (e == Event::F5)
    session.play();
  else if (e == Event::F6 || e == Event::F7)
    playCursor(c, e == Event::F6 ? LoopMode::Once : LoopMode::Pattern);
  else if (key('p')) {
    session.panic();
    notice_ = "Panic · stopped and released notes";
  } else if (key('e'))
    listen(c, true);
  else if (key('d'))
    destinations();
  else if (key('?')) {
    page_ = Page::Help;
    field_ = 0;
  } else if (key('o')) {
    page_ = page_ == Page::Routing ? Page::Controllers : Page::Routing;
    field_ = 0;
  } else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '8')
    c.track = e.character()[0] - '1';
  else if (e == Event::ArrowDown || e == Event::ArrowUp || e == Event::Home || e == Event::End) {
    int index = page_ == Page::Routing ? c.track : slot_;
    int n = page_ == Page::Routing ? c.session.trackCount() : kMidiOutSlots;
    select(c, e == Event::Home ? 0 : e == Event::End ? n - 1 : wrap(index + (e == Event::ArrowUp ? -1 : 1), n), field_);
  } else if (e == Event::Tab || e == Event::TabReverse)
    field_ = wrap(field_ + (e == Event::Tab ? 1 : -1), page_ == Page::Routing ? 5 : 2);
  else if (e == Event::ArrowLeft || key('-') || e == Event::ArrowRight || key('+') || key('='))
    changeBy(c, e == Event::ArrowLeft || key('-') ? -1 : 1);
  else if (e == Event::ArrowLeftCtrl || e == Event::ArrowRightCtrl)
    changeBy(c, e == Event::ArrowLeftCtrl ? -8 : 8);
  else if (e == Event::Delete || e == Event::Backspace)
    assign(c, page_ == Page::Routing && field_ == 4);
  else if (e == Event::Return)
    activate(c);
  else if (key('n') && (page_ == Page::Controllers || field_ < 3)) {
    entering_ = true;
    text_.clear();
  } else if (key('u') || key('U') || key('l')) {
    if (page_ != Page::Controllers) {
      notice_ = "o opens output controls first";
      return true;
    }
    auto ref = midiOutputRef(c.track, slot_);
    if (key('l')) {
      if (session.learning())
        session.cancelLearn();
      else
        session.learn(ref);
    } else {
      session.cancelLearn();
      c.cursor.automationKey = session.paramKey(ref);
      jump = true;
      return false;
    }
  } else if (key('a') || key('c') || key('[') || key(']') || key('{') || key('}')) {
    auto out = session.song().midiOut;
    if (key('a'))
      out.audition = !out.audition;
    else if (key('c'))
      out.clock = static_cast<ClockSend>(wrap(static_cast<int>(out.clock) + 1, 3));
    else
      out.delayMs = static_cast<uint8_t>(std::clamp(out.delayMs + (key(']')   ? 1
                                                                   : key('[') ? -1
                                                                   : key('{') ? -10
                                                                              : 10),
                                                    0, 200));
    set(c, out);
  }
  return true;
}

Hints MidiPanel::hints() const {
  if (entering_) return {{"⏎", "Set number"}, {"Esc", "Cancel"}};
  if (page_ == Page::Help) return {{"Esc", "Return"}};
  if (page_ == Page::Devices) return {{"↑↓", "Port"}, {"⏎", "Connect"}, {"r", "Refresh"}, {"Esc", "Cancel"}};
  Hints result = {{"↑↓", "Row"}, {"Tab", "Field"}, {"←→", "Change"}, {"⏎", "Set"}};
  if (page_ == Page::Controllers)
    result.insert(result.end(), {{"u", "Lane"}, {"l", "Learn"}, {"o", "Routes"}});
  else
    result.insert(result.end(), {{"o", "Knobs"}, {"d", "Ports"}, {"n", "Number"}});
  result.insert(result.end(), {{"?", "Help"}, {"Esc", "Back"}, {"p", "Panic"}, {"^S", "Save"}});
  return result;
}

std::string MidiPanel::explain(const Context& c) const {
  if (entering_) return "Number  " + text_ + "▏  ·  Enter to set";
  if (!notice_.empty()) return notice_;
  if (c.session.learning()) return "Move a CC on your controller · Esc cancels";
  if (page_ == Page::Controllers) {
    auto ref = midiOutputRef(c.track, slot_);
    auto number = c.session.song().midiOut.tracks[c.track].cc[slot_];
    return c.session.paramKey(ref) + (number ? " → CC " + show(number) : " · unassigned") +
           (field_ ? "   ·  u Lane  l Learn" : "   ·  Enter CC 2–63 or 65–119");
  }
  switch (field_) {
    case 0:
      return "Enter toggles send · n sets channel · 0 disconnects";
    case 1:
      return "Outgoing pitch only · ±48 semitones · n for exact";
    case 2:
      return "Program change on start · 1–128 · 0 leaves as is";
    case 3:
      return "Thru forwards live keys and sustain · avoid MIDI loops";
    default:
      return "Expr sends pitch bend, mod wheel and pressure";
  }
}
Element MidiPanel::cell(Context& c, int index, int column, const std::string& label, int width) {
  const bool selected = index == (page_ == Page::Routing ? c.track : slot_) && field_ == column;
  auto view = box(label, width, selected ? palette::bg : label == "—" || label == "off" ? palette::dim : palette::text);
  if (selected) view = view | bgcolor(palette::value) | bold;
  return c.value(std::move(view), [this, index, column](Context& ctx) { select(ctx, index, column); });
}
Element MidiPanel::routes(Context& c) {
  const auto& settings = c.session.song().midiOut;
  const auto& bus = c.module.midiOutput();
  const int width = std::max(10, c.width - (c.narrow() ? 44 : 63));
  auto header = [&](std::string name, int n) { return box(name, n, palette::dim); };
  Elements rows;
  Elements fields{header("#", 4),     header("Track", width), header("In", 4),   header("Out", 5),
                  header("Pitch", 7), header("Prog", 6),      header("Thru", 6), header("Expr", 6)};
  if (!c.narrow()) {
    fields.push_back(header("CCs", 5));
    fields.push_back(header("Sent notes", 12));
  }
  rows.push_back(hbox(std::move(fields)));
  for (int t = 0; t < c.session.trackCount(); ++t) {
    const auto& track = c.session.track(t);
    const auto& send = settings.tracks[t];
    const int channel = send.channel;
    bool selected = t == c.track;
    auto ink = selected ? palette::accent : channel ? palette::green : palette::dim;
    auto name = trackLabel(c, t);
    if (name == "Empty" && channel) name = "Out only";
    auto first = hbox({box((selected ? "›" : " ") + show(t + 1), 4, ink), box(name, width, ink),
                       box(show(track.channel + 1), 4, palette::lilac)});
    auto input = c.item(std::move(first), [this, t](Context& ctx) { select(ctx, t, 0); });
    Elements cells{input,
                   cell(c, t, 0, channel ? show(channel) : "off", 5),
                   cell(c, t, 1, (send.transpose > 0 ? "+" : "") + show(send.transpose), 7),
                   cell(c, t, 2, send.program ? show(send.program) : "—", 6),
                   cell(c, t, 3, send.thru ? "on" : "off", 6),
                   cell(c, t, 4, send.notesOnly ? "off" : "on", 6)};
    if (!c.narrow()) {
      int used = static_cast<int>(std::count_if(send.cc.begin(), send.cc.end(), [](int cc) { return cc != 0; }));
      cells.push_back(box(show(used), 5, used ? palette::value : palette::dim));
      cells.push_back(box(channel ? std::to_string(bus.activity(t)) : "—", 12, palette::dim));
    }
    cells.push_back(filler());
    auto line = hbox(std::move(cells));
    rows.push_back(selected ? line | bgcolor(palette::raised) : line);
  }
  rows.push_back(filler());
  if (c.height >= 26) {
    rows.push_back(text(" Select with 1–8 · Tab changes columns · Enter switches or edits") | color(palette::dim));
    if (c.width >= 80)
      rows.push_back(text(" In follows the track's channel on T · Out and program numbers start at 1") |
                     color(palette::dim));
  }
  return pane("Routes  ·  T" + show(c.track + 1), vbox(std::move(rows)), palette::value) | flex;
}

Element MidiPanel::knobs(Context& c) {
  const auto& send = c.session.song().midiOut.tracks[c.track];
  auto maps = c.session.ccMappings();
  const auto w = std::clamp(c.width - 44, 8, 50);
  Elements rows{hbox({box("Slot", 9, palette::dim), box("CC", 7, palette::dim), box("Value", 7, palette::dim),
                      box("Level", w + 1, palette::dim), box("Input", 14, palette::dim)})};
  for (int i = 0; i < kMidiOutSlots; ++i) {
    auto ref = midiOutputRef(c.track, i);
    auto cc = send.cc[i];
    int value = static_cast<int>(std::lround(c.session.param(ref)));
    const auto learned =
        std::find_if(maps.begin(), maps.end(), [&](const auto& item) { return item.mapping.target == ref; });
    const auto source = learned == maps.end() ? "l Learn" : "CC " + show(learned->mapping.cc);
    auto level = std::min(w, (value * w + 63) / 127);
    std::string bar;
    for (int j = 0; j < w; ++j) bar += j < level ? "━" : "·";
    auto line = hbox(
        {c.item(box("Out " + show(i + 1), 9, i == slot_ ? palette::accent : palette::dim),
                [this, i](Context& ctx) { select(ctx, i, 0); }),
         cell(c, i, 0, cc ? show(cc) : "off", 7), cell(c, i, 1, show(value), 7),
         c.value(box(bar, w + 1, cc ? palette::green : palette::dim), [this, i](Context& ctx) { select(ctx, i, 1); }),
         box(source, 14, learned == maps.end() ? palette::dim : palette::lilac), filler()});
    rows.push_back(i == slot_ ? line | bgcolor(palette::raised) : line);
  }
  rows.push_back(filler());
  if (c.height >= 26) rows.push_back(text(" u  Open automation  ·  l  Learn a hardware knob") | color(palette::dim));
  auto channel = send.channel ? "  →  Ch " + show(send.channel) : "  ·  route off";
  return pane("Controls  ·  T" + show(c.track + 1) + channel, vbox(std::move(rows)), palette::value) | flex;
}

Element MidiPanel::devices(Context& c) {
  Elements rows;
  int n = 1 + static_cast<int>(outputs_.size()), limit = std::max(1, c.height - 11);
  int first = std::clamp(device_ - limit / 2, 0, std::max(0, n - limit));
  for (int i = first; i < std::min(n, first + limit); i++) {
    auto name =
        i == 0 ? "Virtual output · connect in your patchbay" : outputs_[i - 1].address() + "   " + outputs_[i - 1].name;
    auto row = box(name, c.width - 3, i == device_ ? palette::bg : palette::text);
    if (i == device_) row = row | bgcolor(palette::green) | bold;
    rows.push_back(c.item(std::move(row), [this, i](Context& ctx) { select(ctx, i, 0); }));
  }
  rows.push_back(filler());
  rows.push_back(text(" Connections last for this session only") | color(palette::dim));
  return vbox(
      {studioBar(c, "MIDI OUT"), pane("Destination", vbox(std::move(rows)), palette::green) | flex,
       text(" " + fit(notice_.empty() ? "r rescans ALSA devices" : notice_, c.width - 2)) | color(palette::accent)});
}

Element MidiPanel::help(Context& c) {
  Elements rows;
  auto add = [&](std::string keys, std::string title) {
    rows.push_back(hbox({box(keys, 12, palette::value), box(title, c.width - 16, palette::text)}));
  };
  add("e   d", "Open virtual output or choose an ALSA port");
  add("e   p", "Disconnect or send panic");
  add("↑ ↓   1–8", "Select track · empty strips can send MIDI");
  add("Tab  ⇧Tab", "Change field · arrows adjust");
  add("Enter   n", "Toggle route or edit · n exact value");
  add("Del", "Reset field · one output channel per track");
  add("a", "Include chord, pad and tracker previews");
  add("c", "Clock off, pulse or Run with start/stop");
  add("F10", "Follow input on main screen · no clock echo");
  add("[ ]   { }", "MIDI output delay ±1 or 10 ms");
  add("o", "Knobs · Tab between CC and value");
  add("l   u", "Map an input CC or automate a knob");
  add("Thru", "Send keys and sustain from input channel");
  add("Expr", "Send bend, mod wheel and pressure");
  add("^S   ^Z", "Save routing with song · undo");
  rows.push_back(filler());
  return pane("MIDI output  ·  ? to return", vbox(std::move(rows)), palette::accent) | flex;
}
Element MidiPanel::render(Context& c) {
  if (page_ == Page::Devices) return devices(c);
  if (page_ == Page::Help) return help(c);
  const auto& settings = c.session.song().midiOut;
  const auto active = port_ && port_->open();
  const auto connected = active ? port_->subscribers() : 0;
  auto btn = [&](std::string key, Color col, char action) {
    return c.button(text(key) | color(col), character(action));
  };
  auto status = hbox(
      {btn(active ? " e Close " : " e Open ", active ? palette::record : palette::green, 'e'),
       btn("d Ports  ", palette::value, 'd'),
       text(fit(portDescription(port_), c.width - (active ? 35 : 20))) | color(active ? palette::text : palette::dim),
       filler(),
       text(active ? show(connected) + " connected " : "") | color(connected ? palette::green : palette::accent)});
  auto clock = std::string(" c Clock ") + clockLabel(settings.clock) + "  ";
  auto actions = hbox({btn(page_ == Page::Routing ? " o Knobs  " : " o Routes ", palette::value, 'o'),
                       btn(clock, settings.clock == ClockSend::Off ? palette::dim : palette::accent, 'c'),
                       btn(std::string("a Hear ") + (settings.audition ? "on " : "off "),
                           settings.audition ? palette::green : palette::dim, 'a'),
                       filler(), btn(" [ ", palette::accent, '['),
                       text(show(settings.delayMs) + " ms") | color(palette::value), btn(" ] ", palette::accent, ']')});
  Elements lines{studioBar(c, "MIDI OUT"), status, actions, page_ == Page::Routing ? routes(c) : knobs(c)};
  auto& bus = c.module.midiOutput();
  if (c.height >= 23) {
    auto hint = active ? " Sent " + std::to_string(port_->sent()) + "  ·  Device errors " +
                             std::to_string(port_->errors()) + "  ·  Full " + std::to_string(bus.overflows()) +
                             "  ·  Range " + std::to_string(bus.clipped())
                       : " Routing saves with the song · the port closes on exit";
    if (c.session.followsClock()) hint = " External sync armed · no clock echo";
    lines.push_back(text(fit(hint, c.width - 1)) | color(active && port_->errors() ? palette::record : palette::dim));
  }
  lines.push_back(text(" " + fit(explain(c), c.width - 2)) |
                  color(entering_ || !notice_.empty() ? palette::accent : palette::text));
  return vbox(std::move(lines));
}
}  // namespace ion::ui
