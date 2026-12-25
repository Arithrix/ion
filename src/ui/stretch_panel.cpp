#include "ui/stretch_panel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>

#include "studio/clip_edit.h"
#include "ui/sample_view.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
constexpr const char* labels[] = {"Output rows", "Pitch st", "Input", "Engine", "Formants"};
constexpr int fields = static_cast<int>(std::size(labels));
std::string timeOf(int64_t frames) {
  return decimal(static_cast<double>(frames) / 48000., 4) + " s";
}
}  // namespace

StretchPanel::~StretchPanel() {
  if (progress_) progress_->cancel = true;
}
void StretchPanel::open(Context& c, int index) {
  if (!canStretch()) {
    c.flash = "Stretch needs librubberband.so.2 · f chooses varispeed Fit";
    return;
  }
  const auto& p = pattern(c);
  songClip_ = c.cursor.songClips;
  const auto& a = (songClip_ ? c.session.song().clips : p.clips).at(index);
  const int rows = songClip_ ? c.session.song().totalRows() : p.rows;
  if (!c.session.clipSample(a.file)) {
    c.flash = "Wait for this clip to load or check its file";
    return;
  }
  c.session.stopPreview();
  c.session.stopSongPreview();
  field_ = 0;
  index_ = index;
  generation_ = c.session.projectGeneration();
  active_ = true;
  maxRows_ = rows - a.row;
  settings_ = initialStretch(a, rows);
  refresh(c);
}

void StretchPanel::close(Context& c) {
  c.session.stopSongPreview();
  active_ = false;
  ready_ = {};
  plan_.reset();
  progress_.reset();
  error_.clear();
}

void StretchPanel::refresh(Context& c) {
  c.session.stopSongPreview();
  ready_ = {};
  plan_.reset();
  error_.clear();
  try {
    plan_ = planStretch(c.session, songClip_ ? -1 : c.cursor.order, index_, settings_);
  } catch (const std::exception& ex) {
    error_ = ex.what();
  }
}

void StretchPanel::set(Context& c, int field, double v) {
  auto before = settings_;
  switch (field) {
    case 0:
      settings_.rows = std::clamp(v, std::min(.001, maxRows_), maxRows_);
      break;
    case 1:
      settings_.pitch = std::clamp(v, -24., 24.);
      break;
    case 2:
      settings_.visible = !settings_.visible;
      break;
    case 3:
      settings_.fine = !settings_.fine;
      break;
    case 4:
      settings_.formants = !settings_.formants;
      break;
  }
  if (before != settings_) refresh(c);
}

void StretchPanel::listen(Context& c, bool processed, bool loop) {
  if (!plan_) return;
  const auto& tr = c.module.transport();
  if (tr.preview.load() && tr.playing.load() && processed == processed_ &&
      (tr.mode.load() == LoopMode::Range) == loop) {
    c.session.stop();
    return;
  }
  loop_ = loop;
  if (processed && !ready_.sample) {
    start(c, false);
    return;
  }
  processed_ = processed;
  auto sample = processed ? ready_.sample : plan_->region.sample;
  const auto& clip = processed ? plan_->after : plan_->before;
  auto temp = isolatedClip(c.session.song(), songClip_ ? -1 : c.cursor.order, clip);
  auto timeline = compileTimeline(temp, {}, [&](const std::string& file) { return file == clip.file ? sample : nullptr; });
  if (timeline->regions.empty()) return;
  PlayRequest play;
  play.mode = loop ? LoopMode::Range : LoopMode::Once;
  play.row = static_cast<int>(clip.row);
  play.previewFrom = clip.row;
  play.previewEnd = timeline->rowAt(timeline->regions.front().end);
  c.session.previewPlan(std::move(timeline), play);
  c.flash =
      processed ? "Hearing processed clip · a compares original" : "Hearing original clip · Space compares result";
}

void StretchPanel::start(Context& c, bool write) {
  if (busy() || !plan_) return;
  c.session.stopSongPreview();
  if (write && c.session.name().empty()) {
    c.flash = "Save the project under a name first";
    return;
  }
  writing_ = write;
  progress_ = std::make_shared<StretchProgress>();
  error_.clear();
  const auto folder = c.session.paths().projectDir(c.session.name()) / "samples";
  try {
    job_ = std::async(std::launch::async, [plan = *plan_, progress = progress_, cached = ready_, folder, write] {
      Job product;
      product.result = cached.sample ? cached : stretchAudio(plan, *progress);
      if (write && !progress->cancel.load())
        product.file = std::make_unique<StretchFile>(folder, *product.result.sample);
      return product;
    });
  } catch (const std::exception& ex) {
    error_ = ex.what();
  }
}

void StretchPanel::tick(Context& c) {
  if (!busy() || job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  const bool cancelled = progress_->cancel.load() || generation_ != c.session.projectGeneration();
  try {
    auto product = job_.get();
    if (!cancelled) {
      ready_ = std::move(product.result);
      if (product.file) {
        c.session.commitEdit();
        applyStretch(c.session, *plan_, *product.file);
        c.session.commitEdit();
        c.flash = "Stretched to a new WAV · source kept · Ctrl+Z restores it";
        close(c);
      } else
        listen(c, true, loop_);
    }
  } catch (const std::exception& ex) {
    error_ = ex.what();
  }
  if (cancelled) {
    close(c);
    c.flash = "Stretch cancelled · original clip retained";
  }
}

bool StretchPanel::handle(Context& c, const Event& e) {
  if (e == Event::Escape) {
    if (busy())
      progress_->cancel = true;
    else
      close(c);
    return true;
  }
  if (e == Event::Character('?') || e == Event::CtrlS || e == Event::F8 || e == Event::Character('p')) return false;
  if (busy()) {
    c.flash = "Processing audio · Esc cancels";
    return true;
  }
  if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::Tab || e == Event::TabReverse)
    field_ = (field_ + (e == Event::ArrowUp || e == Event::TabReverse ? -1 : 1) + fields) % fields;
  else if (auto delta = nudgeOf(e); delta.direction) {
    double v = field_ == 0 ? settings_.rows : settings_.pitch;
    double step = field_ == 0 ? (delta.coarse ? c.session.song().rowsPerBeat : 1.) : (delta.coarse ? 12. : 1.);
    set(c, field_, v + step * delta.direction);
  } else if (e == Event::Character('g')) {
    if (field_ >= 2)
      set(c, field_, 0);
    else {
      const bool rows = field_ == 0;
      promptNumber(c, labels[field_], rows ? settings_.rows : settings_.pitch, rows ? .001 : -24, rows ? maxRows_ : 24,
                   [this, field = field_](Context& ctx, double v) { set(ctx, field, v); });
    }
  } else if (e == Event::Character('a'))
    listen(c, false, false);
  else if (e == Event::Character(' '))
    listen(c, true, false);
  else if (e == Event::Character('o'))
    listen(c, true, true);
  else if (e == Event::Return)
    start(c, true);
  else if (e == Event::Character('r')) {
    const auto& p = pattern(c);
    settings_ = initialStretch((songClip_ ? c.session.song().clips : p.clips).at(index_),
                               songClip_ ? c.session.song().totalRows() : p.rows);
    refresh(c);
  } else
    c.flash = "Enter applies a new copy · Esc returns to the original";
  return true;
}
Hints StretchPanel::hints() const {
  if (busy()) return {{"Esc", "Cancel"}};
  return {{"Spc", "Hear result"}, {"a", "Original"}, {"g", "Set"},   {"⏎", "Apply copy"},
          {"Esc", "Cancel"},      {"o", "Loop"},     {"r", "Reset"}, {"↑↓ ←→", "Pick / adjust"}};
}

Element StretchPanel::render(Context& c) {
  const auto& p = pattern(c);
  const auto& a = (songClip_ ? c.session.song().clips : p.clips).at(index_);
  Elements options;
  const std::string values[] = {decimal(settings_.rows, 4), decimal(settings_.pitch, 3),
                                settings_.visible ? "Edited clip" : "File window", settings_.fine ? "Fine" : "Fast",
                                settings_.formants ? "Preserve" : "Shift"};
  for (int i = 0; i < fields; ++i)
    options.push_back(c.value(
        paramRow(labels[i], values[i], i == field_, 14), [this, i](Context&) { field_ = i; }, Event::Character('g')));
  options.push_back(filler());
  options.push_back(text("  g exact   Shift ← → coarse") | color(palette::dim));
  Elements help;
  if (plan_) {
    help.push_back(text("  " + timeOf(plan_->inputFrames) + "  →  " + timeOf(plan_->outputFrames)) | bold |
                   color(palette::value));
    help.push_back(text("  " + decimal(plan_->ratio(), 4) + "× duration") | color(palette::lilac));
    help.push_back(text(""));
  }
  if (field_ == 0) {
    help.push_back(text("  Change time independently of pitch."));
    help.push_back(text("  Up to " + decimal(maxRows_, 3) + " rows from here."));
  } else if (field_ == 1) {
    help.push_back(text("  0 keeps pitch. Try ±12 for an octave."));
    help.push_back(text("  Use g for fractions of a semitone."));
  } else if (field_ == 2) {
    help.push_back(text("  File window uses offset and source span."));
    help.push_back(text("  Edited clip includes trims, speed,"));
    help.push_back(text("  loops and reverse as heard."));
  } else if (field_ == 3) {
    help.push_back(text("  Fine gives more detail."));
    help.push_back(text("  Fast takes less processing time."));
  } else {
    help.push_back(text("  Preserve can keep voices natural"));
    help.push_back(text("  when changing pitch."));
  }
  help.push_back(filler());
  const auto& tr = c.module.transport();
  const bool hearing = tr.playing.load() && tr.preview.load();
  auto status = hearing         ? processed_ ? "Hearing result" : "Hearing original"
                : ready_.sample ? "Ready to apply"
                                : "Preview before applying";
  if (busy()) status = progress_->cancel.load() ? "Cancelling…" : writing_ ? "Preparing copy…" : "Stretching…";
  Elements body = {
      studioBar(c, "STRETCH & PITCH"),
      hbox({badge("T" + std::to_string(a.track + 1), palette::lilac),
            text(" " + fit(std::filesystem::path(a.file).filename().string(), std::max(8, c.width - 38))) | bold,
            filler(), badge(status, busy() ? palette::accent : palette::green)}),
      hbox({pane("Settings", vbox(options), true) | size(WIDTH, EQUAL, 33),
            pane("Time / pitch", vbox(help), false) | flex}) |
          flex};
  if (!error_.empty())
    body.push_back(text(" " + fit(error_, c.width - 2)) | bold | color(palette::record));
  else if (busy()) {
    const float done = progress_->done.load();
    body.push_back(hbox({text(" " + padded(static_cast<int>(std::round(done * 100)), 3) + "% "),
                         valueBar(done, std::max(2, c.width - 7), palette::value, false)}));
  } else if (ready_.sample) {
    body.push_back(text(" " + waveformText(*ready_.sample, std::max(3, c.width - 2))) | color(palette::value));
  } else
    body.push_back(text(" Space previews in memory · a hears the original") | color(palette::value));
  body.push_back(text(songClip_ ? " Enter writes a separate WAV and replaces this song clip"
                                : " Enter writes a separate WAV and replaces this clip in pattern " + fit(p.id, 10)) |
                 color(palette::accent));
  body.push_back(text(songClip_ ? " Only this region changes · Ctrl+Z restores the source"
                                : " All uses of this pattern change · Ctrl+Z restores the source") |
                 color(palette::dim));
  return vbox(body);
}
}  // namespace ion::ui
