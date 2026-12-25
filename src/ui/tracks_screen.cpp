// Tracks (home): the track list, and a detail pane for the selected track.

#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "engine/drum/drum_engine.h"
#include "engine/fx/effect.h"
#include "engine/module.h"
#include "engine/acid/acid_engine.h"
#include "engine/chip/chip_engine.h"
#include "engine/plaits/plaits_engine.h"
#include "engine/sampler/sampler_engine.h"
#include "engine/fm/fm_engine.h"
#include "library/fm_library.h"
#include "project/session.h"
#include "ui/fm_browse.h"
#include "ui/instruments.h"
#include "ui/screens.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {

using namespace ftxui;
using Clock = std::chrono::steady_clock;

class TracksScreen final : public Screen {
 public:
  Element render(Context& ctx) override {
    const Session& s = ctx.session;
    const ModuleStatus& st = ctx.module.status();
    const auto now = Clock::now();

    // ---- track list ----
    Elements rows;
    const bool listFocused = pane_ == 0;
    const int detailWidth = ctx.narrow() ? 0 : std::max(36, ctx.width * 38 / 100);
    const int listWidth = ctx.width - detailWidth - 2;
    const bool compact = listWidth < 54;
    const int meterWidth = compact ? 5 : (ctx.narrow() ? 6 : 10);
    const int instrumentWidth = compact ? 13 : 15;
    rows.push_back(hbox({text(compact ? " # ch " : " #  ch  "), text("instrument") | size(WIDTH, EQUAL, instrumentWidth),
                         text("sound") | flex, text(" "), text("level") | size(WIDTH, EQUAL, meterWidth),
                         text(ctx.narrow() ? "" : "   dB  "), text("    ")}) |
                   color(palette::dim));
    int used = 0, still = 0;
    Elements trackRows;
    std::array<int, kMaxTracks> clips{};
    for (const auto& pattern : s.song().patterns)
      for (const auto& clip : pattern.clips) ++clips[static_cast<std::size_t>(clip.track)];
    for (const auto& clip : s.song().clips) ++clips[static_cast<std::size_t>(clip.track)];
    for (int t = 0; t < ctx.session.trackCount(); ++t) {
      const TrackState& tr = s.track(t);
      const int audio = tr.engine == EngineType::None ? clips[static_cast<std::size_t>(t)] : 0;
      if (tr.engine != EngineType::None || audio) ++used;
      const uint32_t notes = st.trackNotes[static_cast<std::size_t>(t)].load(std::memory_order_relaxed);
      if (notes != lastNotes_[static_cast<std::size_t>(t)]) {
        lastNotes_[static_cast<std::size_t>(t)] = notes;
        lastActivity_[static_cast<std::size_t>(t)] = now;
      }
      const bool active = now - lastActivity_[static_cast<std::size_t>(t)] < std::chrono::milliseconds(150);
      const bool sel = t == ctx.track;
      const bool inverse = sel && listFocused;
      const bool empty = tr.engine == EngineType::None && !audio;
      const auto& name = s.song().names[static_cast<std::size_t>(t)];
      const auto sound = audio ? std::to_string(audio) + (audio == 1 ? " clip" : " clips") : trackSoundName(s, t);
      const Color fg = inverse ? palette::bg : (empty ? palette::faint : palette::text);
      const Color dimFg = inverse ? palette::bg : palette::dim;

      const auto& m = st.track[static_cast<std::size_t>(t)];
      const MeterReading reading = holds_[static_cast<std::size_t>(t)].update(
          std::max(m.rmsLeft.load(std::memory_order_relaxed), m.rmsRight.load(std::memory_order_relaxed)),
          std::max(m.peakLeft.load(std::memory_order_relaxed), m.peakRight.load(std::memory_order_relaxed)));
      char head[16];
      std::snprintf(head, sizeof head, compact ? "%2d " : "%2d  ", t + 1);
      char ch[16];
      std::snprintf(ch, sizeof ch, tr.channel < 0 ? " — " : "%02d ", tr.channel + 1);
      const auto frozen = s.freezeState(t);
      still += frozen == Session::Freeze::On;
      const float fader = s.param({static_cast<uint16_t>(t), kFader});
      std::string ms;
      if (s.param({static_cast<uint16_t>(t), kSolo}) >= 0.5f) ms = "S";
      if (s.param({static_cast<uint16_t>(t), kMute}) >= 0.5f) ms = "M";
      char db[16];
      if (fader <= kFaderMinDb) std::snprintf(db, sizeof db, "   −∞ ");
      else std::snprintf(db, sizeof db, "%5.1f ", static_cast<double>(fader));

      Elements cells = {
          text(head) | bold | color(fg),
          text(compact ? std::string(ch) : std::string(ch) + " ") | color(dimFg),
          text(empty ? "—" : audio ? "Audio" : instrumentOption(tr.engine).name) | size(WIDTH, EQUAL, instrumentWidth) | bold |
              color(inverse ? palette::bg : engineColor(tr.engine)),
          hbox({text(frozen == Session::Freeze::Off ? "" : "❄ ") |
                    color(inverse ? palette::bg : frozen == Session::Freeze::On ? palette::value : palette::faint),
                text(name.empty() ? "" : name + "  ") | bold | color(fg),
                text(sound) | color(name.empty() ? fg : dimFg)}) | flex,
          text(" "),
          levelBar(reading, meterWidth, inverse),
      };
      if (!ctx.narrow()) cells.push_back(text(empty ? "       " : " " + std::string(db)) | color(dimFg));
      cells.push_back(text(active ? " ● " : " · ") | color(inverse ? palette::bg : (active ? palette::value : palette::faint)));
      cells.push_back(text(ms.empty() ? " " : ms) | bold | color(ms == "M" ? (inverse ? palette::bg : palette::record) : fg));
      Element row = hbox(cells);
      if (inverse) row = row | bgcolor(palette::accent);
      else if (sel) row = row | bgcolor(palette::raised);
      // Click selects, double-click opens, drag sideways moves the fader.
      Hit h;
      h.focus = [this, t](Context& c) {
        pane_ = 0;
        c.track = t;
      };
      h.pane = [this](Context&) { pane_ = 0; };
      h.drag = Hit::Drag::Horizontal;
      trackRows.push_back(ctx.hit(row, std::move(h)));
    }
    rows.push_back(scrollList(std::move(trackRows), ctx.track, first_));
    rows.push_back(separatorLight() | color(palette::borderSubtle));
    char footer[96];
    std::snprintf(footer, sizeof footer, " %d of %d tracks in use · %d voices", used, s.trackCount(), st.voices.load());
    rows.push_back(text(footer + (still ? " · " + std::to_string(still) + " frozen" : std::string())) | color(palette::dim));
    const Color listBorder = ctx.piano ? palette::value : (listFocused ? palette::accent : palette::border);
    Element list = pane("Tracks", vbox(rows), listBorder);

    if (ctx.narrow()) return pane_ == 0 ? list | flex : detail(ctx) | flex;
    return hbox({list | flex, detail(ctx) | size(WIDTH, EQUAL, detailWidth)});
  }

  bool onEvent(Context& ctx, const Event& e) override {
    Session& s = ctx.session;
    if (e == Event::Tab || e == Event::TabReverse) {
      pane_ = 1 - pane_;
      row_ = 0;
      return true;
    }
    if (pane_ == 0) {
      if (e == Event::Character('a')) { editTrack(ctx, TrackEdit::Add); return true; }
      if (e == Event::Character('d')) { editTrack(ctx, TrackEdit::Duplicate); return true; }
      if (e == Event::Delete) { editTrack(ctx, TrackEdit::Remove); return true; }
      if (e == kShiftUp || e == kShiftDown) { editTrack(ctx, e == kShiftUp ? TrackEdit::Up : TrackEdit::Down); return true; }
      if (e == Event::ArrowUp) { ctx.track = (ctx.track + ctx.session.trackCount() - 1) % ctx.session.trackCount(); return true; }
      if (e == Event::ArrowDown) { ctx.track = (ctx.track + 1) % ctx.session.trackCount(); return true; }
      if (const Nudge n = nudgeOf(e); n.direction) {
        s.nudgeParam({static_cast<uint16_t>(ctx.track), kFader}, n.direction, n.coarse);
        return true;
      }
      if (e == Event::Return) {
        ctx.request = s.track(ctx.track).engine == EngineType::None ? Context::Request::ChooseSound
                                                                      : Context::Request::ShowInstrument;
        return true;
      }
    } else {
      const auto rows = detailRows(ctx);
      if (e == Event::ArrowUp) { row_ = (row_ + static_cast<int>(rows.size()) - 1) % static_cast<int>(rows.size()); return true; }
      if (e == Event::ArrowDown) { row_ = (row_ + 1) % static_cast<int>(rows.size()); return true; }
      row_ = std::min(row_, static_cast<int>(rows.size()) - 1);
      const Row& r = rows[static_cast<std::size_t>(row_)];
      if (const Nudge n = nudgeOf(e); n.direction) {
        if (r.param) s.nudgeParam(*r.param, n.direction, n.coarse);
        else if (r.kind == Row::Patch && s.track(ctx.track).engine == EngineType::Fm) ctx.fm->move(s, ctx.track, n.direction * (n.coarse ? 8 : 1));
        else if (r.kind == Row::Pad) {
          int& pad = ctx.pad[static_cast<std::size_t>(ctx.track)];
          pad = std::clamp(pad + n.direction * (n.coarse ? 4 : 1), 0, DrumEngine::kPads - 1);
        }
        else if (r.kind == Row::Channel) s.setChannel(ctx.track, s.track(ctx.track).channel + n.direction);
        return true;
      }
      if (e == Event::Return) {
        if (r.kind == Row::Patch || r.kind == Row::Pad) ctx.request = Context::Request::ShowInstrument;
        else if (r.kind == Row::Eq) ctx.request = Context::Request::ShowMixer;
        else if (r.kind == Row::Inserts) ctx.request = Context::Request::ShowFx;
        else if (r.kind == Row::Engine) ctx.request = Context::Request::ChooseEngine;
        return true;
      }
    }
    if (e == Event::Character('f')) {
      ctx.request = Context::Request::FreezeTrack;
      return true;
    }
    if (e == Event::Character('e')) {
      ctx.request = Context::Request::ChooseSound;
      return true;
    }
    return false;
  }

  Hints hints(Context& ctx) override {
    if (pane_ == 1)
      return {{"↑↓", "Row"}, {"←→", "Change"}, {"e", "Instrument"}, {"Tab", "List"}, {"⏎", "Open"}, {"Spc", "Audition"},
              {"l", "Learn"}, {"?", "Help"}, {"q", "Quit"}};
    const bool empty = ctx.session.track(ctx.track).engine == EngineType::None;
    return {{"1-8", "Track"}, {"↑↓", "Move"}, {"e", "Instrument"}, {"←→", "Fader"}, {"Tab", "Pane"}, {"⏎", empty ? "Choose" : "Edit"},
            {"a", "Add track"}, {"d", "Duplicate"}, {"f", "Freeze"}, {"Del", "Remove"}, {"⇧↑↓", "Move track"},
            {"m", "Mute"},    {"s", "Solo"},  {"Spc", "Audition"}, {"?", "Help"}, {"q", "Quit"}};
  }

  Hints guide(Context& ctx) override {
    auto items = hints(ctx);
    for (auto& hint : items)
      if (hint.key == "e")
        hint.label = "Choose an instrument · synths, drum kits, DX7 voices and samples";
      else if (hint.key == "f")
        hint.label = "Freeze or thaw · a recording plays, and the processor rests";
    return items;
  }

  std::optional<ParamRef> focusedParam(Context& ctx) override {
    if (pane_ == 0) return ParamRef{static_cast<uint16_t>(ctx.track), kFader};
    const auto rows = detailRows(ctx);
    return rows[static_cast<std::size_t>(std::min(row_, static_cast<int>(rows.size()) - 1))].param;
  }

 private:
  struct Row {
    enum Kind { Param, Patch, Pad, Channel, Eq, Inserts, Engine } kind;
    std::string label;
    std::optional<ParamRef> param;
  };

  std::vector<Row> detailRows(Context& ctx) const {
    const int t = ctx.track;
    const auto tt = static_cast<uint16_t>(t);
    std::vector<Row> rows;
    const EngineType type = ctx.session.track(t).engine;
    rows.push_back({Row::Engine, "engine", std::nullopt});
    if (type == EngineType::Fm) rows.push_back({Row::Patch, "patch", std::nullopt});
    if (type == EngineType::Drum) {
      // The selected pad and the settings most often reached for; the rest
      // are on the Instrument screen.
      rows.push_back({Row::Pad, "pad", std::nullopt});
      const int pad = ctx.pad[static_cast<std::size_t>(t)];
      for (int p : {DrumEngine::kLevel, DrumEngine::kTune, DrumEngine::kDecay, DrumEngine::kPan, DrumEngine::kCutoff}) {
        std::string label = DrumEngine::padParamTable()[static_cast<std::size_t>(p)].label;
        label[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[0])));
        rows.push_back({Row::Param, label, engineParamRef(t, DrumEngine::param(pad, p))});
      }
    }
    if (type == EngineType::Sampler) {
      rows.push_back({Row::Patch, "sample", std::nullopt});
      for (int p : {SamplerEngine::kRoot, SamplerEngine::kLoop, SamplerEngine::kAmpAttack, SamplerEngine::kAmpRelease, SamplerEngine::kCutoff}) {
        std::string label = SamplerEngine::paramTable()[static_cast<std::size_t>(p)].label;
        label[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[0])));
        rows.push_back({Row::Param, label, engineParamRef(t, p)});
      }
    }
    if (type == EngineType::Chip)
      for (int p : {ChipEngine::kShape, ChipEngine::kSize, ChipEngine::kBits, ChipEngine::kCutoff, ChipEngine::kRate}) {
        std::string label = ChipEngine::paramTable()[static_cast<std::size_t>(p)].label;
        label[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[0])));
        rows.push_back({Row::Param, label, engineParamRef(t, p)});
      }
    if (type == EngineType::Acid)
      for (int p : {AcidEngine::kCutoff, AcidEngine::kResonance, AcidEngine::kEnvMod, AcidEngine::kDecay, AcidEngine::kAccent}) {
        std::string label = AcidEngine::paramTable()[static_cast<std::size_t>(p)].label;
        label[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[0])));
        rows.push_back({Row::Param, label, engineParamRef(t, p)});
      }
    if (type == EngineType::Plaits) {
      // The model and its three macros, and the LPG; the rest are on the Instrument screen.
      for (int p : {PlaitsEngine::kModel, PlaitsEngine::kHarmonics, PlaitsEngine::kTimbre, PlaitsEngine::kMorph, PlaitsEngine::kLpgDecay}) {
        std::string label = PlaitsEngine::paramTable()[static_cast<std::size_t>(p)].label;
        if (p != PlaitsEngine::kLpgDecay) label[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[0])));
        rows.push_back({Row::Param, label, engineParamRef(t, p)});
      }
    }
    const auto table = type == EngineType::Drum || type == EngineType::Sampler || type == EngineType::Plaits || type == EngineType::Acid ||
                                 type == EngineType::Chip ? std::span<const ParamInfo>{}
                                                                                                           : engineParams(type);
    auto engineRow = [&](std::size_t i) {
      std::string label = table[i].label;
      if (!label.empty()) label[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[0])));
      rows.push_back({Row::Param, label, ParamRef{tt, static_cast<uint16_t>(kEngineParamBase + i)}});
    };
    // FM: the macros up front (they're what you play with), the voice
    // settings after the mixer rows.
    const std::size_t first = type == EngineType::Fm ? FmEngine::kFirstMacro : 0;
    for (std::size_t i = first; i < table.size(); ++i) engineRow(i);
    rows.push_back({Row::Param, "fader", ParamRef{tt, kFader}});
    rows.push_back({Row::Param, "pan", ParamRef{tt, kPan}});
    rows.push_back({Row::Eq, "eq", std::nullopt});
    rows.push_back({Row::Inserts, "inserts", std::nullopt});
    rows.push_back({Row::Param, "send A", ParamRef{tt, kSendA}});
    rows.push_back({Row::Param, "send B", ParamRef{tt, kSendB}});
    rows.push_back({Row::Channel, "midi ch", std::nullopt});
    for (std::size_t i = 0; i < first; ++i) engineRow(i);
    return rows;
  }

  Element detail(Context& ctx) {
    const Session& s = ctx.session;
    const int t = ctx.track;
    const TrackState& tr = s.track(t);
    const bool focused = pane_ == 1;
    const auto rows = detailRows(ctx);
    row_ = std::min(row_, static_cast<int>(rows.size()) - 1);

    Elements out;
    out.push_back(text(trackSoundName(s, t)) | bold | color(tr.engine == EngineType::None ? palette::faint : engineColor(tr.engine)));
    if (tr.engine == EngineType::Fm) {
      std::string from = tr.hasVoice ? "from " + (tr.voiceSource.empty() ? std::string("project") : tr.voiceSource) : "Dexed init voice";
      if (const dx7::Macros m = s.macros(t); m.any()) from += " · ● edited";
      out.push_back(text(from) | color(palette::dim));
    } else if (tr.engine == EngineType::Drum) {
      int n = 0;
      for (const PadState& p : tr.pads) n += !p.sample.empty();
      out.push_back(text(std::to_string(n) + " of 16 pads loaded" + (tr.kit.empty() ? " · k on I saves the kit" : "")) | color(palette::dim));
    } else if (tr.engine == EngineType::None) {
      out.push_back(text("e to choose an instrument") | color(palette::dim));
    }
    out.push_back(text(""));

    for (std::size_t i = 0; i < rows.size(); ++i) {
      const Row& r = rows[i];
      const bool f = focused && static_cast<int>(i) == row_;
      std::string value;
      Element bar = nullptr;
      switch (r.kind) {
        case Row::Engine: value = instrumentOption(tr.engine).name; break;
        case Row::Patch: {
          const FmLibrary* lib = s.library();
          if (tr.engine == EngineType::Sampler) {
            value = trackSoundName(s, t) + "  ⏎ I";
            break;
          }
          value = !lib || lib->patches().empty() ? "library empty: I, then i" : "◀ " + trackSoundName(s, t) + " ▶";
          break;
        }
        case Row::Pad: {
          const int pad = ctx.pad[static_cast<std::size_t>(t)];
          const std::string name = s.padName(t, pad);
          value = "◀ " + std::to_string(pad + 1) + " · " + (name.empty() ? "—" : name) + " ▶";
          break;
        }
        case Row::Channel: value = tr.channel < 0 ? "none" : std::to_string(tr.channel + 1); break;
        case Row::Eq: value = fit(eqSummary(s, t), 24); break;
        case Row::Inserts: {
          for (int slot = 0; slot < kInsertSlots; ++slot) {
            const EffectType type = s.insert(t, slot);
            std::string label = effectLabel(type);
            if (type != EffectType::None && s.param(insertOnRef(t, slot)) < 0.5f) label = "(" + label + ")";
            value += (slot ? " · " : "") + label;
          }
          break;
        }
        case Row::Param: {
          const ParamInfo* pi = s.paramInfo(*r.param);
          const float v = s.param(*r.param);
          value = pi ? formatValue(*pi, v) : "?";
          if (pi && (pi->curve == Curve::Fader || pi->curve == Curve::Linear)) bar = valueBar(toNormalized(*pi, v), 10, palette::value, false, modulatedAt(ctx, *r.param));
          break;
        }
      }
      if (r.kind == Row::Param && r.label == "fader") {
        out.push_back(text(""));
        out.push_back(text("mixer") | color(palette::dim));
      }
      if (r.kind == Row::Param && r.label == "polyphony") {
        out.push_back(text(""));
        out.push_back(text("voice") | color(palette::dim));
      }
      out.push_back(ctx.value(paramRow(r.label, value, f, 10, bar), [this, i](Context&) {
        pane_ = 1;
        row_ = static_cast<int>(i);
      }));
    }
    out.push_back(filler());
    out.push_back(separatorLight() | color(palette::borderSubtle));
    char foot[64];
    std::snprintf(foot, sizeof foot, "midi ch %s · %d voices", tr.channel < 0 ? "—" : std::to_string(tr.channel + 1).c_str(),
                  ctx.module.status().trackVoices[static_cast<std::size_t>(t)].load());
    out.push_back(text(foot) | color(palette::dim));

    std::string title = "Track " + std::to_string(t + 1);
    if (const auto& name = s.song().names[static_cast<std::size_t>(t)]; !name.empty()) title += " · " + name;
    if (tr.engine != EngineType::None) title += std::string(" · ") + instrumentOption(tr.engine).name;
    const Color border = ctx.piano ? palette::value : (focused ? palette::accent : palette::border);
    return pane(title, vbox(out), border);
  }

  int pane_ = 0;
  int row_ = 0;
  int first_ = 0;  // the top row of the list
  std::array<uint32_t, kMaxTracks> lastNotes_{};
  std::array<Clock::time_point, kMaxTracks> lastActivity_{};
  std::array<PeakHold, kMaxTracks> holds_{};
};

}  // namespace

std::string trackSoundName(const Session& s, int t) {
  const TrackState& tr = s.track(t);
  switch (tr.engine) {
    case EngineType::None: return "— empty —";
    case EngineType::Fm: {
      if (!tr.hasVoice) return "INIT VOICE";
      const std::string n = syx::name(tr.voice);
      return n.empty() ? "(no name)" : n;
    }
    case EngineType::Sampler: {
      const std::string n = s.padName(t, 0);
      return n.empty() ? "no sample" : n;
    }
    case EngineType::Drum: {
      if (!tr.kit.empty()) return tr.kit;
      int n = 0;
      for (const PadState& p : tr.pads) n += !p.sample.empty();
      return n == 0 ? "empty kit" : std::to_string(n) + (n == 1 ? " pad" : " pads");
    }
    case EngineType::Acid: return "303-style bass";
    case EngineType::Chip: {
      static const char* const shapes[] = {"pulse 12%", "pulse 25%", "pulse 50%", "pulse 75%", "saw", "triangle", "sine", "noise tone", "noise"};
      return std::string("chip · ") + shapes[std::clamp(static_cast<int>(std::lround(s.param(engineParamRef(t, ChipEngine::kShape)))), 0, 8)];
    }
    case EngineType::Plaits:
      return PlaitsEngine::modelName(static_cast<int>(std::lround(s.param(engineParamRef(t, PlaitsEngine::kModel)))));
    default: return engineLabel(tr.engine);
  }
}

// "hp 40 · lo +2 · 420 −1.5 · 2.5k +1.5"
std::string eqSummary(const Session& s, int t) {
  auto p = [&](MixerParam m) { return s.param({static_cast<uint16_t>(t), m}); };
  if (p(kEqBypass) >= 0.5f) return "bypassed";
  auto freq = [](float f) {
    char b[16];
    if (f >= 1000) std::snprintf(b, sizeof b, "%.1fk", static_cast<double>(f / 1000));
    else std::snprintf(b, sizeof b, "%.0f", static_cast<double>(f));
    return std::string(b);
  };
  auto gain = [](float g) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.1f", static_cast<double>(g));
    return std::string(b);
  };
  std::string out;
  auto add = [&](const std::string& part) { out += (out.empty() ? "" : " · ") + part; };
  if (p(kHpOn) >= 0.5f) add("hp " + freq(p(kHpFreq)));
  if (p(kLsOn) >= 0.5f && p(kLsGain) != 0) add("lo " + gain(p(kLsGain)));
  if (p(kB1On) >= 0.5f && p(kB1Gain) != 0) add(freq(p(kB1Freq)) + " " + gain(p(kB1Gain)));
  if (p(kB2On) >= 0.5f && p(kB2Gain) != 0) add(freq(p(kB2Freq)) + " " + gain(p(kB2Gain)));
  if (p(kHsOn) >= 0.5f && p(kHsGain) != 0) add("hi " + gain(p(kHsGain)));
  if (p(kLpOn) >= 0.5f) add("lp " + freq(p(kLpFreq)));
  return out.empty() ? "flat" : out;
}

std::unique_ptr<Screen> makeTracksScreen() { return std::make_unique<TracksScreen>(); }

Nudge nudgeOf(const Event& e) {
  if (e == Event::ArrowLeft) return {-1, false};
  if (e == Event::ArrowRight) return {1, false};
  if (e == kShiftLeft || e == Event::ArrowLeftCtrl) return {-1, true};
  if (e == kShiftRight || e == Event::ArrowRightCtrl) return {1, true};
  return {};
}

}  // namespace ion::ui
