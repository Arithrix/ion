// Mixer + EQ: channel strips and master, and the EQ of the selected channel.

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ftxui/dom/canvas.hpp>

#include "engine/channel_eq.h"
#include "engine/module.h"
#include "project/session.h"
#include "ui/eq_bands.h"
#include "ui/mix_panel.h"
#include "ui/routing_panel.h"
#include "ui/screens.h"
#include "ui/spectrum_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {

using namespace ftxui;

const MeterStatus& meterAt(const ModuleStatus& st, int scope) {
  if (scope == kMasterScope) return st.master;
  if (isGroup(scope)) return st.groups[scope - kFirstGroup];
  if (isReturn(scope)) return st.returns[scope - kDelayScope];
  return st.track[scope];
}

std::string stripName(int scope) {
  if (scope == kMasterScope) return "M";
  if (scope == kDelayScope) return "D";
  if (scope == kReverbScope) return "R";
  if (isGroup(scope)) return "G" + std::to_string(scope - kFirstGroup + 1);
  return std::to_string(scope + 1);
}

std::string destination(const Session& s, int t) {
  if (t >= s.trackCount()) return {};
  const int dest = static_cast<int>(s.param({static_cast<uint16_t>(t), kOutput}));
  return dest ? "→G" + std::to_string(dest) : "";
}

std::string dbShort(float db) {
  if (db <= kFaderMinDb) return "·";
  const int n = static_cast<int>(std::lround(db));
  return n < 0 ? "−" + std::to_string(-n) : (n > 0 ? "+" : "") + std::to_string(n);
}

std::vector<float> trackValues(const Session& s, int t) {
  std::vector<float> v(kMixerParamCount);
  for (int i = 0; i < kMixerParamCount; ++i)
    v[static_cast<std::size_t>(i)] = s.param({static_cast<uint16_t>(t), static_cast<uint8_t>(i)});
  return v;
}

// Six cells of the EQ response, sampled across the spectrum.
std::string eqGlyph(const Session& s, int t) {
  static const char* levels[] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  const auto v = trackValues(s, t);
  const EqSettings eq = EqSettings::fromParams(v.data());
  std::string out;
  for (double f : {40.0, 150.0, 500.0, 1500.0, 5000.0, 14000.0}) {
    const double db = eqResponseDb(eq, f, kSampleRate);
    const int level = static_cast<int>(std::lround(std::clamp((db + 12.0) / 24.0, 0.0, 1.0) * 7.0));
    out += levels[level];
  }
  return out;
}

class MixerScreen final : public Screen {
  MixPanel mixes_;
  RoutingPanel routing_;
  SpectrumPanel spectrum_;

 public:
  void leave(Context& ctx) override {
    routing_.leave();
    mixes_.leave(ctx);
    spectrum_.leave(ctx);
  }
  bool audition(Context& ctx) override { return (spectrum_.visible() || routing_.visible()) && studioSpace(ctx); }
  bool beforeGlobal(Context& ctx, const Event& e) override {
    if (routing_.visible()) {
      if (e == Event::Character('g')) {
        routing_.leave();
        focusChannel(ctx, routing_.destination());
        pane_ = 0;
        return true;
      }
      bool handled = routing_.handle(ctx, e);
      if (!routing_.visible()) focusChannel(ctx, ctx.track);
      return handled;
    }
    if (!mixes_.visible() && (spectrum_.visible() || e == Event::Character('z'))) {
      followTrack(ctx);
      const bool handled = spectrum_.handle(ctx, e, scopeOf(strip_), band_);
      focusChannel(ctx, spectrum_.scope());
      return handled;
    }
    if (mixes_.handle(ctx, e)) return true;
    if (mixes_.visible()) return false;
    followTrack(ctx);
    if (e == Event::Character('o')) {
      routing_.enter(ctx);
      return true;
    }
    if (trackKey(ctx, e)) {
      focusChannel(ctx, trackKey(ctx, e).value_or(-1));
      return true;
    }
    if (e == Event::Character('g')) {
      const int assigned = static_cast<int>(ctx.session.param({static_cast<uint16_t>(ctx.track), kOutput}));
      int group = assigned ? assigned - 1 : lastGroup_;
      focusChannel(ctx, groups_ ? ctx.track : kFirstGroup + group);
      return true;
    }
    if (e == Event::Character('0')) {
      focusChannel(ctx, kMasterScope);
      return true;
    }
    return false;
  }
  Element render(Context& ctx) override {
    if (spectrum_.visible()) return spectrum_.render(ctx);
    if (mixes_.visible()) return mixes_.render(ctx);
    if (routing_.visible()) return routing_.render(ctx);
    followTrack(ctx);
    const bool eqOnly = pane_ && (ctx.height < 24 || (ctx.narrow() && ctx.height < 33));
    Element strips = eqOnly ? nullptr : ctx.narrow() ? stripList(ctx) : stripRow(ctx);
    Element eq = eqPane(ctx, scopeOf(strip_));
    auto action = [&](char key, const std::string& label) {
      return ctx.button(hbox({text(std::string(" ") + key) | bold | color(palette::accent),
                              text(" " + label + " ") | color(palette::dim)}),
                        Event::Character(key));
    };
    auto toolbar =
        hbox({text(groups_ ? " GROUPS " : " TRACKS ") | bold | bgcolor(palette::raised) | color(palette::value),
              action('g', groups_ ? "Tracks" : "Groups"), action('o', "Routing"), action('z', "Spectrum"),
              action('V', "Mixes"), ctx.width >= 68 ? action('F', "FX") : text(""),
              ctx.width >= 68 ? action('B', "Bus") : text(""), filler()});
    if (eqOnly) return vbox({toolbar, eq | flex, text(" Tab returns to strips") | color(palette::dim)});
    return vbox({toolbar, strips, eq | flex});
  }

  bool onEvent(Context& ctx, const Event& e) override {
    if (routing_.visible() || spectrum_.visible()) return false;
    if (mixes_.visible()) {
      mixes_.handle(ctx, e);
      return true;
    }
    Session& s = ctx.session;
    if (e == Event::Tab || e == Event::TabReverse) {
      pane_ = 1 - pane_;
      return true;
    }
    const auto scope = static_cast<uint16_t>(scopeOf(strip_));
    if (e == Event::Character('b')) {
      s.nudgeParam({scope, kEqBypass}, 1, false);
      return true;
    }
    if (pane_ == 0) {
      const bool narrowList = ctx.narrow();
      // In the wide strip row ←→ picks a channel and ↑↓ moves its fader; the
      // narrow list is vertical, so the two swap.
      const Event prev = narrowList ? Event::ArrowUp : Event::ArrowLeft;
      const Event next = narrowList ? Event::ArrowDown : Event::ArrowRight;
      if (e == prev) {
        strip_ = (strip_ + stripCount() - 1) % stripCount();
        syncTrack(ctx);
        return true;
      }
      if (e == next) {
        strip_ = (strip_ + 1) % stripCount();
        syncTrack(ctx);
        return true;
      }
      int dir = 0;
      bool coarse = false;
      if (!narrowList) {
        if (e == Event::ArrowUp)
          dir = 1;
        else if (e == Event::ArrowDown)
          dir = -1;
        else if (e == kShiftUp || e == Event::ArrowUpCtrl) {
          dir = 1;
          coarse = true;
        } else if (e == kShiftDown || e == Event::ArrowDownCtrl) {
          dir = -1;
          coarse = true;
        }
      } else if (const Nudge n = nudgeOf(e); n.direction) {
        dir = n.direction;
        coarse = n.coarse;
      }
      if (dir) {
        s.nudgeParam({scope, kFader}, dir, coarse);
        return true;
      }
      if (strip_ != masterIndex()) {
        if (e == Event::Character('[')) {
          s.nudgeParam({scope, kPan}, -1, false);
          return true;
        }
        if (e == Event::Character(']')) {
          s.nudgeParam({scope, kPan}, 1, false);
          return true;
        }
      }
      if (e == Event::Return) {
        pane_ = 1;
        return true;
      }
      return false;
    }
    // EQ pane
    if (e == Event::ArrowUp) {
      band_ = (band_ + 5) % 6;
      clampField();
      return true;
    }
    if (e == Event::ArrowDown) {
      band_ = (band_ + 1) % 6;
      clampField();
      return true;
    }
    if (e == Event::Return) {
      do field_ = (field_ + 1) % 4;
      while (fieldParam(kBands[static_cast<std::size_t>(band_)], field_) < 0);
      return true;
    }
    if (const Nudge n = nudgeOf(e); n.direction) {
      const int p = fieldParam(kBands[static_cast<std::size_t>(band_)], field_);
      if (p >= 0) s.nudgeParam({scope, static_cast<uint8_t>(p)}, n.direction, n.coarse);
      return true;
    }
    return false;
  }

  Hints hints(Context& ctx) override {
    if (routing_.visible()) return routing_.hints();
    if (spectrum_.visible()) return spectrum_.hints();
    if (mixes_.visible()) return mixes_.hints();
    if (pane_ == 1)
      return {{"↑↓", "Band"},    {"⏎", "Field"},           {"←→", "Value"},  {"V", "Mixes"},
              {"z", "Spectrum"}, {"g", "Tracks / groups"}, {"o", "Routing"}, {"0", "Master"},
              {"b", "Bypass"},   {"Tab", "Strips"},        {"l", "Learn"},   {"Esc", "Back"}};
    if (ctx.narrow())
      return {{"↑↓", "Channel"}, {"←→", "Fader"}, {"V", "Mixes"}, {"z", "Spectrum"}, {"g", "Tracks / groups"},
              {"o", "Routing"},  {"0", "Master"}, {"[ ]", "Pan"}, {"Tab", "EQ"},     {"m s", "Mute/Solo"},
              {"Esc", "Back"}};
    return {{"←→", "Channel"}, {"↑↓", "Fader"}, {"V", "Mixes"}, {"z", "Spectrum"}, {"g", "Tracks / groups"},
            {"o", "Routing"},  {"0", "Master"}, {"[ ]", "Pan"}, {"Tab", "EQ"},     {"b", "Bypass"},
            {"m", "Mute"},     {"s", "Solo"},   {"l", "Learn"}, {"Esc", "Back"}};
  }

  std::optional<int> focusedScope(Context& c) override {
    if (routing_.visible()) return c.track;
    followTrack(c);
    return scopeOf(strip_);
  }

  void focusChannel(Context& c, int scope) override {
    if (isGroup(scope)) {
      groups_ = true;
      strip_ = lastGroup_ = scope - kFirstGroup;
    } else if (scope < kMaxTracks) {
      groups_ = false;
      c.track = strip_ = scope;
    } else if (isReturn(scope))
      strip_ = bankSize() + scope - kDelayScope;
    else
      strip_ = masterIndex();
  }

  std::optional<ParamRef> focusedParam(Context& c) override {
    if (routing_.visible()) return ParamRef{static_cast<uint16_t>(c.track), kOutput};
    followTrack(c);
    if (spectrum_.visible()) return spectrum_.focused();
    if (mixes_.visible()) return std::nullopt;
    const auto scope = static_cast<uint16_t>(scopeOf(strip_));
    if (pane_ == 0) return ParamRef{scope, kFader};
    const int p = fieldParam(kBands[static_cast<std::size_t>(band_)], field_);
    if (p < 0) return std::nullopt;
    return ParamRef{scope, static_cast<uint8_t>(p)};
  }

 private:
  int bankSize() const { return groups_ ? kGroupCount : tracks_; }
  int stripCount() const { return bankSize() + 3; }
  int masterIndex() const { return stripCount() - 1; }
  int scopeOf(int index) const {
    if (index < bankSize()) return groups_ ? kFirstGroup + index : index;
    if (index == masterIndex()) return kMasterScope;
    return kDelayScope + index - bankSize();
  }
  void followTrack(const Context& ctx) {
    const int was = tracks_;
    tracks_ = ctx.session.trackCount();
    // The master and returns come after the tracks: stay on them when there are more.
    if (!groups_ && strip_ >= was) strip_ += tracks_ - was;
    if (!groups_ && strip_ < ctx.session.trackCount()) strip_ = ctx.track;
  }
  void syncTrack(Context& ctx) {
    if (strip_ >= bankSize()) return;
    if (groups_)
      lastGroup_ = strip_;
    else
      ctx.track = strip_;
  }
  void clampField() {
    while (fieldParam(kBands[static_cast<std::size_t>(band_)], field_) < 0) field_ = (field_ + 3) % 4;
  }

  Element strip(Context& ctx, int index, int width, int meterHeight) {
    const Session& s = ctx.session;
    const ModuleStatus& st = ctx.module.status();
    const auto scope = static_cast<uint16_t>(scopeOf(index));
    const bool master = scope == kMasterScope;
    const bool ret = scope == kDelayScope || scope == kReverbScope;
    const bool sel = index == strip_;
    const EngineType type = scope < kMaxTracks ? s.track(scope).engine : EngineType::None;
    const MeterStatus& m = meterAt(st, scope);

    const float fader = s.param({scope, kFader});
    const float faderN = toNormalized(mixerParam(kFader), fader);
    const int cap = static_cast<int>(std::lround(faderN * static_cast<float>(meterHeight - 1)));
    Elements faderCol;
    for (int row = meterHeight - 1; row >= 0; --row)
      faderCol.push_back(row == cap ? text("━━") | color(sel ? palette::accent : palette::text)
                                    : text(" │") | color(palette::border));

    const std::string id = stripName(scope);
    const auto bus = destination(s, scope);
    const std::string label = master                      ? "OUT"
                              : ret                       ? "RTN"
                              : isGroup(scope)            ? "BUS"
                              : !bus.empty() && width < 9 ? bus
                                                          : engineLabel(type) + bus;
    const std::string name = master                  ? "master"
                             : scope == kDelayScope  ? "delay"
                             : scope == kReverbScope ? "reverb"
                             : isGroup(scope)        ? groupName(s, scope)
                             : !s.song().names[scope].empty()
                                 ? s.song().names[scope]
                                 : (type == EngineType::None ? "empty" : trackSoundName(s, scope));
    const bool muted = !master && s.param({scope, kMute}) >= 0.5f;
    const bool solo = canSolo(scope) && s.param({scope, kSolo}) >= 0.5f;
    const bool eqBypassed = s.param({scope, kEqBypass}) >= 0.5f;
    const bool idle = scope < kMaxTracks && type == EngineType::None;
    const bool compact = width < 8;
    // Sends: a track's A (delay) and B (reverb); the delay return's into the reverb.
    std::string sends = " ";
    if (canSolo(scope))
      sends = "A" + dbShort(s.param({scope, kSendA})) + " B" + dbShort(s.param({scope, kSendB}));
    else if (scope == kDelayScope)
      sends = "→R " + dbShort(s.param({scope, kSendB}));

    Elements col = {
        hbox({text(id + " ") | bold | color(sel ? palette::accent : palette::text),
              text(label) | color(master           ? palette::accent
                                  : ret            ? palette::dim
                                  : isGroup(scope) ? palette::lilac
                                                   : engineColor(type))}),
        text(fit(name, width - 1)) | color(idle ? palette::faint : palette::text),
        text(eqGlyph(s, scope)) | color(eqBypassed || idle ? palette::faint : palette::value),
        text(fit(sends, width)) | color(idle ? palette::faint : palette::dim),
        text(master ? " " : (compact ? "" : "pan ") + formatValue(mixerParam(kPan), s.param({scope, kPan}))) |
            color(idle ? palette::faint : palette::dim),
        hbox({verticalMeter(holds_[scope][0].update(m.rmsLeft.load(std::memory_order_relaxed),
                                                    m.peakLeft.load(std::memory_order_relaxed)),
                            meterHeight),
              verticalMeter(holds_[scope][1].update(m.rmsRight.load(std::memory_order_relaxed),
                                                    m.peakRight.load(std::memory_order_relaxed)),
                            meterHeight),
              vbox(faderCol)}) |
            center,
        text(compact ? dbShort(fader) : formatValue(mixerParam(kFader), fader)) |
            color(sel ? palette::text : palette::dim) | center,
        master ? text(" ")
        : ret  ? text(" M ") | color(muted ? palette::bg : palette::faint) |
                    bgcolor(muted ? palette::record : palette::bg) | center
              : hbox({text(compact ? "M" : " M ") | color(muted ? palette::bg : palette::faint) |
                          bgcolor(muted ? palette::record : palette::bg),
                      text(" "),
                      text(compact ? "S" : " S ") | color(solo ? palette::bg : palette::faint) |
                          bgcolor(solo ? palette::accent : palette::bg)}) |
                    center,
    };
    const Color border = sel && pane_ == 0 ? palette::accent : (master ? palette::value : palette::border);
    // Mute and solo are buttons; the rest of the strip selects it, and the
    // wheel or an up-down drag moves its fader.
    auto pick = [this, index](Context& c) {
      pane_ = 0;
      strip_ = index;
      syncTrack(c);
    };
    if (!master) {
      Element& ms = col.back();
      if (ret)
        ms = ctx.button(ms, Event::Character('m'), pick);
      else
        ms = hbox({ctx.button(text(compact ? "M" : " M ") | color(muted ? palette::bg : palette::faint) |
                                  bgcolor(muted ? palette::record : palette::bg),
                              Event::Character('m'), pick),
                   text(" "),
                   ctx.button(text(compact ? "S" : " S ") | color(solo ? palette::bg : palette::faint) |
                                  bgcolor(solo ? palette::accent : palette::bg),
                              Event::Character('s'), pick)}) |
             center;
    }
    Hit h;
    h.focus = pick;
    h.pane = pick;
    h.open = std::nullopt;
    h.drag = Hit::Drag::Vertical;
    return ctx.hit(vbox(col) | size(WIDTH, EQUAL, width) | borderStyled(ROUNDED, border) |
                       (sel ? bgcolor(palette::raised) : nothing),
                   std::move(h));
  }

  Element stripRow(Context& ctx) {
    // As many tracks as fit at a readable width, with the returns and the master always there.
    const int bank = bankSize();
    const int slots = std::max(4, ctx.width / ((bank + 3) * kNarrowest <= ctx.width ? kNarrowest : kReadable));
    const int shown = std::min(bank, slots - 3);
    const int width = std::max(5, ctx.width / (shown + 3) - 2);
    if (strip_ < bank) leftmost_ = std::clamp(leftmost_, strip_ - shown + 1, strip_);
    leftmost_ = std::clamp(leftmost_, 0, bank - shown);
    const int meterHeight = std::clamp(ctx.height - 25, ctx.height < 25 ? 2 : 3, 12);
    Elements strips;
    for (int i = leftmost_; i < leftmost_ + shown; ++i) strips.push_back(strip(ctx, i, width, meterHeight));
    for (int i = bank; i < stripCount(); ++i) strips.push_back(strip(ctx, i, width, meterHeight));
    return hbox(strips);
  }

  Element stripList(Context& ctx) {
    const Session& s = ctx.session;
    const ModuleStatus& st = ctx.module.status();
    Elements rows;
    for (int i = 0; i < stripCount(); ++i) {
      const auto scope = static_cast<uint16_t>(scopeOf(i));
      const bool master = scope == kMasterScope;
      const bool ret = scope == kDelayScope || scope == kReverbScope;
      const bool sel = i == strip_ && pane_ == 0;
      const MeterStatus& m = meterAt(st, scope);
      const MeterReading reading = holds_[scope][0].update(std::max(m.rmsLeft.load(), m.rmsRight.load()),
                                                           std::max(m.peakLeft.load(), m.peakRight.load()));
      std::string ms =
          master ? "" : (s.param({scope, kMute}) >= 0.5f ? "M" : (s.param({scope, kSolo}) >= 0.5f ? "S" : ""));
      const EngineType type = scope < kMaxTracks ? s.track(scope).engine : EngineType::None;
      const std::string id = stripName(scope);
      const std::string label = master                  ? "master"
                                : scope == kDelayScope  ? "delay"
                                : scope == kReverbScope ? "reverb"
                                : isGroup(scope)        ? groupName(s, scope)
                                                        : engineLabel(type) + destination(s, scope);
      Element row = hbox({
          text(" " + id + " ") | bold,
          text(fit(label, 6)) | size(WIDTH, EQUAL, 7) |
              color(sel ? palette::bg
                        : (master           ? palette::accent
                           : ret            ? palette::dim
                           : isGroup(scope) ? palette::lilac
                                            : engineColor(type))),
          levelBar(reading, 6, sel),
          text(" " + formatValue(mixerParam(kFader), s.param({scope, kFader}))) | size(WIDTH, EQUAL, 10),
          text(master ? "" : formatValue(mixerParam(kPan), s.param({scope, kPan}))) | size(WIDTH, EQUAL, 5),
          text(eqGlyph(s, scope)) | color(sel ? palette::bg : palette::value),
          text(" " + ms) | bold,
          filler(),
      });
      Hit h;
      h.focus = [this, i](Context& c) {
        pane_ = 0;
        strip_ = i;
        syncTrack(c);
      };
      h.pane = [this](Context&) { pane_ = 0; };
      h.open = std::nullopt;
      h.drag = Hit::Drag::Horizontal;
      rows.push_back(ctx.hit(sel ? row | color(palette::bg) | bgcolor(palette::accent) : row, std::move(h)));
    }
    return pane("Channels", scrollList(std::move(rows), strip_, first_), pane_ == 0 ? palette::accent : palette::border);
  }

  Element curve(Context& ctx, int t, int cols, int rows) {
    const auto v = trackValues(ctx.session, t);
    const EqSettings eq = EqSettings::fromParams(v.data());
    const int w = std::max(2, cols * 2), h = std::max(4, rows * 4);
    Canvas c(w, h);
    auto yOf = [&](double db) {
      return static_cast<int>(std::lround((1.0 - (std::clamp(db, -18.0, 18.0) + 18.0) / 36.0) * (h - 1)));
    };
    for (int x = 0; x < w; x += 2) c.DrawPoint(x, yOf(0), true, palette::borderSubtle);
    for (double f : {100.0, 1000.0, 10000.0}) {
      const int x = static_cast<int>(std::lround(std::log(f / 20.0) / std::log(1000.0) * (w - 1)));
      for (int y = 0; y < h; y += 3) c.DrawPoint(x, y, true, palette::borderSubtle);
    }
    int px = 0, py = yOf(eqResponseDb(eq, 20.0, kSampleRate));
    const Color line = eq.bypass ? palette::faint : palette::value;
    for (int x = 1; x < w; ++x) {
      const double f = 20.0 * std::pow(1000.0, static_cast<double>(x) / (w - 1));
      const int y = yOf(eqResponseDb(eq, f, kSampleRate));
      c.DrawPointLine(px, py, x, y, line);
      px = x;
      py = y;
    }
    return canvas(std::move(c));
  }

  Element bandTable(Context& ctx, int t) {
    const Session& s = ctx.session;
    const auto tt = static_cast<uint16_t>(t);
    Elements rows;
    rows.push_back(hbox({text("band        "), text("on   "), text("freq      "), text("gain     "), text("Q")}) |
                   color(palette::dim));
    for (int b = 0; b < 6; ++b) {
      const Band& band = kBands[static_cast<std::size_t>(b)];
      Elements cells = {text(std::string(band.name) + std::string(12 - std::string(band.name).size(), ' '))};
      const int widths[4] = {5, 10, 9, 6};
      for (int f = 0; f < 4; ++f) {
        const int p = fieldParam(band, f);
        std::string value =
            p < 0 ? "·" : formatValue(mixerParam(static_cast<MixerParam>(p)), s.param({tt, static_cast<uint8_t>(p)}));
        if (f == 0 && p >= 0) value = s.param({tt, static_cast<uint8_t>(p)}) >= 0.5f ? "●" : "○";
        const bool focused = pane_ == 1 && b == band_ && f == field_;
        Element cell = text(value) | size(WIDTH, EQUAL, widths[f]);
        if (focused)
          cell = cell | color(palette::bg) | bgcolor(palette::accent);
        else if (f == 0)
          cell = cell | color(value == "●" ? palette::value : palette::faint);
        else
          cell = cell | color(palette::text);
        if (p >= 0)
          cell = ctx.value(
              cell,
              [this, b, f](Context&) {
                pane_ = 1;
                band_ = b;
                field_ = f;
              },
              std::nullopt);
        cells.push_back(cell);
      }
      rows.push_back(hbox(cells));
    }
    rows.push_back(text(""));
    const bool bypass = s.param({tt, kEqBypass}) >= 0.5f;
    rows.push_back(
        hbox({text("eq "),
              ctx.button(text(bypass ? "bypassed" : "● on") | color(bypass ? palette::record : palette::value),
                         Event::Character('b')),
              text("   b compares") | color(palette::dim)}));
    rows.push_back(text(isReturn(t) ? "EQ after return inserts" : "EQ before inserts") | color(palette::faint));
    return vbox(rows);
  }

  Element eqPane(Context& ctx, int t) {
    const Session& s = ctx.session;
    std::string title = "EQ · " + groupName(s, t);
    if (t < ctx.session.trackCount()) title += destination(s, t);
    if (t < ctx.session.trackCount() && s.track(t).engine != EngineType::None) title += " · " + trackSoundName(s, t);
    const int tableWidth = 44;
    const int curveCols = ctx.narrow() ? std::max(10, ctx.width - 4) : std::max(10, ctx.width - tableWidth - 8);
    int overhead = 28;
    if (ctx.narrow()) overhead = pane_ && ctx.height < 33 ? 20 : stripCount() + 18;
    const int curveRows = std::clamp(ctx.height - overhead, 3, 12);
    // Labels placed at the same log-frequency positions as the gridlines.
    std::string axis(static_cast<std::size_t>(curveCols), ' ');
    auto place = [&](double f, const char* label, bool right = false) {
      const int x = static_cast<int>(std::lround(std::log(f / 20.0) / std::log(1000.0) * (curveCols - 1)));
      const int len = static_cast<int>(std::strlen(label));
      const int at = std::clamp(right ? x - len + 1 : x - len / 2, 0, curveCols - len);
      // Skip a label that would touch one already placed.
      for (int i = std::max(0, at - 1); i < std::min(curveCols, at + len + 1); ++i)
        if (axis[static_cast<std::size_t>(i)] != ' ') return;
      axis.replace(static_cast<std::size_t>(at), static_cast<std::size_t>(len), label);
    };
    place(20, "20");
    place(20000, "20k", true);
    place(1000, "1k");
    place(100, "100");
    place(10000, "10k");
    Element curvePart = vbox({curve(ctx, t, curveCols, curveRows), text(axis) | color(palette::faint),
                              text("±18 dB") | color(palette::faint)});
    Element body = ctx.narrow()
                       ? vbox({curvePart, separatorLight() | color(palette::borderSubtle), bandTable(ctx, t)})
                       : hbox({curvePart | flex, text("  "), bandTable(ctx, t) | size(WIDTH, EQUAL, tableWidth)});
    return pane(title, body, pane_ == 1 ? palette::accent : palette::border);
  }

  static constexpr int kNarrowest = 7, kReadable = 11;  // a strip with its border
  int first_ = 0, leftmost_ = 0;        // the top of the list; the first strip drawn
  int tracks_ = kNewTracks;
  bool groups_ = false;
  int lastGroup_ = 0;
  std::array<std::array<PeakHold, 2>, kScopeCount> holds_{};  // per strip, L and R
  int strip_ = 0;                                             // tracks or groups, followed by both returns and master
  int pane_ = 0;                                              // 0 strips, 1 EQ
  int band_ = 2;
  int field_ = 2;
};

}  // namespace

std::unique_ptr<Screen> makeMixerScreen() {
  return std::make_unique<MixerScreen>();
}

}  // namespace ion::ui
