#include "ui/print_panel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <stdexcept>

#include "project/changes.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
using namespace std::chrono_literals;
constexpr const char* labels[] = {"Source",   "Tap",   "Start row", "End excl.", "Tail",    "Preroll",
                                  "Print to", "Track", "Pad",       "Layer",     "Mute src"};
constexpr const char* outputs[] = {"Song clip", "Sampler", "Drum pad", "File only"};
constexpr const char* taps[] = {"Post fader", "Dry + clips", "Instrument"};
const char* toggle(bool x) {
  return x ? "On" : "Off";
}

std::string scopeName(Context& c, int s) {
  if (s < c.session.trackCount()) return "T" + std::to_string(s + 1) + " · " + trackLabel(c, s);
  if (s == kMasterScope) return "Master";
  if (s == kDelayScope) return "Delay return";
  if (s == kReverbScope) return "Reverb return";
  return "Group " + std::to_string(s - kFirstGroup + 1);
}
}  // namespace

PrintPanel::~PrintPanel() {
  cancel_.store(true);
  if (worker_.valid()) worker_.wait();
}

void PrintPanel::open(Context& c, int first, int end) {
  if (c.session.take() || c.session.review()) {
    c.flash = "Finish the recording before printing";
    return;
  }
  if (worker_.valid()) {
    c.flash = "Previous print stopping · try again shortly";
    return;
  }
  active_ = true;
  field_ = Source;
  first_ = first;
  end_ = end;
  rows_ = c.session.song().totalRows();
  tracks_ = c.session.trackCount();
  source_ = {c.track, PrintTap::Post, first, end};
  target_ = {};
  const int free = availablePrintTrack(c.session, c.track);
  if (free < 0)
    target_.kind = PrintTo::File;
  else
    target_.track = free;
  refresh(c);
}

void PrintPanel::stop(Context& c) {
  cancel_.store(true);
  if (playing_) c.module.monitor().comparison().stop();
  playing_ = false;
}
void PrintPanel::invalidate(Context& c) {
  stop(c);
  preview_ = {};
  document_.clear();
}
void PrintPanel::close(Context& c) {
  active_ = false;
  invalidate(c);
}
void PrintPanel::refresh(Context& c) {
  error_.clear();
  invalid_.clear();
  plan_.reset();
  try {
    plan_ = planPrint(c.session, source_, target_);
  } catch (const std::exception& e) {
    invalid_ = e.what();
  }
  if (!enabled(field_)) field_ = Output;
}
bool PrintPanel::enabled(int field) const {
  switch (field) {
    case Tap:
      return source_.scope < kMaxTracks;
    case Strip:
      return target_.kind != PrintTo::File;
    case Pad:
      return target_.kind == PrintTo::Drum;
    case Layer:
      return target_.kind == PrintTo::Clip;
    case Mute:
      return target_.kind == PrintTo::Clip && source_.scope < kMaxTracks && source_.scope != target_.track;
    default:
      return true;
  }
}

PrintPanel::Bounds PrintPanel::bounds(int field) const {
  switch (field) {
    case Source:
      return {double(scopeSlot(source_.scope, tracks_) + 1), 1, double(scopeSlots(tracks_))};
    case Tap:
      return {double(static_cast<int>(source_.tap)), 0, 2};
    case First:
      return {double(source_.from), 0, double(source_.end - 1)};
    case End:
      return {double(source_.end), double(source_.from + 1), double(rows_)};
    case Tail:
      return {source_.tail, 0, 60};
    case Lead:
      return {double(source_.preroll), 0, 1};
    case Output:
      return {double(static_cast<int>(target_.kind)), 0, 3};
    case Strip:
      return {double(target_.track + 1), 1, double(tracks_)};
    case Pad:
      return {double(target_.pad + 1), 1, DrumEngine::kPads};
    case Layer:
      return {double(target_.layer), 0, 1};
    default:
      return {double(target_.muteSource), 0, 1};
  }
}

void PrintPanel::set(Context& c, int field, double v) {
  if (worker_.valid() || !enabled(field)) return;
  auto prev = source_;
  const auto limit = bounds(field);
  v = std::clamp(v, limit.low, limit.high);
  int n = static_cast<int>(v);
  switch (field) {
    case Source:
      source_.scope = scopeAt(n - 1, tracks_);
      break;
    case Tap:
      source_.tap = static_cast<PrintTap>(n);
      break;
    case First:
      source_.from = n;
      break;
    case End:
      source_.end = n;
      break;
    case Tail:
      source_.tail = v;
      break;
    case Lead:
      source_.preroll = n != 0;
      break;
    case Output:
      target_.kind = static_cast<PrintTo>(n);
      break;
    case Strip:
      target_.track = n - 1;
      break;
    case Pad:
      target_.pad = n - 1;
      break;
    case Layer:
      target_.layer = n != 0;
      break;
    case Mute:
      target_.muteSource = n != 0;
      break;
  }
  if (!enabled(Tap)) source_.tap = PrintTap::Post;
  if (!enabled(Pad)) target_.pad = 0;
  if (!enabled(Layer)) target_.layer = false;
  if (!enabled(Mute)) target_.muteSource = false;
  if (prev != source_) invalidate(c);
  refresh(c);
}

void PrintPanel::play(Context& c) {
  if (c.session.followsClock() || c.session.take()) {
    c.flash = "End recording and disable MIDI sync with F10 to listen";
    return;
  }
  c.session.stop();
  c.module.monitor().comparison().play(preview_.audio, false, false);
  playing_ = true;
}
void PrintPanel::start(Context& c, bool write) {
  if (!write && playing_) {
    stop(c);
    return;
  }
  stop(c);
  refresh(c);
  if (write && !plan_) return;
  try {
    if (c.session.take() || c.session.review()) throw std::runtime_error("Finish the recording first");
    if (!write && c.session.followsClock()) throw std::runtime_error("Disable MIDI sync with F10 to listen");
    const auto renderer = std::filesystem::read_symlink("/proc/self/exe").parent_path() / "ion-song";
    if (!std::filesystem::is_regular_file(renderer)) throw std::runtime_error("Build ion-song beside ion to print");
    auto next = c.session.toJson();
    if (preview_.audio && !sameProjectContent(document_, next)) {
      invalidate(c);
      if (write) throw std::runtime_error("Project changed · listen again or press Enter to render the new mix");
    }
    if (preview_.audio && !write) {
      play(c);
      return;
    }
    document_ = std::move(next);
    auto project = c.session.name();
    auto root = c.session.paths().projectDir(project);
    cancel_.store(false);
    writing_ = write;
    worker_ = std::async(std::launch::async, [this, write, renderer, project, root, document = document_,
                                              source = source_, audio = preview_.audio, peaks = preview_.peaks] {
      Job job;
      if (audio) {
        job.audio = audio;
        job.peaks = peaks;
      } else {
        job.audio = std::make_shared<Comparison>();
        auto& a = job.audio->side[0];
        a = renderPrint(renderer, project, document, source, cancel_);
        for (size_t j = 0; j < job.peaks.size(); ++j) {
          if (cancel_.load()) throw std::runtime_error("Print cancelled");
          for (size_t i = j * a.frames() / job.peaks.size(); i < (j + 1) * a.frames() / job.peaks.size(); ++i)
            job.peaks[j] = std::max({job.peaks[j], std::abs(a.stereo[i * 2]), std::abs(a.stereo[i * 2 + 1])});
        }
      }
      if (write && !cancel_.load()) job.file = std::make_unique<PrintFile>(root, source, job.audio->side[0], &cancel_);
      return job;
    });
  } catch (const std::exception& e) {
    error_ = e.what();
  }
}

void PrintPanel::publish(Context& c) {
  auto stage = std::move(preview_.file);
  if (!stage || c.session.take() || c.session.review()) throw std::runtime_error("Print interrupted");
  planPrint(c.session, source_, target_);
  auto file = stage->publish();
  c.session.commitEdit();
  placePrint(c.session, source_, target_, file);
  stage->commit();
  c.session.commitEdit();
  c.flash = "Printed · " + file;
  close(c);
  if (target_.kind == PrintTo::File) return;
  c.track = target_.track;
  if (target_.kind == PrintTo::Clip) {
    c.cursor.seek(c.session, source_.from);
    c.cursor.songClips = true;
    c.clipIndex = static_cast<int>(c.session.song().clips.size()) - 1;
    c.request = Context::Request::ShowClips;
  } else {
    c.pad[c.track] = target_.pad;
    c.request = Context::Request::ShowInstrument;
  }
}

void PrintPanel::tick(Context& c) {
  if (worker_.valid() && worker_.wait_for(0ms) == std::future_status::ready) {
    try {
      auto job = worker_.get();
      if (!cancel_.load() && active_) {
        if (!sameProjectContent(c.session.toJson(), document_)) {
          invalidate(c);
          error_ = "Project changed during rendering · try again";
          return;
        }
        preview_ = std::move(job);
        if (writing_)
          publish(c);
        else
          play(c);
      }
    } catch (const std::exception& e) {
      if (!cancel_.load() && active_) error_ = e.what();
    }
  }
  if (playing_ && !c.module.monitor().comparison().playing()) playing_ = false;
}

bool PrintPanel::handle(Context& c, const Event& e) {
  const auto key = [&](char k) { return e == Event::Character(k); };
  if (key('p') || key('?')) return false;
  if (e == Event::Escape || key('P')) {
    close(c);
    return true;
  }
  if (worker_.valid()) {
    if (key(' '))
      stop(c);
    else
      c.flash = "Rendering · F8 cancels";
    return true;
  }
  if (e == Event::Return || key(' ')) {
    start(c, e == Event::Return);
    return true;
  }
  if (e == Event::Tab || e == Event::TabReverse || e == Event::ArrowUp || e == Event::ArrowDown) {
    const int inc = (e == Event::Tab || e == Event::ArrowDown) ? 1 : -1;
    do field_ = (field_ + Count + inc) % Count;
    while (!enabled(field_));
    return true;
  }
  const auto b = bounds(field_);
  if (key('/')) {
    if (b.high == 1 && b.low == 0)
      set(c, field_, 1 - b.value);
    else if (field_ == Tap || field_ == Output)
      set(c, field_, b.value < b.high ? b.value + 1 : 0);
    else
      promptNumber(
          c, labels[field_], b.value, b.low, b.high,
          [this, field = field_](Context& ctx, double v) { set(ctx, field, v); }, field_ != Tail);
  } else if (auto delta = nudgeOf(e); delta.direction) {
    const double step = field_ == Tail                                       ? (delta.coarse ? 1. : .1)
                        : delta.coarse && (field_ == First || field_ == End) ? c.session.song().rowsPerBeat
                                                                             : 1;
    set(c, field_, b.value + delta.direction * step);
  } else if (key('1') || key('2') || key('3') || key('4')) {
    if (key('4'))
      set(c, Source, scopeSlot(kMasterScope, tracks_) + 1);
    else {
      if (!enabled(Tap)) set(c, Source, c.track + 1);
      set(c, Tap, key('1') ? 2 : key('2') ? 1 : 0);
    }
    field_ = enabled(Tap) ? Tap : Source;
  } else if (key('a') || key('b')) {
    invalidate(c);
    source_.from = key('a') ? 0 : first_;
    source_.end = key('a') ? rows_ : end_;
    refresh(c);
    field_ = First;
  } else if (key('c') || key('s') || key('d') || key('f')) {
    set(c, Output, key('c') ? 0 : key('s') ? 1 : key('d') ? 2 : 3);
    field_ = enabled(Strip) ? Strip : Output;
  } else if (key('l') || key('m') || key('r')) {
    const int field = key('r') ? Lead : key('l') ? Layer : Mute;
    if (enabled(field)) {
      set(c, field, 1 - bounds(field).value);
      field_ = field;
    } else
      c.flash = "Layer and mute apply to a song clip on another strip";
  } else if (key('w')) {
    invalidate(c);
    start(c, false);
  } else
    c.flash = "Space listens · Enter prints · Esc closes";
  return true;
}

Hints PrintPanel::hints() const {
  if (worker_.valid()) return {{"F8", "Cancel render"}, {"Esc", "Close"}};
  return {{"Spc", "Listen / stop"},
          {"⏎", "Print"},
          {"Esc", "Back"},
          {"↑ ↓", "Field"},
          {"← →", "Adjust"},
          {"/", "Set"},
          {"1 2 3 4", "Instrument / dry / post / master"},
          {"a b", "All rows / original range"},
          {"r", "Preroll from song start"},
          {"c s d f", "Clip / sampler / drum / file"},
          {"m", "Mute entire source"},
          {"l", "Allow layering on a used track"},
          {"w", "Render a fresh preview"}};
}

std::string PrintPanel::detail() const {
  switch (field_) {
    case Source:
      return "1–8 tracks · 9 master · 10–11 returns · 12–15 groups";
    case Tap:
      return source_.tap == PrintTap::Instrument ? "Instrument alone before clips and mixing"
             : source_.tap == PrintTap::Dry      ? "Notes and clips before the strip"
                                                 : "After this strip, before groups and returns";
    case First:
      return "First absolute row in the arrangement";
    case End:
      return "Stop before this row · Shift+arrows move one beat";
    case Tail:
      return "Let releases and effects ring for up to 60 s";
    case Lead:
      return "Include sustained notes and effects from earlier rows";
    case Output:
      return "c clip · s sampler · d drum pad · f file only";
    case Strip:
      return "Choose a free track or matching instrument";
    case Pad:
      return "Load the print on an empty pad";
    case Layer:
      return "Allow a new clip on a track already in use";
    default:
      return "Mute the whole source, even outside this range";
  }
}

Element PrintPanel::waveform(Context& c, int width) {
  const auto& pair = preview_.audio;
  const auto head =
      !pair || !playing_
          ? -1
          : static_cast<int>(c.module.monitor().comparison().position() * static_cast<size_t>(width) / pair->frames());
  constexpr const char* blocks[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  Elements wave;
  const auto& peaks = preview_.peaks;
  int count = static_cast<int>(peaks.size());
  for (int i = 0; i < width; ++i) {
    const int a = i * count / width;
    const int b = std::max(a + 1, (i + 1) * count / width);
    float peak = *std::max_element(peaks.begin() + a, peaks.begin() + b);
    auto ink = peak > 1 ? palette::record : head >= i ? palette::green : pair ? palette::lilac : palette::border;
    auto level = peak <= 1e-6f ? 0 : std::clamp(static_cast<int>(8.f + std::log2(peak)), 1, 8);
    wave.push_back(i == head ? text("│") | color(palette::value) : text(blocks[level]) | color(ink));
  }
  return c.button(hbox(wave), Event::Character(' '));
}
Element PrintPanel::render(Context& c) {
  const int left = c.width < 78 ? std::clamp(c.width / 2, 23, 32) : 34;
  const int width = std::max(10, c.width - left - 6);
  const bool small = width < 38;
  const auto& pair = preview_.audio;
  const auto tap = static_cast<int>(source_.tap);
  const auto output = static_cast<int>(target_.kind);
  const auto state = worker_.valid() ? (cancel_.load() ? "Stopping…"
                                        : writing_     ? "Printing…"
                                                       : "Rendering…")
                     : playing_      ? "▶ Listening"
                     : pair          ? "Ready"
                                     : "Preview";
  std::string values[] = {scopeName(c, source_.scope),
                          taps[tap],
                          std::to_string(source_.from),
                          std::to_string(source_.end),
                          decimal(source_.tail) + " s",
                          toggle(source_.preroll),
                          outputs[output],
                          scopeName(c, target_.track),
                          std::to_string(target_.pad + 1),
                          toggle(target_.layer),
                          toggle(target_.muteSource)};
  Elements controls;
  for (int i = 0; i < Count; ++i) {
    if (!enabled(i)) continue;
    if (i == Output && c.height >= 22) controls.push_back(separator() | color(palette::border));
    auto row = paramRow(labels[i], fit(values[i], left - 15), i == field_, 11);
    if (!worker_.valid()) row = c.value(row, [this, i](Context&) { field_ = i; }, Event::Character('/'));
    if (field_ == i) row = row | focus;
    controls.push_back(row);
  }
  auto info = [&](std::string s, Color ink = palette::text) { return text(" " + fit(s, width)) | color(ink); };
  const std::string duration = plan_ ? decimal(static_cast<double>(plan_->frames) / kSampleRate) + " s" : "";
  const std::string origin = source_.scope < kMaxTracks ? scopeKey(source_.scope) + " · " + taps[tap] : values[Source];
  Elements right = {info(small ? values[Source] : origin + "  →  " + values[Output], palette::accent) | bold,
                    info("Rows " + values[First] + " → " + values[End] + "   " + duration), waveform(c, width)};
  if (pair) {
    const auto& a = pair->side[0];
    std::string loudness = a.loudness < -70 ? "—" : decimal(a.loudness, 1);
    right.push_back(info(decimal(20 * std::log10(a.peak), 1) + " dBFS  ·  " + loudness + " LUFS",
                         a.peak > 1 ? palette::record : palette::green));
  } else
    right.push_back(info(small ? "48 kHz · 32f · stereo" : "48 kHz stereo · 32-bit float", palette::dim));
  if (c.height >= 22) {
    right.push_back(separator() | color(palette::border));
    if (small) {
      right.push_back(info("1 Instrument   2 Dry", palette::lilac));
      right.push_back(info("3 Post      4 Master", palette::lilac));
      right.push_back(info("a Song   b Selection", palette::dim));
      right.push_back(info("c Clip     s Sampler", palette::lilac));
      right.push_back(info("d Drum        f File", palette::lilac));
    } else {
      right.push_back(info("1 Instrument  2 Dry  3 Post  4 Master", palette::lilac));
      right.push_back(info("a Whole song  b Selection  r Preroll", palette::dim));
      right.push_back(info("c Clip  s Sampler  d Drum  f File", palette::lilac));
    }
  }
  right.push_back(filler());
  if (plan_) {
    for (const auto& warning : plan_->warnings) right.push_back(info(warning, palette::accent));
  }
  if (pair && !pair->side[0].warning.empty()) right.push_back(info(pair->side[0].warning, palette::record));
  Elements buttons;
  if (worker_.valid())
    buttons.push_back(c.button(badge("F8 Cancel", palette::record), Event::F8));
  else {
    buttons.push_back(c.button(badge(playing_ ? "Spc Stop" : "Spc Listen", palette::lilac), Event::Character(' ')));
    buttons.push_back(text("  "));
    buttons.push_back(c.button(badge("⏎ Print", plan_ ? palette::green : palette::border), Event::Return));
  }
  right.push_back(hbox(buttons));
  const std::string message = !error_.empty() ? error_ : !invalid_.empty() ? invalid_ : detail();
  return vbox({studioBar(c, "PRINT"),
               hbox({pane("Resample", vbox(controls) | yframe | flex, true) | size(WIDTH, EQUAL, left),
                     pane(state, vbox(right), playing_ ? palette::green : palette::border) | flex}) |
                   flex,
               text(" " + fit(message, c.width - 2)) |
                   color(!error_.empty() || !invalid_.empty() ? palette::record : palette::value)});
}
}  // namespace ion::ui
