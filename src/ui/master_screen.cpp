#include <algorithm>
#include <cmath>
#include <ftxui/dom/canvas.hpp>

#include "ui/mix_panel.h"
#include "ui/reference_panel.h"
#include "ui/routing_panel.h"
#include "ui/spectrum_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
std::string loud(float n) {
  return n <= -100 ? "—" : decimal(n, 1);
}
std::string monitorName(Listen mode) {
  switch (mode) {
    case Listen::Stereo:
      return "Stereo";
    case Listen::Mono:
      return "Mono sum";
    case Listen::Side:
      return "Side";
    case Listen::Left:
      return "Left";
    case Listen::Right:
      return "Right";
  }
  return "Stereo";
}
std::string dynamics(const MasterReadings& meter) {
  const float range = meter.range.load(), tp = meter.truePeak.load(), i = meter.integrated.load();
  return " LRA " + (range < 0 ? std::string("—") : decimal(range, 1)) + " LU   PLR " +
         (tp <= 0 || i <= -100 ? std::string("—") : decimal(20.f * std::log10(tp) - i, 1)) + " dB";
}
Element historyPane(const MasterReadings& m, int width, int height, int seconds) {
  const int w = 2 * std::max(8, width - 9);
  const int lines = std::clamp(height - 11, 4, 24);
  const int h = 4 * lines;
  const int total = seconds * 10;
  const auto stamp = m.windows.load(std::memory_order_acquire);
  const int count = static_cast<int>(std::min<uint64_t>(stamp, static_cast<uint64_t>(total)));
  Canvas plot(w, h);
  auto yAt = [&](float lu) {
    return static_cast<int>(std::round((1.f - std::clamp((lu + 48.f) / 48.f, 0.f, 1.f)) * static_cast<float>(h - 1)));
  };
  Elements labels;
  int last = -1;
  for (int i = 0; i < lines; ++i) {
    auto content = std::string("     ");
    for (int db = 0; db >= -48; db -= 12) {
      int y = yAt(static_cast<float>(db));
      if (y / 4 != i) continue;
      content = (db == 0 ? "   0 " : std::string(" ") + std::to_string(db) + " ");
      for (int x = 0; x < w; x += 3) plot.DrawPoint(x, y, true, palette::border);
    }
    labels.push_back(text(content) | color(palette::dim));
  }
  for (int x = w / 4; x < w; x += std::max(1, w / 4))
    for (int y = 0; y < h; y += 4) plot.DrawPoint(x, y, true, palette::border);
  auto curve = [&](bool slow, Color ink) {
    int px = -1;
    for (int i = count - 1; i >= 0; --i) {
      int x = w - 1 - static_cast<int>(std::lround(static_cast<double>(i) * (w - 1) / (total - 1)));
      auto& sample = m.history[(stamp - 1 - static_cast<uint64_t>(i)) % MasterReadings::size];
      float lu = (slow ? sample.shortTerm : sample.momentary).load(std::memory_order_relaxed);
      if (lu <= -100) {
        px = -1;
        continue;
      }
      int y = yAt(lu);
      if (px < 0)
        plot.DrawPoint(x, y, true, ink);
      else
        plot.DrawPointLine(px, last, x, y, ink);
      px = x;
      last = y;
    }
  };
  auto integrated = m.integrated.load();
  if (integrated > -100)
    for (int x = 0; x < w; x += 2) plot.DrawPoint(x, yAt(integrated), true, palette::green);
  curve(false, palette::lilac);
  curve(true, palette::value);
  auto mark = [](std::string name, float value, Color ink) {
    return text(" " + name + " " + loud(value) + " ") | bold | color(ink);
  };
  Elements body = {
      hbox({mark("M", m.momentary.load(), palette::lilac), filler(), mark("S", m.shortTerm.load(), palette::value),
            filler(), mark("I", integrated, palette::green)}),
      hbox({vbox(std::move(labels)), canvas(std::move(plot))}),
      hbox({text("     −" + std::to_string(seconds) + " s"), filler(), text("now  ")}) | color(palette::dim),
      separator(),
      text(" Max M " + loud(m.maxMomentary.load()) + "   S " + loud(m.maxShortTerm.load()) + " LUFS") |
          color(palette::value),
      text(dynamics(m)) | color(palette::text),
      filler(),
      text(" + − zoom   h meters   r reset") | color(palette::dim)};
  return pane("Loudness · LUFS", vbox(std::move(body)), false) | flex;
}
class Master final : public Screen {
  ReferencePanel reference_;
  MixPanel mixes_;
  SpectrumPanel spectrum_;
  int scope_ = kMasterScope, row_ = 0;
  bool history_ = false;
  int seconds_ = 30;
  std::vector<ParamRef> params(Context& c) const {
    std::vector<ParamRef> refs;
    refs.reserve(24);
    auto add = [&](MixerParam index) { refs.push_back({static_cast<uint16_t>(scope_), static_cast<uint16_t>(index)}); };
    add(kTrim);
    add(kWidth);
    add(kBassMono);
    add(kBassHz);
    add(kPolarity);
    add(kDuckSource);
    add(kDuckThreshold);
    add(kDuckDepth);
    add(kDuckAttack);
    add(kDuckRelease);
    add(kFader);
    if (scope_ < kMaxTracks) add(kOutput);
    if (scope_ == kMasterScope) {
      add(kLimitCeiling);
      add(kLimitRelease);
      for (int i = 0; i < kInsertSlots; ++i)
        if (c.session.insert(scope_, i) == EffectType::Compressor) {
          refs.push_back(insertOnRef(scope_, i));
          for (int p = 0; p < Compressor::kParamCount; ++p) refs.push_back(insertParamRef(scope_, i, p));
          break;
        }
    } else
      add(kPan);
    return refs;
  }
  void select(Context& c, int scope) {
    scope_ = scope;
    if (scope_ < kMaxTracks) c.track = scope_;
    row_ = 0;
  }

 public:
  bool active() const override { return reference_.active(); }
  void tick(Context& c) override { reference_.tick(c); }
  void stopAudition(Context& c) override {
    if (reference_.visible()) reference_.stop(c);
  }
  void loadReference(Context& c, const std::string& path) override {
    spectrum_.leave(c);
    mixes_.leave(c);
    reference_.open(c, path);
  }
  void leave(Context& c) override {
    reference_.leave(c);
    spectrum_.leave(c);
    mixes_.leave(c);
    c.module.monitor().reset();
  }
  bool audition(Context& c) override { return studioSpace(c); }
  std::optional<ParamRef> focusedParam(Context& c) override {
    if (reference_.visible()) return std::nullopt;
    if (spectrum_.visible()) return spectrum_.focused();
    if (mixes_.visible()) return std::nullopt;
    auto all = params(c);
    row_ = std::min(row_, static_cast<int>(all.size()) - 1);
    return all[row_];
  }
  std::optional<int> focusedScope(Context&) override { return scope_; }
  void focusChannel(Context& c, int scope) override {
    if (scope_ != scope) select(c, scope);
  }
  bool beforeGlobal(Context& c, const Event& e) override {
    if (reference_.visible()) return reference_.handle(c, e);
    if (!mixes_.visible() && !spectrum_.visible() && e == Event::Character('j')) {
      reference_.open(c);
      return true;
    }
    if (!mixes_.visible() && (spectrum_.visible() || e == Event::Character('z'))) {
      const bool handled = spectrum_.handle(c, e, scope_);
      if (scope_ != spectrum_.scope()) select(c, spectrum_.scope());
      return handled;
    }
    if (mixes_.handle(c, e)) return true;
    if (mixes_.visible()) return false;
    if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '8') {
      select(c, e.character()[0] - '1');
      return true;
    }
    return false;
  }
  bool onEvent(Context& c, const Event& e) override {
    if (reference_.visible() || spectrum_.visible()) return false;
    if (mixes_.visible()) {
      mixes_.handle(c, e);
      return true;
    }
    auto key = [&](char k) { return e == Event::Character(k); };
    const auto ref = *focusedParam(c);
    const auto& pi = *c.session.paramInfo(ref);
    if (e == Event::ArrowUp || e == Event::ArrowDown)
      row_ = std::clamp(row_ + (e == Event::ArrowDown ? 1 : -1), 0, static_cast<int>(params(c).size()) - 1);
    else if (e == Event::Tab || e == Event::TabReverse)
      select(c, stepScope(scope_, e == Event::Tab ? 1 : -1, c.session.trackCount()));
    else if (key('0'))
      select(c, kMasterScope);
    else if (key('a')) {
      auto& monitor = c.module.monitor();
      monitor.select(static_cast<Listen>((static_cast<int>(monitor.mode()) + 1) % 5));
      c.flash = "Monitor · " + monitorName(monitor.mode()) + " · x resets · leaving Bus restores stereo";
    } else if (key('i')) {
      auto& monitor = c.module.monitor();
      monitor.dim(!monitor.dimmed());
      c.flash = monitor.dimmed() ? "Monitor dimmed 18 dB · leaving Bus restores level" : "Monitor at normal level";
    } else if (key('x')) {
      c.module.monitor().reset();
      c.flash = "Monitor restored · stereo at normal level";
    } else if (key('h'))
      history_ = !history_;
    else if (history_ && (key('+') || key('=') || key('-')))
      seconds_ = std::clamp(key('-') ? seconds_ * 2 : seconds_ / 2, 15, 120);
    else if (key('r')) {
      c.session.resetMeter();
      c.flash = "Programme meters reset";
    } else if (key('d'))
      c.session.setParam(ref, pi.def);
    else if (key('g')) {
      for (int i = 0; i < kInsertSlots; ++i) {
        auto slot = insertOnRef(kMasterScope, i);
        if (c.session.insert(kMasterScope, i) == EffectType::Compressor) {
          c.session.nudgeParam(slot, 1, false);
          c.flash = std::string("Master compressor ") + (c.session.param(slot) > .5f ? "on" : "off");
          return true;
        }
      }
      c.flash = "Add a master compressor in FX first";
    } else if (e == Event::Return) {
      if (pi.curve == Curve::Toggle)
        c.session.nudgeParam(ref, 1, false);
      else
        promptNumber(
            c, c.session.paramLabel(ref), c.session.param(ref), pi.min, pi.max,
            [ref](Context& ctx, double v) { ctx.session.setParam(ref, static_cast<float>(v)); },
            pi.curve == Curve::Choice);
    } else if (auto n = nudgeOf(e); n.direction)
      c.session.nudgeParam(ref, n.direction, n.coarse);
    else
      return false;
    return true;
  }
  Hints hints(Context&) override {
    if (reference_.visible()) return reference_.hints();
    if (spectrum_.visible()) return spectrum_.hints();
    if (mixes_.visible()) return mixes_.hints();
    return {{"V", "Mixes"},        {"z", "Spectrum"},   {"j", "Reference"},
            {"1–8", "Track"},      {"0", "Master"},     {"Tab", "Scope"},
            {"↑↓", "Select"},      {"←→", "Change"},    {"h", history_ ? "Meters" : "History"},
            {"a", "Monitor"},      {"i", "Dim"},        {"x", "Stereo"},
            {"r", "Reset meters"}, {"g", "Glue"},       {"+ −", "Zoom history"},
            {"⏎", "Set value"},    {"d", "Default"},    {"U", "Automate"},
            {"l", "Learn CC"},     {"M", "Mixer / EQ"}, {"F", "Insert FX"},
            {"Spc", "Play"},       {"?", "Guide"}};
  }
  Element render(Context& c) override {
    if (reference_.visible()) return reference_.render(c);
    if (spectrum_.visible()) return spectrum_.render(c);
    if (mixes_.visible()) return mixes_.render(c);
    auto all = params(c);
    row_ = std::clamp(row_, 0, static_cast<int>(all.size()) - 1);
    const int width = std::clamp(c.width / 2, 30, 58);
    int visible = std::max(1, c.height - 8);
    int start = std::clamp(row_ - visible / 2, 0, std::max(0, static_cast<int>(all.size()) - visible));
    Elements control;
    for (int i = start; i < std::min(start + visible, static_cast<int>(all.size())); ++i) {
      auto ref = all[i];
      auto& pi = *c.session.paramInfo(ref);
      float value = c.session.param(ref);
      std::string label = pi.label;
      if (ref.isInsert())
        label = "Glue " + label;
      else if (ref.index == kDuckDepth)
        label = "Duck amount";
      else if (ref.index >= kDuckThreshold && ref.index <= kDuckRelease)
        label = "Duck " + label;
      else if (ref.index == kLimitCeiling || ref.index == kLimitRelease)
        label = "Limit " + label;
      Element bar;
      if (width >= 46)
        bar = valueBar(toNormalized(pi, value), width - 34, i == row_ ? palette::accent : palette::value, i == row_);
      control.push_back(
          c.value(paramRow(label, formatValue(pi, value), i == row_, 17, bar), [this, i](Context&) { row_ = i; }));
    }
    control.push_back(filler());
    auto panel =
        pane(groupName(c.session, scope_) + " · " + std::to_string(row_ + 1) + "/" + std::to_string(all.size()),
             vbox(control), true) |
        size(WIDTH, EQUAL, width);
    const auto& st = c.module.status();
    const auto& meter = st.programme;
    const int w = std::max(7, c.width - width - 16);
    Elements rows;
    auto line = [&](std::string label, Element bar, std::string val, Color ink) {
      rows.push_back(hbox({text(label) | size(WIDTH, EQUAL, 5) | color(palette::dim), std::move(bar), filler(),
                           text(val + " ") | color(ink)}));
    };
    auto heading = [&](std::string s) { rows.push_back(text(" " + s) | color(palette::lilac) | bold); };
    heading("OUTPUT  /  dBFS");
    for (int i = 0; i < 2; ++i) {
      const float peak = i ? st.master.peakRight.load() : st.master.peakLeft.load();
      const float rms = i ? st.master.rmsRight.load() : st.master.rmsLeft.load();
      line(i ? " R" : " L", levelBar({rms, peak, peak}, w), dbText(peak), palette::text);
    }
    const float tp = meter.truePeak.load();
    rows.push_back(
        hbox({text(" Peak " + dbText(meter.samplePeak.load())) | color(palette::dim), filler(),
              text("~ " + dbText(tp) + " dBTP ") | bold | color(tp > 1 ? palette::record : palette::green)}));
    rows.push_back(separator());
    heading("LOUDNESS  /  LUFS");
    auto lu = [&](const char* label, float n, Color ink) {
      line(label, valueBar(std::clamp((n + 48) / 48, 0.f, 1.f), w, ink), loud(n), ink);
    };
    lu("  M", meter.momentary.load(), palette::value);
    lu("  S", meter.shortTerm.load(), palette::value);
    lu("  I", meter.integrated.load(), palette::green);
    rows.push_back(text(dynamics(meter)) | color(palette::dim));
    if (c.height >= 25) rows.push_back(separator());
    heading("REDUCTION  /  dB");
    auto gr = [&](const char* label, float v) {
      line(label, valueBar(std::clamp(v / 18, 0.f, 1.f), w, palette::accent), decimal(v, 1), palette::accent);
    };
    gr(" Duck", st.duck[scope_].load());
    float glue = 0;
    for (int i = 0; i < kInsertSlots; ++i)
      if (c.session.insert(kMasterScope, i) == EffectType::Compressor) glue += st.reduction[kMasterScope][i].load();
    gr(" Glue", glue);
    gr(" Lim", st.limiter.load());
    if (c.height >= 25) rows.push_back(separator());
    float corr = meter.correlation.load();
    auto color1 = corr < 0 ? palette::record : palette::green;
    line(" Corr", valueBar((1 + corr) / 2, w, color1), decimal(corr), color1);
    rows.push_back(filler());
    if (c.height >= 27)
      rows.push_back(
          text(" Max M " + loud(meter.maxMomentary.load()) + "   S " + loud(meter.maxShortTerm.load()) + " LUFS") |
          color(palette::dim));
    auto right = pane("Master · since reset", vbox(rows), false) | flex;
    if (history_) right = historyPane(meter, c.width - width, c.height - 2, seconds_);
    const auto& monitor = c.module.monitor();
    const bool altered = monitor.dimmed() || monitor.mode() != Listen::Stereo;
    auto listen = badge(monitorName(monitor.mode()) + (monitor.dimmed() ? " −18 dB" : ""),
                        altered ? palette::record : palette::dim, altered);
    return vbox({studioBar(c, "BUS"), hbox({panel, right}) | flex,
                 hbox({text(" " + c.session.paramKey(all[row_]) + " ") | color(palette::value), filler(),
                       text(history_ ? " h Meters   a Monitor " : " h History   a Monitor ") | color(palette::dim),
                       std::move(listen), text(" i Dim  x Reset ") | color(palette::dim)})});
  }
};
}  // namespace
std::unique_ptr<Screen> makeMasterScreen() {
  return std::make_unique<Master>();
}
}  // namespace ion::ui
