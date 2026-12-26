#include "ui/profile_panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ftxui/dom/canvas.hpp>
#include <optional>

#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
using json = nlohmann::json;
struct Metric {
  const char* key;
  const char* label;
  const char* shortName;
  const char* unit;
  double low, high;
  int precision = 1;
};
constexpr Metric metrics[] = {{"sample_peak_dbfs", "Sample peak", "Peak", "dBFS", -48, 0},
                              {"rms_dbfs", "Stereo RMS", "RMS", "dBFS", -48, 0},
                              {"max_momentary_lufs", "Momentary · 400 ms", "M", "LUFS", -48, 0},
                              {"max_short_term_lufs", "Short term · 3 s", "S", "LUFS", -48, 0},
                              {"max_reduction_db", "Limiter reduction", "Limit", "dB", 0, 6},
                              {"correlation", "Stereo correlation", "Corr", "", -1, 1, 2},
                              {"left_dbfs", "Left RMS", "Left", "dBFS", -48, 0},
                              {"right_dbfs", "Right RMS", "Right", "dBFS", -48, 0}};
constexpr int count = static_cast<int>(std::size(metrics));

std::optional<double> value(const json& cell, int metric) {
  const auto& item = cell.at(metrics[metric].key);
  if (item.is_number()) return item.get<double>();
  return {};
}
std::string reading(const json& cell, int metric) {
  auto v = value(cell, metric);
  return v ? decimal(*v, metrics[metric].precision) : "—";
}
bool matches(const json& a, const json& b) {
  if (!a.is_array() || a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    for (auto key : {"from_frame", "end_frame", "from_row", "end_row"})
      if (a[i].at(key) != b[i].at(key)) return false;
  return true;
}
double seconds(const json& cell, bool end = false) {
  return cell.at(end ? "end_frame" : "from_frame").get<double>() / kSampleRate;
}
}  // namespace

void ProfilePanel::refresh(const Report& report) {
  const auto& profile = report.at("profile");
  aligned_ = matches(pin_, profile);
  if (!aligned_) {
    cursor_ = zoom_ = first_ = 0;
    find(profile, false);  // no reading keeps the start of the file
  }
}
bool ProfilePanel::find(const Report& profile, bool difference) {
  if (difference && !aligned_) return false;
  std::optional<double> top;
  for (int i = 0; i < static_cast<int>(profile.size()); ++i) {
    const auto v = value(profile.at(i), metric_);
    if (!v) continue;
    double score = metric_ == 5 ? -*v : *v;
    if (difference) {
      auto before = value(pin_.at(i), metric_);
      if (!before) continue;
      score = std::abs(*v - *before);
    }
    if (!top || score > *top) {
      top = score;
      cursor_ = i;
    }
  }
  return top.has_value();
}
int ProfilePanel::targetRow(const Report& report) const {
  const auto& cell = report.at("profile").at(cursor_);
  double row = .5 * (cell.at("from_row").get<double>() + cell.at("end_row").get<double>());
  if (metric_ == 0 && cell.at("peak_at").is_object()) row = cell.at("peak_at").at("row").get<double>();
  if (metric_ == 4 && cell.at("reduction_at").is_object()) row = cell.at("reduction_at").at("row").get<double>();
  return std::clamp(static_cast<int>(row), report.at("from").get<int>(), report.at("end").get<int>() - 1);
}
void ProfilePanel::close(Context& c) {
  if (auditioning_) c.session.stopSongPreview();
  auditioning_ = false;
}
void ProfilePanel::audition(Context& c, const Report& report, bool stale) {
  auto& session = c.session;
  if (stale) {
    c.flash = "Mix changed · a saves and measures again";
    return;
  }
  if (session.take() || session.review() || session.followsClock()) {
    c.flash = "Finish recording or disengage MIDI sync before auditioning";
    return;
  }
  const auto& song = session.song();
  int at = targetRow(report);
  const int start = std::max(report.at("from").get<int>(), at - 2 * song.rowsPerBeat);
  const int end = std::min(report.at("end").get<int>(), at + 2 * song.rowsPerBeat);
  PlayRequest play{start, LoopMode::Range, start, end};
  play.cycles = 1;
  play.countBars = 0;
  session.previewSong(song, play);
  auditioning_ = true;
  c.flash = "Live mix · rows " + std::to_string(start) + "–" + std::to_string(end - 1) + " · before export gain";
}
bool ProfilePanel::onEvent(Context& c, const Event& event, const Report& report, bool stale) {
  const auto& profile = report.at("profile");
  const int last = static_cast<int>(profile.size()) - 1;
  if (const auto nudge = nudgeOf(event); nudge.direction) {
    cursor_ = std::clamp(cursor_ + nudge.direction * (nudge.coarse ? 10 : 1), 0, last);
  } else if (event == Event::ArrowDown || event == Event::ArrowUp)
    metric_ = (metric_ + (event == Event::ArrowUp ? count - 1 : 1)) % count;
  else if (event == Event::Home || event == Event::End)
    cursor_ = event == Event::Home ? 0 : last;
  else if (event == Event::PageUp || event == Event::PageDown) {
    int step = std::max(1, (last + 1) >> (zoom_ + 2));
    cursor_ = std::clamp(cursor_ + (event == Event::PageUp ? -step : step), 0, last);
  } else if (event == Event::Character('+') || event == Event::Character('=') || event == Event::Character('-')) {
    zoom_ = std::clamp(zoom_ + (event == Event::Character('-') ? -1 : 1), 0, 4);
    first_ = cursor_ - ((last + 1) >> (zoom_ + 1));
  } else if (event == Event::Character('n')) {
    pin_ = profile;
    aligned_ = true;
    c.flash = "Pinned master profile · change the mix and analyze again";
  } else if (event == Event::Character('x')) {
    pin_ = nullptr;
    aligned_ = false;
    c.flash = "Cleared profile pin";
  } else if (event == Event::Character('g') || event == Event::Character('G')) {
    const bool diff = event == Event::Character('G');
    if (!find(profile, diff))
      c.flash = diff && !aligned_ ? "Pin an analysis of this range first" : "No comparable readings";
    else
      c.flash = diff ? "Largest absolute change" : metric_ == 5 ? "Lowest correlation" : "Highest reading";
  } else if (event == Event::Return) {
    if (stale) {
      c.flash = "Mix changed · a saves and measures again";
      return true;
    }
    close(c);
    int row = targetRow(report);
    c.cursor.seek(c.session, row);
    c.cursor.follow = false;
    c.request = Context::Request::ShowTracker;
    c.flash = "Master profile · row " + std::to_string(row);
  } else
    return false;
  return true;
}

Element ProfilePanel::plot(Context& c, const Report& report) {
  const auto& profile = report.at("profile");
  const auto& metric = metrics[metric_];
  const int n = static_cast<int>(profile.size());
  const int span = std::max(1, n >> zoom_);
  if (cursor_ < first_ || cursor_ >= first_ + span) first_ = cursor_ - span / 2;
  first_ = std::clamp(first_, 0, n - span);
  const int first = first_, end = first + span;
  const int w = 2 * std::max(16, c.width - 10);
  const int lines = std::clamp(c.height - 14, 3, 36), h = 4 * lines;
  Canvas graph(w, h);
  double hi = metric.high, lo = metric.low;
  // Both analysis passes always share a vertical scale. Expand for hot or
  // very quiet material but avoid re-scaling when scrubbing or zooming.
  auto extent = [&](const json& source) {
    for (const auto& cell : source) {
      auto read = value(cell, metric_);
      if (!read) continue;
      if (*read > hi) hi = std::ceil(*read / 6.) * 6.;
      if (*read < lo && metric.low < -1) lo = std::max(-96., 12. * std::floor(*read / 12.));
    }
  };
  extent(profile);
  if (aligned_) extent(pin_);
  auto yAt = [=](double v) {
    return static_cast<int>(std::lround(std::clamp((hi - v) / (hi - lo), 0., 1.) * (h - 1)));
  };
  auto xAt = [=](int i) { return (2 * (i - first) + 1) * w / (2 * span); };
  Elements labels;
  const int divisions = lines < 7 ? 2 : 4;
  for (int i = 0; i < lines; ++i) {
    std::string label;
    for (int mark = 0; mark <= divisions; ++mark) {
      double v = std::lerp(hi, lo, static_cast<double>(mark) / divisions);
      const int y = yAt(v);
      if (y / 4 != i) continue;
      label = decimal(v, std::round(v) == v ? 0 : 1);
      for (int x = 0; x < w; x += 3) graph.DrawPoint(x, y, true, palette::border);
    }
    labels.push_back(hbox({filler(), text(label + " ")}) | size(WIDTH, EQUAL, 6) | color(palette::dim));
  }
  for (int j = 1; j < 4; ++j)
    for (int y = 1; y < h; y += 4) graph.DrawPoint(w * j / 4, y, true, palette::borderSubtle);
  auto curve = [&](const json& source, Color ink, int field) {
    int last = -1;
    for (int i = first; i < end; ++i) {
      const auto v = value(source.at(i), field);
      if (!v) {
        last = -1;
        continue;
      }
      int x = xAt(i), y = yAt(*v);
      if (last >= 0) graph.DrawPointLine(xAt(i - 1), last, x, y, ink);
      graph.DrawPoint(x, y, true, ink);
      if (span * 3 <= w) graph.DrawPointLine((i - first) * w / span, y, (i - first + 1) * w / span - 1, y, ink);
      last = y;
    }
  };
  if (aligned_)
    curve(pin_, palette::lilac, metric_);
  else if (metric_ == 0)
    curve(profile, palette::faint, 1);
  curve(profile, palette::value, metric_);
  int marker = xAt(cursor_);
  graph.DrawPointLine(marker, 0, marker, h - 1, palette::accent);
  if (auto point = value(profile.at(cursor_), metric_))
    graph.DrawPointCircleFilled(marker, yAt(*point), 1, palette::accent);
  Hit hit;
  hit.at = hit.stroke = [this, first, w, span](Context&, int x, int) {
    cursor_ = first + std::clamp(((2 * x + 1) * span) / w, 0, span - 1);
  };
  const double left = seconds(profile.at(first)), right = seconds(profile.at(end - 1), true);
  Elements ticks = {text("      " + decimal(left, 2) + "s")};
  const int markers = c.width < 85 ? 2 : 4;
  for (int tick = 1; tick < markers; ++tick) {
    ticks.push_back(filler());
    ticks.push_back(text(decimal(std::lerp(left, right, double(tick) / markers), 2)));
  }
  ticks.push_back(filler());
  ticks.push_back(text(decimal(right, 2) + "s "));
  return vbox({hbox({vbox(std::move(labels)), c.hit(canvas(std::move(graph)), std::move(hit))}),
               hbox(std::move(ticks)) | color(palette::dim)});
}
Element ProfilePanel::render(Context& c, const Report& report, bool stale) {
  const auto& profile = report.at("profile");
  const auto& cell = profile.at(cursor_);
  const auto& metric = metrics[metric_];
  auto line = [&](std::string name, Color ink) { return text(fit(name, c.width - 3)) | color(ink); };
  Elements strip = {text(" ")};
  for (int i = 0; i < count; ++i) {
    auto key = badge(metrics[i].shortName, i == metric_ ? palette::accent : palette::dim, i == metric_);
    strip.push_back(c.item(std::move(key), [this, i](Context&) { metric_ = i; }, {}, std::nullopt));
    strip.push_back(filler());
  }
  std::string result = " " + std::string(metric.label) + "   " + reading(cell, metric_) + " " + metric.unit;
  const auto here = value(cell, metric_);
  if (aligned_) {
    result += "   Pin " + reading(pin_.at(cursor_), metric_);
    if (auto before = value(pin_.at(cursor_), metric_); here && before) {
      const auto diff = *here - *before;
      result += std::string("   Δ ") + (diff > 0 ? "+" : "") + decimal(diff, metric.precision);
    }
  } else if (!pin_.is_null())
    result += "   Pin has different timing";
  else if (metric_ == 0)
    result += "   ·   RMS " + reading(cell, 1);
  std::string range = " " + padded(cursor_ + 1, 3) + "/" + std::to_string(profile.size()) + "    " +
                      decimal(seconds(cell), 3) + "–" + decimal(seconds(cell, true), 3) + " s   ";
  const int row = targetRow(report);
  range += cell.at("from_row").get<double>() >= report.at("end").get<double>() ? "Tail after row " : "Row ";
  range += std::to_string(row);
  if (zoom_) range += "    ×" + std::to_string(1 << zoom_);
  const auto levels = " M " + reading(cell, 2) + "   S " + reading(cell, 3) + " LUFS   Limit " + reading(cell, 4) +
                      " dB   Corr " + reading(cell, 5);
  std::string note = " g highest   n pin   + − zoom   Space hear live mix   h back";
  if (metric_ == 5) note.replace(3, 7, "lowest");
  if (aligned_) note = " Lilac pin   G largest change   x clear   + − zoom   h back";
  if (stale) note = " Earlier mix · a saves and measures again";
  const std::string title = "Master · " + std::string(metric.label) + (aligned_ ? " / pinned" : "");
  Elements body = {line(result, palette::value) | bold, plot(c, report), filler(), line(range, palette::accent),
                   line(levels, palette::text)};
  if (c.height >= 25) {
    body.push_back(line(" Peak " + reading(cell, 0) + "   RMS " + reading(cell, 1) + "   L " + reading(cell, 6) +
                            "   R " + reading(cell, 7) + " dBFS",
                        palette::dim));
  }
  return vbox({studioBar(c, "PROFILE"), hbox(std::move(strip)), pane(title, vbox(std::move(body)), true) | flex,
               line(note, stale ? palette::accent : palette::dim)});
}
Hints ProfilePanel::hints() const {
  return {{"←→", "Time"},   {"↑↓", "Meter"},       {"Spc", "Listen"},  {"⏎", "Tracker"}, {"g", "Extreme"},
          {"n", "Pin"},     {"G", "Most changed"}, {"x", "Clear pin"}, {"+ −", "Zoom"},  {"a", "Save & analyze"},
          {"Tab", "Peaks"}, {"z", "Bands"},        {"d", "Dynamics"},  {"h", "Back"}};
}
}  // namespace ion::ui
