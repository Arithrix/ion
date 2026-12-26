#include "ui/clip_waveform.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <ftxui/dom/canvas.hpp>

#include "studio/clip_edit.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
constexpr double steps[] = {1, .25, .0625, 0};
constexpr const char* stepLabels[] = {"1 row", "¼ row", "¹⁄₁₆ row", "Free"};
}  // namespace

double ClipWaveform::View::row(double fraction) const {
  return std::lerp(from, end, std::clamp(fraction, 0., 1.));
}
ClipWaveform::View ClipWaveform::full() const {
  return {clip_.row, std::min(clip_.row + clip_.length, static_cast<double>(rows_))};
}
ClipWaveform::View ClipWaveform::view() const {
  const auto bounds = full();
  const auto length = std::min(bounds.length(), std::max(1e-8, bounds.length() * fraction_));
  const auto start = std::clamp(left_, bounds.from, std::max(bounds.from, bounds.end - length));
  return {start, start + length};
}

void ClipWaveform::Peak::include(Peak p) {
  for (int ch = 0; ch < 2; ++ch) value[ch] = std::max(value[ch], p.value[ch]);
}
void ClipWaveform::Peak::read(const Sample& source, int64_t from, int64_t end) {
  for (int ch = 0; ch < source.channels; ++ch) {
    const auto* data = source.channel(ch);
    for (int64_t i = from; i < end; ++i) value[ch] = std::max(value[ch], std::abs(data[i]));
  }
}

// Cache peak summaries per source, so drawing and zooming need only scan
// complete blocks and the few samples at either end of each column.
ClipWaveform::Peak ClipWaveform::peak(int64_t first, int64_t end) const {
  Peak result;
  const auto& s = *sample_;
  const auto a = std::clamp<int64_t>(first, 0, s.frames), b = std::clamp<int64_t>(end, 0, s.frames);
  if (b <= a) return result;
  int64_t i = std::min(b, ((a + block - 1) / block) * block);
  result.read(s, a, i);
  for (; i + block <= b; i += block) result.include(peaks_[i / block]);
  result.read(s, i, b);
  return result;
}

ClipWaveform::Peak ClipWaveform::column(const AudioRegion& a, int64_t from, int64_t end) const {
  from = std::max(from, a.start);
  end = std::min(end, a.end);
  if (end <= from) return {};
  const auto length = static_cast<double>(end - from) * a.speed;
  const int64_t count = std::max<int64_t>(1, static_cast<int64_t>(std::ceil(length)));
  if (a.loop && count >= a.samples) return sourcePeak_;
  const auto start = a.position(static_cast<double>(a.reverse ? end - 1 : from));
  const int64_t i = std::clamp<int64_t>(static_cast<int64_t>(start), 0, a.samples - 1);
  auto p = peak(a.first + i, a.first + std::min(i + count, a.samples));
  if (a.loop && i + count > a.samples) p.include(peak(a.first, a.first + (i + count - a.samples)));
  return p;
}

void ClipWaveform::load(Context& c, const Clip& clip) {
  const auto& song = c.session.song();
  const auto& section = song.order[c.cursor.order];
  const auto tempo = section.bpm > 0 ? section.bpm : song.bpm;
  const bool whole = c.cursor.songClips;
  const int rows = whole ? song.totalRows() : pattern(c).rows;
  auto sample = c.session.clipSample(clip.file);
  if (grid_ && whole == songClip_ && (!whole || loaded_.lock() == c.session.songVersion()) && clip == clip_ &&
      sample == sample_ && bpm_ == tempo && beat_ == song.rowsPerBeat && swing_ == song.swing && rows_ == rows)
    return;
  const bool reset = clip.row != clip_.row || clip.length != clip_.length || clip.file != clip_.file ||
                     whole != songClip_ || rows_ != rows;
  clip_ = clip;
  bpm_ = tempo;
  beat_ = song.rowsPerBeat;
  swing_ = song.swing;
  rows_ = rows;
  songClip_ = whole;
  loaded_ = c.session.songVersion();
  if (sample != sample_) {
    sample_ = std::move(sample);
    peaks_.clear();
    if (sample_) {
      peaks_.resize((sample_->frames + block - 1) / block);
      for (int64_t i = 0; i < sample_->frames; i += block)
        peaks_[i / block].read(*sample_, i, std::min(i + block, sample_->frames));
    }
  }
  grid_ = compileTimeline(isolatedClip(song, songClip_ ? -1 : c.cursor.order, clip_), {},
                          [this](const std::string& file) { return file == clip_.file ? sample_ : nullptr; });
  if (const auto* a = region()) sourcePeak_ = peak(a->first, a->first + a->samples);
  if (reset) focus(whole ? c.cursor.global(c.session) : c.cursor.row);
}

void ClipWaveform::focus(double row) {
  const auto b = full();
  cursor_ = b.contains(row) ? row : b.from;
  mark_.reset();
  fraction_ = 1;
  left_ = b.from;
}
void ClipWaveform::zoom(int direction) {
  fraction_ = direction == 0 ? 1 : std::clamp(fraction_ * (direction > 0 ? .5 : 2.), 1. / 32768, 1.);
  left_ = cursor_ - full().length() * fraction_ / 2;
}
void ClipWaveform::snap() {
  snap_ = (snap_ + 1) % static_cast<int>(std::size(steps));
}
std::string ClipWaveform::snapText() const {
  return stepLabels[snap_];
}
void ClipWaveform::at(Context& ctx, double row, bool quantize) {
  const auto bounds = full();
  if (quantize && steps[snap_] > 0 && row > bounds.from && row < bounds.end)
    row = std::round(row / steps[snap_]) * steps[snap_];
  cursor_ = std::clamp(row, bounds.from, bounds.end);
  if (!view().contains(cursor_)) left_ = cursor_ - view().length() / 2;
  if (songClip_)
    ctx.cursor.seek(ctx.session, static_cast<int>(cursor_));
  else
    ctx.cursor.row = std::min(rows_ - 1, static_cast<int>(cursor_));
}
void ClipWaveform::move(Context& ctx, int direction, bool coarse) {
  auto step = steps[snap_];
  if (step == 0) step = view().length() / std::max(1, ctx.width - 3);
  at(ctx, cursor_ + direction * (coarse ? beat_ : step));
}
void ClipWaveform::mark() {
  if (mark_)
    mark_.reset();
  else
    mark_ = cursor_;
}
std::pair<double, double> ClipWaveform::range() const {
  if (!mark_) return {full().from, full().end};
  return std::minmax(*mark_, cursor_);
}

const AudioRegion* ClipWaveform::region() const {
  return grid_ && !grid_->regions.empty() ? &grid_->regions.front() : nullptr;
}
void ClipWaveform::release() {
  sample_.reset();
  grid_.reset();
  peaks_.clear();
}

void ClipWaveform::hear(Context& c, bool loop) {
  const auto& tr = c.module.transport();
  if (tr.playing.load() && tr.preview.load() && (tr.mode.load() == LoopMode::Range) == loop) {
    c.session.stop();
    return;
  }
  const auto* a = region();
  auto [start, end] = range();
  if (!a || grid_->frameAt(start) >= a->end || grid_->frameAt(end) <= grid_->frameAt(start)) {
    c.flash = "No audio in this selection";
    return;
  }
  PlayRequest play;
  play.row = static_cast<int>(start);
  play.mode = loop ? LoopMode::Range : LoopMode::Once;
  play.previewFrom = start;
  play.previewEnd = end;
  if (!mark_) play.previewEnd = grid_->rowAt(a->end);
  c.session.stopPreview();
  c.session.previewSong(isolatedClip(c.session.song(), songClip_ ? -1 : c.cursor.order, clip_), play);
  c.flash = loop ? "Looping clip selection · F8 stops" : "Auditioning this clip through its strip";
}

Element ClipWaveform::graph(Context& c, int width, int height, View window) const {
  const int w = width * 2, h = height * 4;
  Canvas canvasView(w, h);
  const auto* a = region();
  auto xAt = [&](double row) {
    const auto r = std::clamp((row - window.from) / window.length(), 0., 1.);
    return static_cast<int>(std::lround(r * (w - 1)));
  };
  const int channels = sample_ && sample_->channels == 2 && height >= 5 ? 2 : 1;
  const int half = h / (channels * 2);
  for (int i = 0; i < channels; ++i)
    for (int x = 0; x < w; x += 2) canvasView.DrawPoint(x, half * (2 * i + 1), true, palette::border);

  double space = beat_;
  while (space * (w - 1) / window.length() < 12) space *= 2;
  while (space * (w - 1) / window.length() > 48 && space > .015625) space *= .5;
  for (double step = std::ceil(window.from / space) * space; step <= window.end; step += space) {
    const auto ink = std::fmod(step, beat_) == 0 ? palette::dim : palette::border;
    for (int y = 0; y < h; y += 3) canvasView.DrawPoint(xAt(step), y, true, ink);
  }

  auto [lo, hi] = range();
  if (a)
    for (int x = 0; x < w; ++x) {
      const double row = window.row(static_cast<double>(x) / w);
      const auto first = grid_->frameAt(row);
      const auto last = std::max(first + 1, grid_->frameAt(window.row(static_cast<double>(x + 1) / w)));
      const auto p = column(*a, first, last);
      const auto amp = a->level(static_cast<double>((first + last) / 2));
      const bool highlight = mark_ && row >= lo && row <= hi;
      for (int ch = 0; ch < channels; ++ch) {
        const auto peak = (channels == 1 ? std::max(p.value[0], p.value[1]) : p.value[ch]) * amp;
        if (peak <= 0) continue;
        const auto radius =
            static_cast<int>(std::lround(static_cast<float>(half - 1) * std::sqrt(std::min(1.f, peak))));
        const auto ink = peak > 1    ? palette::record
                         : highlight ? palette::accent
                         : ch        ? palette::lilac
                                     : palette::value;
        const auto center = half * (2 * ch + 1);
        canvasView.DrawPointLine(x, center - radius, x, center + radius, ink);
      }
    }

  auto line = [&](double row, Color color) {
    if (window.contains(row)) canvasView.DrawPointLine(xAt(row), 0, xAt(row), h - 1, color);
  };
  if (mark_) {
    line(*mark_, palette::lilac);
    for (int x = xAt(lo); x <= xAt(hi); ++x) {
      canvasView.DrawPoint(x, 0, true, palette::accent);
      canvasView.DrawPoint(x, h - 1, true, palette::accent);
    }
  }
  const auto& tr = c.module.transport();
  if (tr.playing.load()) {
    if (tr.preview.load() || songClip_)
      line(grid_->rowAt(tr.frame.load()), palette::green);
    else if (tr.pattern.load() == c.cursor.patternIndex(c.session))
      line(tr.row.load() + std::fmod(tr.elapsedRows.load(), 1.), palette::green);
  }
  line(cursor_, palette::accent);
  return canvas(std::move(canvasView));
}

Element ClipWaveform::pane(Context& c, int height) {
  const auto window = view();
  const int width = std::max(4, c.width - 2);
  const int graphHeight = std::max(1, height - 3);
  const auto* source = region();
  std::string name = std::filesystem::path(clip_.file).filename().string();
  std::string summary = clip_.mode == ClipMode::Fit ? "Fit" : clip_.mode == ClipMode::Loop ? "Loop" : clip_.mode == ClipMode::Stretch ? "In time" : "Once";
  if (clip_.reverse) summary += " ←";
  if (source) {
    if (clip_.mode == ClipMode::Stretch)
      summary += " · " + decimal(clip_.beats, 2) + " beats";
    else
      summary += " · " + decimal(source->speed, 3) + "×";
    if (source->fit) summary += " · " + decimal(12 * std::log2(source->speed), 1) + " st";
    if (c.width >= 90) summary += " · " + decimal(static_cast<double>(source->end - source->start) / 48000., 3) + " s";
  }
  const auto title = fit(name, std::max(8, c.width - 44)) + "   " + summary;
  Element surface;
  if (!source) {
    auto error = c.session.clipError(clip_.file);
    if (error.empty()) error = sample_ ? "No audio in this window · check offset and trim" : "Reading audio…";
    surface = text(fit(error, width - 2)) | color(palette::record) | center;
  } else
    surface = graph(c, width, graphHeight, window);
  Hit hit;
  hit.wheel = Hit::Wheel::None;
  hit.open = Event::Character('a');
  auto point = [width, window](int x) { return window.row(static_cast<double>(x) / (width - 1)); };
  hit.at = [this, point](Context& ctx, int x, int) {
    mark_.reset();
    at(ctx, point(x), true);
  };
  hit.stroke = [this, point](Context& ctx, int x, int) {
    if (!mark_) mark_ = cursor_;
    at(ctx, point(x), true);
  };
  auto [start, stop] = range();
  const auto rangeLabel =
      mark_ ? "  " + decimal(start, 4) + " → " + decimal(stop, 4) + " · " + decimal(stop - start, 4) + " r"
            : "  Drag to select";
  auto info = hbox({text(" " + decimal(window.from, 3) + "  ") | color(palette::dim),
                    badge("Row " + decimal(cursor_, 4), palette::accent, false),
                    text(rangeLabel) | color(mark_ ? palette::lilac : palette::dim), filler(),
                    c.button(badge("Q " + snapText(), palette::value, false), Event::Character('Q')),
                    text("  " + decimal(window.end, 3) + " ") | color(palette::dim)});
  return ion::ui::pane(
             title,
             vbox(
                 {c.hit(surface | size(HEIGHT, EQUAL, graphHeight) | size(WIDTH, EQUAL, width), std::move(hit)), info}),
             palette::border) |
         size(HEIGHT, EQUAL, height);
}
}  // namespace ion::ui
