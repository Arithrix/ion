#include "ui/spectrum_panel.h"

#include <algorithm>
#include <cmath>
#include <ftxui/dom/canvas.hpp>

#include "engine/channel_eq.h"
#include "ui/eq_bands.h"
#include "ui/routing_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr std::array<const char*, 6> names{"HP", "Low shelf", "Bell 1", "Bell 2", "High shelf", "LP"};
constexpr std::array<const char*, 3> points{"Pre EQ", "Post EQ", "Output"};
constexpr std::array<const char*, 5> channels{"Stereo", "Mid", "Side", "Left", "Right"};
constexpr std::array<int, kScopeCount> order{0,
                                             1,
                                             2,
                                             3,
                                             4,
                                             5,
                                             6,
                                             7,
                                             kDelayScope,
                                             kReverbScope,
                                             kMasterScope,
                                             kFirstGroup,
                                             kFirstGroup + 1,
                                             kFirstGroup + 2,
                                             kFirstGroup + 3};
constexpr double range = 18;
int cycle(int x, int size) {
  return (x % size + size) % size;
}
std::string pointName(SpectrumPoint point) {
  return points[static_cast<int>(point)];
}
std::string level(double db) {
  return db <= -144 ? "—" : decimal(db, 1);
}
std::string label(double hz) {
  if (hz >= 1000) return decimal(hz / 1000., 2) + " kHz";
  return decimal(hz, 1) + " Hz";
}
auto key(char k) {
  return Event::Character(k);
}
double frequency(double unit) {
  return 20 * std::pow(1000., std::clamp(unit, 0., 1.));
}
double fraction(double hz) {
  return std::clamp(std::log(std::max(20., hz) / 20.) / std::log(1000.), 0., 1.);
}
bool gainBand(int index) {
  return index > 0 && index < 5;
}
int nearest(double x) {
  return static_cast<int>(std::lround(x));
}
}  // namespace

ParamRef SpectrumPanel::ref(int index) const {
  return {static_cast<uint8_t>(scope_), static_cast<uint16_t>(index)};
}
ParamRef SpectrumPanel::focused() const {
  return ref(fieldParam(kBands[band_], field_));
}
void SpectrumPanel::clearTrace() {
  peaks_.clear();
  trace_.clear();
}
void SpectrumPanel::select(Context& c, int scope) {
  scope_ = scope;
  if (scope_ < kTrackCount) c.track = scope_;
  c.module.spectrum().listen(scope_, point_);
  if (!window_) window_ = std::make_unique<SpectrumWindow>();
  window_->clear();
  drag_ = {};
  frozen_ = false;
  clearTrace();
}
void SpectrumPanel::selectBand(int band) {
  band_ = cycle(band, 6);
  if (fieldParam(kBands[band_], field_) < 0) field_ = 1;
  probe_ = 0;
  drag_ = {};
}
void SpectrumPanel::sync(Context& c) {
  if (generation_ == c.session.projectGeneration()) return;
  generation_ = c.session.projectGeneration();
  pinned_.reset();
  pinnedName_.clear();
  probe_ = 0;
  if (open_) select(c, scope_);
}
void SpectrumPanel::leave(Context& c) {
  if (!open_) return;
  c.module.spectrum().stop();
  window_.reset();
  clearTrace();
  open_ = frozen_ = false;
  drag_ = {};
}
bool SpectrumPanel::handle(Context& c, const Event& e, int initialScope, int initialBand) {
  if (!open_) {
    if (e != key('z')) return false;
    sync(c);
    select(c, initialScope);
    selectBand(initialBand);
    open_ = true;
    return true;
  }
  sync(c);
  auto& session = c.session;
  const auto& b = kBands[band_];
  auto change = [&](int field, int direction, bool coarse) {
    const int id = fieldParam(b, field);
    if (id < 0) {
      c.flash = "This filter has no " + std::string(field == 3 ? "Q control" : "gain control");
      return;
    }
    field_ = field;
    probe_ = 0;
    session.nudgeParam(ref(id), direction, coarse);
  };
  if (e == key('z') || e == Event::Escape) {
    leave(c);
  } else if (e == Event::Tab || e == Event::TabReverse) {
    const int current = static_cast<int>(std::find(order.begin(), order.end(), scope_) - order.begin());
    select(c, order[cycle(current + (e == Event::Tab ? 1 : -1), kScopeCount)]);
  } else if (e == key('0')) {
    select(c, kMasterScope);
  } else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '8') {
    select(c, e.character()[0] - '1');
  } else if (e == key('[') || e == key(']')) {
    selectBand(band_ + (e == key(']') ? 1 : -1));
  } else if (e == key('t')) {
    point_ = static_cast<SpectrumPoint>((static_cast<int>(point_) + 1) % 3);
    select(c, scope_);
  } else if (e == key('c')) {
    channel_ = static_cast<SpectrumChannel>((static_cast<int>(channel_) + 1) % 5);
    clearTrace();
  } else if (e == key('f')) {
    if (frozen_)
      select(c, scope_);
    else if (window_->buffered() == kSpectrumSize) {
      frozen_ = true;
      c.module.spectrum().stop();
    } else
      c.flash = "Waiting for a complete spectrum window";
  } else if (e == key('n')) {
    if (window_->buffered() == kSpectrumSize) {
      pinned_ = std::make_unique<SpectrumBins>(window_->bins());
      pinnedName_ = groupName(c.session, scope_) + " · " + pointName(point_);
      c.flash = "Pinned " + pinnedName_ + " · change strip or tap to compare";
    } else
      c.flash = "Waiting for audio · F5 starts playback";
  } else if (e == key('x')) {
    pinned_.reset();
    pinnedName_.clear();
  } else if (e == key('h')) {
    showPeaks_ = !showPeaks_;
    peaks_.clear();
  } else if (e == key('r')) {
    probe_ = 0;
    clearTrace();
  } else if (e == key('b')) {
    session.nudgeParam(ref(kEqBypass), 1, false);
  } else if (e == key('e')) {
    change(0, 1, false);
  } else if (e == key('d')) {
    session.setParam(focused(), session.paramInfo(focused())->def);
  } else if (e == key('.')) {
    do field_ = (field_ + 1) % 4;
    while (fieldParam(b, field_) < 0);
  } else if (e == key('o')) {
    const auto peak = spectrumPeak(window_->bins(), channel_);
    const double hz = probe_ ? probe_ : peak.hz;
    if (hz) {
      field_ = 1;
      const auto& info = *session.paramInfo(focused());
      session.setParam(focused(), std::clamp(static_cast<float>(hz), info.min, info.max));
      probe_ = 0;
      c.flash = std::string(names[band_]) + " · " + label(session.param(focused()));
    } else
      c.flash = "No signal peak · click the plot to choose a frequency";
  } else if (e == Event::Return) {
    const auto control = focused();
    const auto& info = *session.paramInfo(control);
    if (info.curve == Curve::Toggle || info.curve == Curve::Choice)
      session.nudgeParam(control, 1, false);
    else
      promptNumber(c, session.paramLabel(control), session.param(control), info.min, info.max,
                   [control](Context& ctx, double value) { ctx.session.setParam(control, static_cast<float>(value)); });
  } else if (e == key('+') || e == key('=') || e == key('-') || e == key('_')) {
    change(3, (e == key('-') || e == key('_')) ? -1 : 1, e == key('+') || e == key('_'));
  } else if (e == Event::ArrowUp || e == Event::ArrowDown || e == kShiftUp || e == kShiftDown ||
             e == Event::ArrowUpCtrl || e == Event::ArrowDownCtrl) {
    const bool up = e == Event::ArrowUp || e == kShiftUp || e == Event::ArrowUpCtrl;
    change(2, up ? 1 : -1, e != Event::ArrowUp && e != Event::ArrowDown);
  } else if (auto step = nudgeOf(e); step.direction) {
    change(1, step.direction, step.coarse);
  } else
    return false;
  return true;
}
Hints SpectrumPanel::hints() const {
  return {{"[ ]", "Band"},
          {"←→", "Frequency"},
          {"↑↓", "Gain / slope"},
          {"− +", "Q"},
          {"e", "Band on/off"},
          {"t", "Tap"},
          {"c", "Stereo / Mid / Side / L / R"},
          {"f", frozen_ ? "Live" : "Freeze"},
          {"n", "Pin reference"},
          {"x", "Clear reference"},
          {"h", "Peak hold"},
          {"r", "Reset graph"},
          {"o", "Tune to probe or peak"},
          {"Tab", "Next strip"},
          {"1–8", "Track"},
          {"0", "Master"},
          {".", "Next field"},
          {"⏎", "Set value"},
          {"d", "Default value"},
          {"b", "Bypass EQ"},
          {"U", "Automate field"},
          {"l", "Learn CC"},
          {"Spc", "Play"},
          {"z", "Close spectrum"},
          {"Esc", "Back"}};
}

Element SpectrumPanel::graph(Context& c, int columns, int rows, bool update) {
  const int w = 2 * columns, h = 4 * rows;
  Canvas plot(w, h);
  auto xAt = [w](double hz) { return nearest(fraction(hz) * (w - 1)); };
  auto hzAt = [w](double x) { return frequency(x / (w - 1)); };
  auto yEq = [h](double db) { return nearest(std::clamp(.5 - db / (2 * range), 0., 1.) * (h - 1)); };
  auto yPower = [h](double db) { return nearest(std::clamp((6 - db) / 96., 0., 1.) * (h - 1)); };
  std::array<float, kMixerParamCount> values{};
  for (int i = 0; i < kMixerParamCount; ++i) values[i] = c.session.param(ref(i));
  const auto stored = EqSettings::fromParams(values.data());
  const bool ready = window_->buffered() == kSpectrumSize;
  const auto active = ready ? EqSettings::fromParams(window_->params().data()) : stored;
  // Left axis is calibrated peak dBFS. Right axis is filter gain in dB.
  Elements left, right;
  for (int row = 0; row < rows; ++row) {
    std::string signal, eq;
    for (int db = 6; db >= -90; db -= rows >= 14 ? 12 : 24) {
      const int y = yPower(db);
      if (y / 4 != row) continue;
      signal = (db > 0 ? "+" : "") + std::to_string(db);
      for (int x = 0; x < w; x += 4) plot.DrawPoint(x, y, true, palette::border);
    }
    for (int db = 18; db >= -18; db -= rows >= 10 ? 6 : 9) {
      if (yEq(db) / 4 == row) eq = (db > 0 ? "+" : "") + std::to_string(db);
    }
    left.push_back(text(std::string(4 - signal.size(), ' ') + signal + " ") | color(palette::dim));
    right.push_back(text(" " + eq) | size(WIDTH, EQUAL, 5) | color(palette::lilac));
  }
  std::string ticks(static_cast<std::size_t>(columns), ' ');
  int last = -1;
  for (int hz : {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000}) {
    const int x = xAt(hz);
    auto title = hz < 1000 ? std::to_string(hz) : std::to_string(hz / 1000) + "k";
    const int pos = std::clamp(x / 2 - static_cast<int>(title.size()) / 2, 0, columns - static_cast<int>(title.size()));
    if (pos < last + 1) continue;
    ticks.replace(static_cast<std::size_t>(pos), title.size(), title);
    last = pos + static_cast<int>(title.size());
    for (int y = 0; y < h; y += 4) plot.DrawPoint(x, y, true, palette::borderSubtle);
  }
  const double hz = probe_ > 0 ? probe_ : values[kBands[band_].freq];
  for (int y = 0; y < h; y += 2) plot.DrawPoint(xAt(hz), y, true, palette::faint);
  const bool fresh = trace_.size() != static_cast<std::size_t>(w);
  if (fresh) trace_.assign(w, -144.);
  if (peaks_.size() != static_cast<std::size_t>(w)) peaks_.assign(w, -144.);
  if (ready && (fresh || update)) {
    for (int x = 0; x < w; ++x) {
      const auto db = spectrumDb(window_->bins(), channel_, hzAt(x - .5), hzAt(x + .5));
      trace_[x] = fresh ? db : std::max(db, trace_[x] - 55. * window_->elapsed());
      peaks_[x] = std::max(peaks_[x], db);
    }
  }
  auto draw = [&](auto sample, Color ink, bool signal = false) {
    int py = -1;
    for (int x = 0; x < w; ++x) {
      const auto db = sample(x);
      if (db <= -90.) {
        py = -1;
        continue;
      }
      const int y = yPower(db);
      if (signal && x % 2 == 0)
        for (int j = y + 4; j < h; j += 4) plot.DrawPoint(x, j, true, Color::RGB(37, 68, 81));
      if (py >= 0)
        plot.DrawPointLine(x - 1, py, x, y, ink);
      else
        plot.DrawPoint(x, y, true, ink);
      py = y;
    }
  };
  if (showPeaks_) draw([&](int x) { return peaks_[x]; }, palette::faint);
  if (pinned_) draw([&](int x) { return spectrumDb(*pinned_, channel_, hzAt(x - .5), hzAt(x + .5)); }, palette::green);
  if (ready) draw([&](int x) { return trace_[x]; }, palette::value, true);
  int previous = -1;
  bool automated = false;
  for (int x = 0; x < w; ++x) {
    const double f = hzAt(x);
    const int y = yEq(eqResponseDb(stored, f, kSampleRate));
    const int actual = yEq(eqResponseDb(active, f, kSampleRate));
    const auto curve = stored.bypass ? palette::faint : palette::lilac;
    if (previous >= 0) plot.DrawPointLine(x - 1, previous, x, y, curve);
    if (!frozen_ && actual != y) {
      if (x % 2 == 0) plot.DrawPoint(x, actual, true, palette::accent);
      automated = true;
    }
    previous = y;
  }
  std::array<int, 6> xs{}, ys{};
  // Draw the active handle last, including when two bands overlap.
  for (int k = 1; k <= 6; ++k) {
    const auto index = cycle(band_ + k, 6);
    const auto& b = kBands[index];
    const auto x = xAt(values[b.freq]), y = yEq(gainBand(index) ? values[b.gain] : -3.);
    xs[index] = x / 2;
    ys[index] = y / 4;
    const bool on = values[b.on] > .5f;
    const Color ink = band_ == index ? palette::accent : on ? palette::text : palette::dim;
    plot.DrawText(x, y, band_ == index ? "◆" : on ? "●" : "○", ink);
  }
  Hit hit;
  hit.wheel = Hit::Wheel::None;
  hit.open.reset();
  hit.at = [this, xs, ys, hzAt](Context& ctx, int x, int y) {
    int best = 6;
    int index = -1;
    for (int k = 0; k < 6; ++k) {
      int i = cycle(band_ + k, 6);
      int score = std::abs(xs[i] - x) + 3 * std::abs(ys[i] - y);
      if (score < best && std::abs(xs[i] - x) <= 2) {
        best = score;
        index = i;
      }
    }
    drag_ = {};
    if (index < 0) {
      probe_ = hzAt(x * 2 + .5);
      return;
    }
    selectBand(index);
    field_ = 1;
    const auto& b = kBands[index];
    drag_ = {x,
             y,
             index,
             ctx.session.param(ref(b.freq)),
             gainBand(index) ? ctx.session.param(ref(b.gain)) : 0.f,
             ctx.session.newEditGroup()};
  };
  hit.stroke = [this, hzAt, w, h](Context& ctx, int x, int y) {
    if (!open_ || generation_ != ctx.session.projectGeneration()) return;
    if (drag_.band < 0 || drag_.band != band_) {
      probe_ = hzAt(x * 2 + .5);
      return;
    }
    // Use the displacement from the handle to avoid snapping a fine value
    // to the centre of a terminal cell on the first motion.
    const auto& b = kBands[band_];
    const auto& info = *ctx.session.paramInfo(ref(b.freq));
    double pos = fraction(drag_.hz) + 2. * (x - drag_.x) / (w - 1);
    const float target = x == drag_.x ? drag_.hz : static_cast<float>(frequency(pos));
    ctx.session.setParam(ref(b.freq), std::clamp(target, info.min, info.max));
    if (gainBand(band_)) {
      double gain = drag_.db + (drag_.y - y) * 8. * range / (h - 1);
      ctx.session.setParam(ref(b.gain), static_cast<float>(std::clamp(gain, -range, range)));
    }
    ctx.session.commitEdit(drag_.step);
  };
  auto body = hbox({vbox(std::move(left)), c.hit(canvas(std::move(plot)), std::move(hit)), vbox(std::move(right))});
  auto axis = hbox(
      {text("  Hz ") | color(palette::dim), text(ticks) | color(palette::dim), text("  dB ") | color(palette::lilac)});
  std::string title = "Spectrum · dBFS    /    EQ · dB";
  if (automated) title += "    /    live target · dotted";
  return pane(title, vbox({std::move(body), std::move(axis)}), palette::border);
}

Element SpectrumPanel::render(Context& c) {
  sync(c);
  const bool update = !frozen_ && window_->update(c.module.spectrum());
  const bool ready = window_->buffered() == kSpectrumSize;
  const auto peak = spectrumPeak(window_->bins(), channel_);
  const auto& band = kBands[band_];
  const bool bypass = c.session.param(ref(kEqBypass)) >= .5f;
  const bool on = c.session.param(ref(band.on)) >= .5f;
  auto button = [&](char k, std::string name, Color ink, bool filled = false) {
    return c.button(badge(name, ink, filled), key(k));
  };
  auto scope = groupName(c.session, scope_);
  if (scope_ < kTrackCount && c.width >= 98) scope += " · " + fit(c.session.song().names[scope_], 16);
  auto source = c.button(badge(scope, palette::accent, true), Event::Tab);
  Elements top = {source,
                  text(" "),
                  button('t', "t " + pointName(point_), palette::text),
                  text(" "),
                  button('c', "c " + std::string(channels[static_cast<int>(channel_)]), palette::value),
                  filler(),
                  button('h', "h Peak", showPeaks_ ? palette::text : palette::dim, showPeaks_),
                  text(" "),
                  button('f', frozen_ ? "f Frozen" : "f Live", frozen_ ? palette::accent : palette::green)};
  const double hz = probe_ ? probe_ : c.session.param(ref(band.freq));
  const double db = spectrumDb(window_->bins(), channel_, hz, hz);
  const auto spot = std::string(probe_ ? " Probe " : " Band ") + label(hz) + "  " + level(db) + " dBFS";
  auto strongest = peak.hz > 0 ? "Peak " + label(peak.hz) + "  " + level(peak.db) + " dBFS "
                   : ready     ? "No signal "
                               : "Waiting for signal ";
  auto readout = hbox({text(spot) | color(palette::value), filler(), text(strongest) | color(palette::text)});
  Elements tabs;
  for (int i = 0; i < 6; ++i) {
    const auto& b = kBands[i];
    auto ink = c.session.param(ref(b.on)) >= .5f ? palette::lilac : palette::dim;
    if (band_ == i) ink = palette::accent;
    tabs.push_back(c.item(badge(names[i], ink, i == band_), [this, i](Context&) { selectBand(i); }, {}, key('e')));
    tabs.push_back(filler());
  }
  tabs.push_back(button('b', bypass ? "b Bypass" : "b EQ on", bypass ? palette::record : palette::green));
  Elements fields;
  for (int i = 0; i < 4; ++i) {
    int p = fieldParam(band, i);
    if (p < 0) continue;
    const auto& info = *c.session.paramInfo(ref(p));
    std::string name = i == 0 ? "e " : i == 1 ? "Freq " : i == 2 ? (band_ ? "Gain " : "Slope ") : "Q ";
    std::string value = i == 0 ? (on ? "On" : "Off") : formatValue(info, c.session.param(ref(p)));
    auto cell = badge(name + value, field_ == i ? palette::accent : palette::text, field_ == i);
    auto focus = [this, i](Context&) { field_ = i; };
    if (i == 0)
      fields.push_back(c.button(cell, key('e'), focus));
    else if (i == 1)
      fields.push_back(c.value(cell, focus));
    else
      fields.push_back(c.item(cell, focus));
    fields.push_back(text(" "));
  }
  fields.push_back(filler());
  fields.push_back(text(" . field  ⏎ set ") | color(palette::dim));
  auto note = pinned_ ? " Reference  " + pinnedName_ + "    x clear" : " n pin reference    Drag a dot to edit EQ";
  if (window_->gaps() && !frozen_) note += "    gaps " + std::to_string(window_->gaps());
  auto bottom = hbox({text(fit(note, std::max(16, c.width - 24))) | color(pinned_ ? palette::green : palette::dim),
                      filler(), text(" o tune   z close ") | color(palette::dim)});
  return vbox({studioBar(c, "SPECTRUM"), hbox(std::move(top)),
               graph(c, std::clamp(c.width - 12, 16, 500), std::clamp(c.height - 12, 4, 80), update), readout,
               hbox(std::move(tabs)), hbox(std::move(fields)), filler(), bottom});
}

}  // namespace ion::ui
