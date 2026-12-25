#include "ui/studio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ion::ui {
using namespace ftxui;
void StudioCursor::sync(const Session& s) {
  if (generation != s.projectGeneration()) {
    *this = {};
    generation = s.projectGeneration();
  }
  const auto& song = s.song();
  order = std::clamp(order, 0, static_cast<int>(song.order.size()) - 1);
  repeat = std::clamp(repeat, 0, song.order[order].repeat - 1);
  row = std::clamp(row, 0, song.patterns[patternIndex(s)].rows - 1);
}
int StudioCursor::patternIndex(const Session& s) const {
  const auto& song = s.song();
  return song.index(song.order[order].pattern);
}
int StudioCursor::global(const Session& s) const {
  return s.song().startRow(order, repeat) + row;
}
void StudioCursor::seek(const Session& s, int absolute) {
  sync(s);
  auto at = locateCue(s.song(), std::clamp(absolute, 0, s.song().totalRows() - 1));
  order = at.order;
  repeat = at.repeat;
  row = at.local;
}
void StudioCursor::moveOrder(const Session& s, int delta) {
  order += delta;
  repeat = 0;
  row = 0;
  sync(s);
}
const Pattern& pattern(Context& ctx) {
  ctx.cursor.sync(ctx.session);
  return ctx.session.song().patterns[ctx.cursor.patternIndex(ctx.session)];
}
Pattern& pattern(Context& ctx, Song& copy) {
  return copy.patterns[ctx.cursor.patternIndex(ctx.session)];
}
bool change(Context& ctx, Song song, const std::string& label) {
  std::string error;
  const bool ok = ctx.session.setSong(std::move(song), label, error);
  if (!ok) ctx.flash = error;
  ctx.cursor.sync(ctx.session);
  return ok;
}
bool arrange(Context& ctx, Song song, const std::string& label, SectionEdit edit) {
  RetimeReport report;
  if (ctx.cursor.moveAutomation && (!ctx.session.song().lanes.empty() || !ctx.session.song().cues.empty())) {
    try {
      report = followSections(ctx.session.song(), song, edit);
    } catch (const std::exception& ex) {
      ctx.flash = ex.what();
      return false;
    }
  }
  if (!change(ctx, std::move(song), label)) return false;
  if (report.moved || report.removed) ctx.flash = report.message();
  return true;
}
void prompt(Context& ctx, std::string title, std::string value, std::function<void(Context&, const std::string&)> done,
            bool path) {
  ctx.promptTitle = std::move(title);
  ctx.promptInitial = std::move(value);
  ctx.promptDone = std::move(done);
  ctx.promptPath = path;
  ctx.request = Context::Request::Prompt;
}
void promptNumber(Context& ctx, const std::string& title, double value, double lo, double hi,
                  std::function<void(Context&, double)> done, bool integer) {
  prompt(ctx, title + " · " + decimal(lo) + "…" + decimal(hi), decimal(value, 4),
         [=](Context& c, const std::string& input) {
           char* end = nullptr;
           const double v = std::strtod(input.c_str(), &end);
           if (input.empty() || *end || !std::isfinite(v) || v < lo || v > hi || (integer && v != std::round(v))) {
             c.flash = "Invalid value · expected " + decimal(lo) + "…" + decimal(hi);
             return;
           }
           done(c, v);
         });
}
std::string padded(int n, int digits) {
  auto s = std::to_string(n);
  return std::string(static_cast<std::size_t>(std::max(0, digits - static_cast<int>(s.size()))), '0') + s;
}
std::string decimal(double n, int precision) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", precision, n);
  std::string s = b;
  if (precision) {
    while (s.ends_with('0')) s.pop_back();
    if (s.ends_with('.')) s.pop_back();
  }
  return s;
}
std::string trackLabel(Context& ctx, int track) {
  const auto& name = ctx.session.song().names[track];
  if (name.empty() && ctx.session.track(track).engine == EngineType::None &&
      ctx.session.song().midiOut.tracks[track].channel)
    return "MIDI " + std::to_string(ctx.session.song().midiOut.tracks[track].channel);
  return !name.empty()                                         ? name
         : ctx.session.track(track).engine == EngineType::None ? "Empty"
                                                               : engineLabel(ctx.session.track(track).engine);
}
std::string auditionProblem(const Context& ctx, int track) {
  if (ctx.session.track(track).engine != EngineType::None) return {};
  const auto& routes = ctx.session.song().midiOut;
  if (!routes.tracks[track].channel) return "Empty strip · e chooses an engine";
  if (!routes.audition) return "External strip · Ctrl+O then a enables previews";
  if (!ctx.module.midiOutput().armed()) return "External strip · Ctrl+O then d to connect";
  return {};
}
void ensureChordInstrument(Context& c) {
  if (c.session.track(c.track).engine != EngineType::None) return;
  if (c.session.song().midiOut.tracks[c.track].channel) {
    if (auto issue = auditionProblem(c, c.track); !issue.empty()) c.flash = issue;
    return;
  }
  c.session.setEngine(c.track, EngineType::Plaits);
  if (auto ref = c.session.parseParamKey(scopeKey(c.track) + ".plaits.poly")) c.session.setParam(*ref, 8);
  c.flash = "Set up Plaits on empty track " + std::to_string(c.track + 1) + " · ^Z undoes";
}
Element badge(const std::string& s, Color c, bool filled) {
  return text(" " + s + " ") | bold | color(filled ? palette::bg : c) | bgcolor(filled ? c : palette::raised);
}
Element studioBar(Context& ctx, const std::string& title) {
  const auto& song = ctx.session.song();
  const auto& cur = ctx.cursor;
  const auto& p = pattern(ctx);
  const auto& tr = ctx.module.transport();
  const bool playing = tr.playing.load();
  const auto bpm = playing ? tr.bpm.load() : song.order[cur.order].bpm > 0 ? song.order[cur.order].bpm : song.bpm;
  const int row = playing ? tr.global.load() : cur.global(ctx.session);
  const int beat = row / song.rowsPerBeat;
  const auto pos = padded(beat / song.beatsPerBar + 1, 3) + "." + padded(beat % song.beatsPerBar + 1) + "." +
                   padded(row % song.rowsPerBeat);
  const Color c = playing ? palette::green : palette::value;
  Elements e = {badge(title, palette::lilac), text(" "),
                ctx.button(badge(playing ? "▶ " + pos : "■ " + pos, c, false), playing ? Event::F8 : Event::F6),
                text(" " + decimal(bpm) + " bpm ") | bold | color(palette::value)};
  if (ctx.session.followsClock())
    e.push_back(ctx.button(badge(tr.clockLost.load() ? "LOST"
                                 : playing           ? "MIDI"
                                                     : "ARM",
                                 tr.clockLost.load() ? palette::record : palette::accent),
                           Event::F10));
  else if (ctx.width >= 76)
    e.push_back(text(std::to_string(song.beatsPerBar) + "/4  " + std::to_string(song.rowsPerBeat) + " r/b ") |
                color(palette::dim));
  if (ctx.width >= 98) e.push_back(text(" swing " + decimal(song.swing * 100) + "% ") | color(palette::dim));
  const Cue* cue = nullptr;
  if ((title == "TRACKER" || title == "ARRANGE" || title == "SONG VIEW" || title == "AUTOMATION" ||
       title == "AUDIO CLIPS") &&
      !song.cues.empty() && (!playing || !tr.preview.load())) {
    for (const auto& item : song.cues)
      if (cueAt(item, row) && (!cue || item.row > cue->row || (item.row == cue->row && item.track == ctx.track)))
        cue = &item;
  }
  e.push_back(filler());
  e.push_back(ctx.button(text(" " + padded(cur.order + 1) + " › " + fit(p.id, 8) + " ") | color(palette::accent) | bold,
                         Event::Character('A')));
  if (cue && ctx.width >= 74) {
    auto tint = cue->status == "open" ? palette::accent : cue->status == "done" ? palette::green : palette::lilac;
    const int room = std::clamp(ctx.width - (ctx.width >= 98 ? 87 : 72), 3, 34);
    e.push_back(ctx.button(text("^N " + fit(cue->title, room) + " ") | color(tint), Event::CtrlN));
  } else if (ctx.width >= 90)
    e.push_back(text(fit(p.name, 18) + " ") | color(palette::text));
  e.push_back(text(padded(cur.row, 3) + "/" + std::to_string(p.rows) + " ") | color(palette::dim));
  return hbox(e) | bgcolor(palette::surface);
}
void isolateCursor(Context& ctx) {
  auto next = ctx.session.song();
  const auto count = next.patterns.size();
  try {
    const int at = isolateRepeat(next, ctx.cursor.order, ctx.cursor.repeat);
    if (next.patterns.size() == count) {
      ctx.flash = "This occurrence is already independent";
      return;
    }
    int row = ctx.cursor.row;
    if (!change(ctx, std::move(next), "Isolate repetition")) return;
    ctx.cursor.order = at;
    ctx.cursor.repeat = 0;
    ctx.cursor.row = row;
    ctx.flash = "Only this repetition now uses " + pattern(ctx).id + " · Ctrl+Z undoes";
  } catch (const std::exception& ex) {
    ctx.flash = ex.what();
  }
}
void playCursor(Context& ctx, LoopMode mode) {
  ctx.cursor.sync(ctx.session);
  ctx.session.play({ctx.cursor.global(ctx.session), mode});
}
bool studioSpace(Context& ctx) {
  if (ctx.module.transport().playing.load())
    ctx.session.stop();
  else
    playCursor(ctx);
  return true;
}
}  // namespace ion::ui
