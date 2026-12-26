#include "ui/reference_panel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <ftxui/dom/canvas.hpp>

#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
using namespace std::chrono_literals;
constexpr const char* modes[] = {"Stereo", "Mono", "Side", "Left", "Right"};
constexpr const char* channels[] = {"Stereo", "Mid", "Side", "Left", "Right"};
std::string seconds(double value) {
  const int ticks = static_cast<int>(std::lround(value * 100.));
  return std::to_string(ticks / 6000) + ":" + padded(ticks / 100 % 60) + "." + padded(ticks % 100);
}
std::string db(double value, int digits = 1) {
  return std::isfinite(value) && value > -144. ? decimal(value, digits) : "—";
}
std::string diff(double a, double b, int digits = 1) {
  if (a <= -144 || b <= -144) return "—";
  auto v = a - b;
  if (std::abs(v) < (digits == 1 ? .05 : .005)) v = 0;
  return (v > 0 ? "+" : "") + decimal(v, digits);
}
double loudness(float x) {
  return x > -100 ? x : -160.;
}
double amp(float x) {
  return x > 0 ? 20. * std::log10(x) : -160.;
}
Element field(std::string value, int w, Color ink) {
  return hbox({filler(), text(std::move(value)) | color(ink)}) | size(WIDTH, EQUAL, w);
}
}  // namespace
ReferencePanel::~ReferencePanel() {
  cancel_.store(true);
  if (job_.valid()) job_.wait();
}
void ReferencePanel::open(Context& c, const std::string& file) {
  invalidate(c);
  if (generation_ != c.session.projectGeneration() || path_.empty()) {
    generation_ = c.session.projectGeneration();
    row_ = c.cursor.global(c.session);
    offset_ = 0;
    path_.clear();
  }
  row_ = std::clamp(row_, 0, std::max(0, c.session.song().totalRows() - 1));
  visible_ = true;
  if (!file.empty()) {
    path_ = file;
    offset_ = 0;
  }
}
void ReferencePanel::stop(Context& c) {
  cancel_.store(true);
  autoplay_ = false;
  if (playing_) c.module.monitor().comparison().stop();
  playing_ = false;
}
void ReferencePanel::invalidate(Context& c) {
  stop(c);
  result_.reset();
  error_.clear();
}
void ReferencePanel::leave(Context& c) {
  invalidate(c);
  visible_ = false;
}
void ReferencePanel::tick(Context& c) {
  if (visible_ && generation_ != c.session.projectGeneration()) leave(c);
  if (job_.valid() && job_.wait_for(0ms) == std::future_status::ready) {
    try {
      auto item = job_.get();
      if (!cancel_.load() && visible_) {
        result_ = std::move(item);
        if (autoplay_) play(c);
      }
    } catch (const std::exception& e) {
      if (!cancel_.load() && visible_) error_ = e.what();
    }
    autoplay_ = false;
  }
  if (playing_ && !c.module.monitor().comparison().playing()) playing_ = false;
}
void ReferencePanel::choose(Context& c) {
  stop(c);
  prompt(
      c, "Reference file · Tab completes · relative to project", path_,
      [this](Context& ctx, const std::string& file) {
        invalidate(ctx);
        if (file != path_) offset_ = 0;
        path_ = file;
      },
      true);
}
void ReferencePanel::play(Context& c) {
  if (c.session.take() || c.session.followsClock()) {
    c.flash = "Finish recording and disable MIDI sync with F10 before auditioning";
    return;
  }
  auto& player = c.module.monitor().comparison();
  if (playing_)
    player.select(alternative_);
  else {
    c.session.stop();
    player.play(result_->audio, alternative_, matched_ && result_->audio->measurable());
    playing_ = true;
  }
}
void ReferencePanel::measure(Context& c, bool playAfter) {
  if (path_.empty()) {
    choose(c);
    return;
  }
  tick(c);
  if (job_.valid()) {
    if (!cancel_.load())
      autoplay_ = playAfter;
    else
      c.flash = "Stopping renderer · try again shortly";
    return;
  }
  invalidate(c);
  try {
    const auto path = c.session.resolveSample(path_);
    if (!std::filesystem::is_regular_file(path))
      throw std::runtime_error("Choose an existing audio file with o or Ctrl+B then J");
    const auto renderer = std::filesystem::read_symlink("/proc/self/exe").parent_path() / "ion-song";
    if (!std::filesystem::is_regular_file(renderer)) throw std::runtime_error("Build ion-song beside ion to compare");
    cancel_.store(false);
    autoplay_ = playAfter;
    job_ =
        std::async(std::launch::async, [this, renderer, path, project = c.session.name(), document = c.session.toJson(),
                                        range = ListenRange{row_, bars_}, offset = offset_] {
          return compareReference(renderReference(renderer, project, document, range, cancel_), path, offset, &cancel_);
        });
  } catch (const std::exception& e) {
    error_ = e.what();
  }
}
bool ReferencePanel::handle(Context& c, const Event& e) {
  const auto k = [&](char ch) { return e == Event::Character(ch); };
  const auto& song = c.session.song();
  const auto end = std::max(0, song.totalRows() - 1);
  auto& monitor = c.module.monitor();
  if (e == Event::Escape || k('j'))
    leave(c);
  else if (k('o'))
    choose(c);
  else if (e == Event::Return)
    measure(c, false);
  else if (k('a') || k('b') || k(' ')) {
    if (k(' ')) {
      if (playing_)
        alternative_ = !alternative_;
      else if (autoplay_ && job_.valid()) {
        stop(c);
        return true;
      }
    } else
      alternative_ = k('b');
    if (result_)
      play(c);
    else
      measure(c, true);
  } else if (k('r'))
    monitor.comparison().rewind();
  else if (k('h')) {
    if (result_ && !result_->audio->measurable())
      c.flash = "Both sides need measurable programme loudness";
    else {
      matched_ = !matched_;
      if (playing_) monitor.comparison().match(matched_);
    }
  } else if (k('m'))
    monitor.select(static_cast<Listen>((static_cast<int>(monitor.mode()) + 1) % 5));
  else if (k('i'))
    monitor.dim(!monitor.dimmed());
  else if (k('x'))
    monitor.reset();
  else if (e == Event::Tab || e == Event::TabReverse)
    spectrum_ = !spectrum_;
  else if (k('t')) {
    if (spectrum_) channel_ = static_cast<SpectrumChannel>((static_cast<int>(channel_) + 1) % 5);
    spectrum_ = true;
  } else if (e == Event::ArrowDown || e == Event::ArrowUp || e == Event::Home || e == Event::End) {
    spectrum_ = true;
    const int count = result_ ? static_cast<int>(result_->stats[0].spectrum.bands.size()) : 13;
    band_ = std::clamp(e == Event::Home  ? 0
                       : e == Event::End ? count - 1
                                         : band_ + (e == Event::ArrowDown ? 1 : -1),
                       0, count - 1);
  } else if (k('e')) {
    promptNumber(c, "Reference start · seconds", offset_, 0, 86399.999, [this](Context& ctx, double offset) {
      if (offset != offset_) invalidate(ctx);
      offset_ = offset;
    });
  } else if (k('g')) {
    promptNumber(
        c, "Mix start · song row", row_, 0, end,
        [this](Context& ctx, double row) {
          if (row != row_) invalidate(ctx);
          row_ = static_cast<int>(row);
        },
        true);
  } else {
    const auto row = row_, bars = bars_;
    const auto offset = offset_;
    if (e == Event::ArrowLeft || e == Event::ArrowRight || e == kShiftRight || e == kShiftLeft)
      offset_ = std::clamp(offset_ + (e == kShiftRight        ? 10.
                                      : e == kShiftLeft       ? -10.
                                      : e == Event::ArrowLeft ? -1.
                                                              : 1.),
                           0., 86399.999);
    else if (k('[') || k(']'))
      row_ = std::clamp(row_ + (k('[') ? -1 : 1) * song.rowsPerBeat * song.beatsPerBar, 0, end);
    else if (k('c'))
      row_ = std::clamp(c.cursor.global(c.session), 0, end);
    else if (k('-') || k('+') || k('='))
      bars_ = std::clamp(bars_ + (k('-') ? -1 : 1), 1, 16);
    else
      return false;
    if (offset != offset_ || row != row_ || bars != bars_) invalidate(c);
  }
  return true;
}
Hints ReferencePanel::hints() const {
  return {{"o", "File"},          {"⏎", "Measure"},
          {"Spc", "Play / swap"}, {"F8", "Stop"},
          {"h", "Match"},         {"Tab", "Levels / bands"},
          {"Esc", "Bus"},         {"a b", "Hear mix / file"},
          {"r", "Restart loop"},  {"c", "Use cursor"},
          {"g", "Mix row"},       {"[ ]", "Move one bar"},
          {"+ −", "Bar count"},   {"←→", "File ±1 s"},
          {"⇧←→", "File ±10 s"},  {"e", "File seconds"},
          {"t", "Band channel"},  {"↑↓", "Band"},
          {"m", "Monitor mode"},  {"i", "Dim"},
          {"x", "Stereo"},        {"^B", "Browse → J"}};
}

Element ReferencePanel::levels(Context& c) {
  const auto& a = result_->stats[0];
  const auto& b = result_->stats[1];
  auto table = Elements{hbox({text("  Original levels ") | size(WIDTH, EQUAL, 21) | color(palette::dim),
                              field("A  MIX", 9, palette::value), field("B  FILE", 10, palette::lilac),
                              field("Δ A−B", 9, palette::dim)})};
  auto metric = [&](const std::string& key, double x, double y, int digits = 1) {
    const auto tint = table.size() % 2 ? palette::surface : palette::bg;
    table.push_back(
        hbox({text("  " + key) | size(WIDTH, EQUAL, 21), field(db(x, digits), 9, palette::value),
              field(db(y, digits), 10, palette::lilac), field(diff(x, y, digits), 9, palette::text), text(" ")}) |
        bgcolor(tint));
  };
  metric("Integrated  LUFS", loudness(a.integrated), loudness(b.integrated));
  metric("True peak   dBTP", amp(a.truePeak), amp(b.truePeak));
  metric("Max short   LUFS", loudness(a.maxShort), loudness(b.maxShort));
  metric("Max moment  LUFS", loudness(a.maxMomentary), loudness(b.maxMomentary));
  metric("Range       LU", a.range < 0 ? -160 : a.range, b.range < 0 ? -160 : b.range);
  const auto plr = [](const ReferenceStats& s) {
    return s.integrated > -100 && s.truePeak > 0 ? amp(s.truePeak) - s.integrated : -160.;
  };
  metric("Peak / I    dB", plr(a), plr(b));
  metric("Correlation", a.stereoEnergy ? a.correlation : -160, b.stereoEnergy ? b.correlation : -160, 2);
  const auto rms = [](double power) { return power > 0 ? 10. * std::log10(power) : -160.; };
  metric("Mid RMS     dBFS", rms(a.spectrum.total.mid), rms(b.spectrum.total.mid));
  metric("Side RMS    dBFS", rms(a.spectrum.total.side), rms(b.spectrum.total.side));
  if (c.height >= 22) metric("Sample peak dBFS", amp(a.samplePeak), amp(b.samplePeak));
  if (c.height >= 23)
    metric("True peak at  s", a.truePeak > 0 ? a.peakFrame / kSampleRate : -160,
           b.truePeak > 0 ? b.peakFrame / kSampleRate : -160, 2);
  if (c.height >= 24)
    metric("Match trim   dB", result_->audio->measurable() ? result_->matchDb(0) : -160.,
           result_->audio->measurable() ? result_->matchDb(1) : -160.);
  if (c.width < 82 && c.height < 30) return hbox({filler(), vbox(std::move(table)), filler()});
  const bool stacked = c.width < 82;
  const int lines = std::clamp(c.height - (stacked ? 26 : 12), 3, 48);
  const int w = 2 * std::clamp(c.width - (stacked ? 10 : 62), 18, 384);
  const int h = lines * 4;
  Canvas plot(w, h);
  const auto y = [h](double lu) { return std::clamp(static_cast<int>(std::lround(-lu / 48. * (h - 1))), 0, h - 1); };
  Elements labels;
  for (int i = 0; i < lines; ++i) {
    const auto level = -std::lround(i * 48. / lines);
    const bool label = i % std::max(1, lines / 5) == 0;
    if (label)
      for (int x = 0; x < w; x += 3) plot.DrawPoint(x, i * 4, true, palette::border);
    labels.push_back(field(label ? std::to_string(level) + " " : " ", 5, palette::dim));
  }
  if (playing_) {
    const auto pos = c.module.monitor().comparison().position();
    const auto x = std::clamp(static_cast<int>(pos * w / result_->audio->frames()), 0, w - 1);
    for (int i = 0; i < h; i += 2) plot.DrawPoint(x, i, true, palette::accent);
  }
  auto line = [&](const ReferenceStats& stats, Color ink) {
    int last = -1, prev = 0;
    const auto length = stats.history.size();
    for (std::size_t i = 0; i < length; ++i) {
      const auto& block = stats.history[i];
      const auto x = static_cast<int>((i + 1) * (w - 1) / length);
      const auto level = block.momentary;
      if (level <= -100) {
        last = -1;
        continue;
      }
      const auto py = y(level);
      if (last >= 0)
        plot.DrawPointLine(prev, last, x, py, ink);
      else
        plot.DrawPoint(x, py, true, ink);
      prev = x;
      last = py;
    }
  };
  // Keep the selected side visible when the two traces coincide.
  line(alternative_ ? a : b, alternative_ ? palette::value : palette::lilac);
  line(alternative_ ? b : a, alternative_ ? palette::lilac : palette::value);
  auto chart = vbox({text("     Momentary  ·  LUFS") | color(palette::dim),
                     hbox({vbox(std::move(labels)), canvas(std::move(plot))}),
                     hbox({text("     0"), filler(), text(seconds(double(result_->audio->frames()) / kSampleRate))}) |
                         color(palette::dim)});
  if (stacked) return vbox({vbox(std::move(table)), chart});
  return hbox({vbox(std::move(table)), text(" "), chart | flex});
}
Element ReferencePanel::bands(Context& c) {
  const auto& r = *result_;
  const auto& data = r.stats[0].spectrum.bands;
  const bool match = matched_ && r.audio->measurable();
  const auto w = std::clamp((c.width - 49) / 2, 4, 80);
  const int n = static_cast<int>(data.size());
  const int visible = std::clamp(c.height - 12, 1, n);
  const int first = std::clamp(band_ - visible / 2, 0, n - visible);
  Elements lines{
      hbox({c.button(badge(std::string("t ") + channels[static_cast<int>(channel_)], palette::green, false),
                     Event::Character('t')) |
                size(WIDTH, EQUAL, 16),
            field("A mix", 9, palette::value), field("B file", 9, palette::lilac), field("Δ dB", 8, palette::dim),
            text("    "), text("−12"), filler(), text("0"), filler(), text("+12  ")})};
  auto hz = [](double value) {
    return value >= 1000. ? decimal(value / 1000., std::fmod(value, 1000.) > 0 ? 1 : 0) + "k" : decimal(value, 0);
  };
  for (int i = first; i < first + visible; ++i) {
    const auto x = r.bandDb(0, i, channel_, match), y = r.bandDb(1, i, channel_, match);
    const bool valid =
        data[i].energy.power(channel_) > 1e-12 && r.stats[1].spectrum.bands[i].energy.power(channel_) > 1e-12;
    const auto delta = valid ? x - y : 0.;
    const int len = std::clamp(static_cast<int>(std::round(std::abs(delta) * w / 12.)), 0, w);
    const auto ink = delta >= 0 ? palette::value : palette::lilac;
    auto half = [&](bool right) {
      auto blank = text(std::string(w, ' ')) | bgcolor(palette::surface);
      if (!len || right != (delta > 0)) return blank;
      auto block = text(std::string(len, ' ')) | bgcolor(ink);
      auto rest = text(std::string(w - len, ' ')) | bgcolor(palette::surface);
      return right ? hbox({block, rest}) : hbox({rest, block});
    };
    const auto name = hz(data[i].lowHz) + "–" + hz(data[i].highHz);
    auto line =
        hbox({text(i == band_ ? " ▸" : "  ") | color(palette::accent),
              text(name + " Hz") | size(WIDTH, EQUAL, 14) | color(i == band_ ? palette::accent : palette::text),
              field(db(x), 9, palette::value), field(db(y), 9, palette::lilac), field(valid ? diff(x, y) : "—", 8, ink),
              text("   "), half(false), text("│") | color(palette::dim), half(true)}) |
        bgcolor(i == band_ ? palette::raised : palette::bg);
    lines.push_back(c.item(std::move(line), [this, i](Context&) { band_ = i; }, {}, std::nullopt));
  }
  lines.push_back(
      text(std::string("  ") + (match ? "Matched" : "Original") + " RMS dBFS    ← more in file    ·    more in mix →") |
      color(palette::dim));
  return vbox(std::move(lines));
}
Element ReferencePanel::render(Context& c) {
  const auto& monitor = c.module.monitor();
  auto button = [&](char key, const std::string& label, Color ink, bool on = false) {
    return c.button(badge(label, ink, on), Event::Character(key));
  };
  auto listen = std::string(modes[static_cast<int>(monitor.mode())]) + (monitor.dimmed() ? " −18" : "");
  const bool canMatch = !result_ || result_->audio->measurable();
  auto status = job_.valid() ? (cancel_.load() ? "Stopping"
                                : autoplay_    ? "Preparing loop"
                                               : "Measuring")
                : playing_   ? (alternative_ ? "▶ B FILE" : "▶ A MIX")
                : result_    ? "Snapshot"
                             : "Ready";
  Elements frame{
      hbox({badge("REFERENCE", palette::lilac), text(" "),
            badge(status, playing_ ? palette::green : palette::dim, false), filler(),
            c.button(badge(spectrum_ ? "Tab Bands" : "Tab Levels", palette::value, false), Event::Tab),
            button('h', canMatch ? (matched_ ? "h Matched" : "h Original") : "h No match",
                   canMatch && matched_ ? palette::green : palette::dim),
            button('m', "m " + listen,
                   monitor.dimmed() || monitor.mode() != Listen::Stereo ? palette::accent : palette::text)}),
      hbox({button('a', "a  MIX ", palette::value, !alternative_),
            button('g', "g row " + std::to_string(row_), palette::text), button('c', "c cursor", palette::dim),
            text("  [ ] shift   ") | color(palette::dim), button('-', "-", palette::dim),
            text(" " + std::to_string(bars_) + (bars_ == 1 ? " bar " : " bars ")) | color(palette::value),
            button('+', "+", palette::dim), filler(),
            c.button(badge("⏎ Measure", palette::accent, false), Event::Return)}),
      hbox({button('b', "b  FILE", palette::lilac, alternative_), button('e', "e " + seconds(offset_), palette::text),
            text(" ←→ ") | color(palette::dim),
            button('o',
                   path_.empty() ? "o Choose a local audio file" : "o " + fitTail(path_, std::max(16, c.width - 32)),
                   palette::lilac)}),
      separator() | color(palette::borderSubtle)};
  if (result_) {
    const auto& r = *result_;
    auto time = seconds(double(r.audio->frames()) / kSampleRate);
    if (playing_) time = seconds(double(c.module.monitor().comparison().position()) / kSampleRate) + " / " + time;
    frame.push_back(hbox({text("  " + time) | color(palette::green),
                          text("    " + decimal(r.fileRate / 1000., 1) + " kHz  " + std::to_string(r.fileChannels) +
                               "ch  " + seconds(r.fileDuration)) |
                              color(palette::dim),
                          filler(),
                          text("Monitor trim " + decimal(r.headroom, 1) + " dB ") |
                              color(r.headroom < 0 ? palette::accent : palette::dim)}));
    frame.push_back(spectrum_ ? bands(c) : levels(c));
    frame.push_back(filler());
    if (!r.warnings.empty())
      frame.push_back(text(" " + fit(r.warnings.front(), c.width - 2)) | color(palette::accent));
    else
      frame.push_back(text("  Δ = mix minus file    ·    ⏎ refresh snapshot after edits    ·    F8 stop") |
                      color(palette::dim));
  } else {
    frame.push_back(filler());
    frame.push_back(vbox({text(job_.valid() ? "  Measuring two equal windows…" : "  Compare by ear") | bold |
                              color(palette::accent),
                          text(""), text("  1   o choose a file   ·   or Ctrl+B then J") | color(palette::lilac),
                          text("  2   g set mix row      ·   e set file time in seconds"),
                          text("  3   Enter to measure   ·   Space to listen and switch"), text(""),
                          text("  Up to 30 seconds. Matching only turns down the louder side.") | color(palette::dim),
                          text("  The reference stays out of your project and export.") | color(palette::dim)}) |
                    hcenter);
    frame.push_back(filler());
    if (!error_.empty()) frame.push_back(text(" " + fit(error_, c.width - 2)) | color(palette::record));
  }
  return vbox(std::move(frame));
}
}  // namespace ion::ui
