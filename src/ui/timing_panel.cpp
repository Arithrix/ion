#include "ui/timing_panel.h"

#include <algorithm>
#include <chrono>
#include <filesystem>

#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr const char* modes[] = {"Visual only", "Count only", "While recording", "All playback"};
constexpr const char* division[] = {"", "Beat", "Halves", "Triplets", "Quarters"};
constexpr int count = 7;
constexpr const char* titles[] = {"Click",      "Count-in",   "Count before", "Beat level",
                                  "Bar accent", "Beat split", "Sound"};
constexpr const char* help[] = {"Sound during the lead, while armed, or throughout playback.",
                                "Use 1–4 bars at the starting tempo. Ctrl+W gives at least one.",
                                "Apply to armed runs or to every internal start. F10 follows immediately.",
                                "Monitor only. The mix, meters and recordings stay clean.",
                                "Extra level on the first beat. The accent peaks at most at −3 dBFS.",
                                "Subdivisions sit 6 dB below each beat. Triplets divide each beat by three.",
                                "f loads a local sound. The first attack plays for up to 120 ms. d resets."};
std::string bars(int n) {
  return !n ? "Off" : std::to_string(n) + (n == 1 ? " bar" : " bars");
}
bool hot(Context& c) {
  const auto then = c.module.beatGuide().lastFrame();
  const auto now = static_cast<int64_t>(c.module.status().framesRendered.load());
  return then >= 0 && now >= then && now - then < kSampleRate / 8;
}
}  // namespace
void TimingPanel::init(Context& c) {
  const auto& config = c.session.config();
  c.module.beatGuide().configure(config.guide);
  if (!config.clickFile.empty()) load(c, config.clickFile, true);
}
void TimingPanel::load(Context& c, const std::string& file, bool restore) {
  if (file.empty()) {
    ignore_ = true;
    c.module.beatGuide().sound(loadClick());
    c.session.config().clickFile.clear();
    notice_.clear();
    apply(c);
    return;
  }
  if (task_.valid()) {
    c.flash = "Wait for the current click to finish loading";
    return;
  }
  try {
    auto path = std::filesystem::absolute(expandHome(file));
    pending_ = path.string();
    restore_ = restore;
    ignore_ = false;
    notice_.clear();
    task_ = std::async(std::launch::async, [path = std::move(path)] { return loadClick(path); });
  } catch (const std::exception& ex) {
    notice_ = ex.what();
  }
}
void TimingPanel::tick(Context& c) {
  if (!task_.valid() || task_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
  try {
    auto click = task_.get();
    if (ignore_) return;
    c.module.beatGuide().sound(click);
    if (!restore_) {
      c.session.config().clickFile = pending_;
      dirty_ = true;
      save(c);
      c.flash = "Click loaded · Space tests it in Ctrl+E";
    }
  } catch (const std::exception& ex) {
    if (ignore_) return;
    notice_ = ex.what();
    if (restore_) {
      // A disconnected drive can return on the next launch. Keep its
      // configured path until the player resets or replaces it.
      notice_ = "Using the built-in click · " + notice_;
    }
    c.flash = notice_;
  }
}
void TimingPanel::save(Context& c) {
  if (!dirty_) return;
  std::string error;
  if (!c.session.config().save(c.session.paths().configFile, error)) {
    c.flash = error;
    return;
  }
  dirty_ = false;
}
void TimingPanel::apply(Context& c) {
  c.module.beatGuide().configure(c.session.config().guide);
  dirty_ = true;
}
void TimingPanel::toggle(Context& c) {
  auto& opts = c.session.config().guide;
  if (opts.mode == 3)
    opts.mode = previous_;
  else {
    previous_ = opts.mode;
    opts.mode = 3;
  }
  c.flash = "Metronome · " + std::string(modes[opts.mode]) + " · Ctrl+E settings";
  apply(c);
  save(c);
}
void TimingPanel::edit(Context& c, int step) {
  auto& config = c.session.config();
  auto& v = config.guide;
  const auto delta = step > 0 ? 1 : -1;
  switch (field_) {
    case 0:
      v.mode = (v.mode + 4 + delta) % 4;
      break;
    case 1:
      v.countBars = (v.countBars + 5 + delta) % 5;
      break;
    case 2:
      v.countAll = !v.countAll;
      break;
    case 3:
      v.level = std::clamp(v.level + step, -60, -6);
      break;
    case 4:
      v.accent = std::clamp(v.accent + step, 0, 12);
      break;
    case 5:
      v.division = 1 + (v.division + 3 + delta) % 4;
      break;
    case 6:
      prompt(
          c, "Choose a click · blank restores built-in", config.clickFile,
          [this](Context& ctx, const std::string& file) { load(ctx, file); }, true);
      return;
  }
  apply(c);
}
bool TimingPanel::handle(Context& c, const Event& e) {
  auto key = [&](char k) { return e == Event::Character(k); };
  if (e == Event::Escape || e == Event::CtrlE || key('q')) {
    save(c);
    return false;
  }
  if (e == Event::ArrowDown || e == Event::Tab)
    field_ = (field_ + 1) % count;
  else if (e == Event::ArrowUp || e == Event::TabReverse)
    field_ = (field_ + count - 1) % count;
  else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::Return || e == kShiftLeft || e == kShiftRight)
    edit(c, e == kShiftLeft ? -6 : e == kShiftRight ? 6 : e == Event::ArrowLeft ? -1 : 1);
  else if (e == Event::CtrlL || key('m'))
    toggle(c);
  else if (key('f')) {
    field_ = 6;
    edit(c, 1);
  } else if (key('d'))
    load(c, {});
  else if (key('a')) {
    field_ = 2;
    edit(c, 1);
  } else if (key('s')) {
    field_ = 5;
    edit(c, 1);
  } else if (key(' ') || key('t'))
    c.module.beatGuide().test(key('t'));
  else if (key('-') || key('=') || key('+')) {
    field_ = 3;
    edit(c, key('-') ? -1 : 1);
  } else
    for (int i = 0; i <= 4; ++i) {
      if (key(static_cast<char>('0' + i))) {
        field_ = 1;
        c.session.config().guide.countBars = i;
        apply(c);
      }
    }
  return true;
}
Element TimingPanel::countdown(Context& c) {
  const auto& tr = c.module.transport();
  const auto left = tr.countLeft.load();
  Elements dots;
  const auto meter = c.session.song().beatsPerBar;
  const int active = c.module.beatGuide().beat();
  for (int beat = 1; beat <= meter && beat <= std::max(1, (c.width - 37) / 2); ++beat) {
    auto ink = beat == 1 ? palette::accent : palette::value;
    dots.push_back(text(beat == active ? " ●" : " ○") | bold | color(beat == active ? ink : palette::faint));
  }
  return hbox({badge("COUNT IN", palette::accent),
               text("  " + std::to_string(left) + "  ") | bold | color(hot(c) ? palette::accent : palette::value),
               hbox(std::move(dots)), filler(), text(decimal(tr.bpm.load(), 1) + " bpm  ") | color(palette::dim),
               c.button(badge("F8 stop", palette::record, false), Event::F8)});
}
Element TimingPanel::render(Context& c) {
  const auto& cfg = c.session.config();
  const auto& v = cfg.guide;
  const auto& tr = c.module.transport();
  const auto& guide = c.module.beatGuide();
  const int w = std::clamp(c.width - 6, 44, 90);
  const bool small = c.height < 23;
  const auto status = task_.valid() && !ignore_ ? "Reading…"
                      : cfg.clickFile.empty()   ? "Built in"
                                                : fitTail(cfg.clickFile, w - 27);
  const std::string values[] = {modes[v.mode],
                                bars(v.countBars),
                                v.countAll ? "All starts" : "Armed runs",
                                std::to_string(v.level) + " dBFS",
                                "+" + std::to_string(v.accent) + " dB",
                                division[v.division],
                                status};
  const bool playing = tr.playing.load() && !tr.preview.load();
  const auto& song = c.session.song();
  const auto bpm = playing                              ? tr.bpm.load()
                   : song.order[c.cursor.order].bpm > 0 ? song.order[c.cursor.order].bpm
                                                        : song.bpm;
  Elements body{hbox(
      {badge("METRONOME", palette::accent), text("  Count-in & monitor") | bold, filler(),
       text(std::to_string(song.beatsPerBar) + " beats  ·  " + decimal(bpm, 1) + " bpm ") | color(palette::value)})};
  Elements beats{filler()};
  const int current = playing ? guide.beat() : 0;
  for (int i = 1; i <= song.beatsPerBar; ++i) {
    const bool on = i == current;
    const auto ink = i == 1 ? palette::accent : palette::value;
    auto box = badge(std::to_string(i), !playing || on ? ink : palette::faint, on && hot(c));
    beats.push_back(box);
    if (w >= song.beatsPerBar * 5) beats.push_back(text(" "));
  }
  beats.push_back(filler());
  if (!small) body.push_back(text(""));
  body.push_back(hbox(std::move(beats)));
  body.push_back(separator() | color(palette::border));
  for (int i = 0; i < count; ++i) {
    auto line = hbox({text(i == field_ ? " ▸ " : "   ") | color(palette::accent),
                      text(titles[i]) | size(WIDTH, EQUAL, 15) | color(field_ == i ? palette::accent : palette::text),
                      text("‹ ") | color(palette::dim), text(values[i]) | bold | color(palette::value),
                      text(" ›") | color(palette::dim), filler()});
    body.push_back(
        c.value(line | bgcolor(i == field_ ? palette::raised : palette::bg), [this, i](Context&) { field_ = i; }));
  }
  body.push_back(separator() | color(palette::borderSubtle));
  body.push_back(text(" " + fit(notice_.empty() ? help[field_] : notice_, w - 2)) |
                 color(notice_.empty() ? palette::dim : palette::record));
  if (!small) body.push_back(text(""));
  body.push_back(hbox({c.button(badge("^W Count & record pattern", palette::record, false), Event::CtrlW), filler(),
                       c.button(badge("^L Toggle click", palette::accent, false), Event::CtrlL)}));
  if (!small) body.push_back(text(" Saved on this machine  ·  F5 F6 F7 play  ·  F8 stop") | color(palette::dim));
  return pane("Timing", vbox(std::move(body)) | size(WIDTH, EQUAL, w), palette::border);
}
Hints TimingPanel::hints() const {
  return {{"↑↓", "Select"},    {"←→", "Change"},    {"0–4", "Bars"},   {"Spc", "Test"},
          {"t", "Accent"},     {"f", "File"},       {"d", "Built in"}, {"Esc", "Back"},
          {"a", "Count when"}, {"s", "Split beat"}, {"− +", "Level"},  {"^W", "Overdub"}};
}
}  // namespace ion::ui
