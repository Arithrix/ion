#include "ui/punch_panel.h"

#include <algorithm>
#include <cmath>

#include "audio/pipewire_out.h"
#include "audio/stream_take.h"
#include "studio/clip_edit.h"
#include "studio/timing.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
enum Field { Strip, First, End, Lead, Mode, Fields };
constexpr const char* labels[] = {"Destination", "Start row", "End row", "Lead-in", "Placement"};
Event key(char c) {
  return Event::Character(c);
}
std::string inputName(const RecSetup& rec) {
  if (rec.source == RecSource::Master) return "Master";
  if (rec.source == RecSource::Input) return "PipeWire input";
  std::string tracks = rec.tap == RecTap::Pre ? "Pre FX" : "Post FX";
  for (int i = 0; i < kMaxTracks; ++i)
    if (rec.tracks[static_cast<std::size_t>(i)]) tracks += " " + std::to_string(i + 1);
  return tracks;
}
std::string clockText(int64_t frames) {
  const auto hundredths = std::llround(static_cast<double>(frames) / 480.);
  return std::to_string(hundredths / 6000) + ":" + padded(static_cast<int>((hundredths / 100) % 60)) + "." +
         padded(static_cast<int>(hundredths % 100));
}
}  // namespace

void PunchPanel::open(Context& c) {
  c.cursor.sync(c.session);
  generation_ = c.session.projectGeneration();
  version_ = c.session.songVersion();
  grid_ = compileTiming(c.session.song());
  tracks_ = c.session.trackCount();
  const int row = c.cursor.global(c.session);
  range_ = {row, grid_->count(), c.track, 1, false};
  cue_ = -1;
  field_ = First;
  notice_.clear();
  shown_ = true;
  waiting_ = false;
  if (const auto* t = c.session.take(); t && t->stream) {
    range_ = t->punch;
    waiting_ = true;
    return;
  }
  if (c.punchRows) {
    range_.first = std::clamp(c.punchRows->first, 0, grid_->count() - 1);
    range_.end = std::clamp(c.punchRows->second, range_.first + 1, grid_->count());
    notice_ = "Range from arrangement";
    return;
  }
  const auto& cues = c.session.song().cues;
  for (int i = 0; i < static_cast<int>(cues.size()); ++i)
    if (cues[i].row == row && cues[i].end > row) {
      cue_ = i;
      range_.end = cues[i].end;
      if (cues[i].track >= 0) range_.track = cues[i].track;
      notice_ = "Cue · " + cues[i].title;
      break;
    }
}
void PunchPanel::leave(Context& c) {
  if (shown_) c.session.stopSongPreview();
  grid_.reset();
  shown_ = false;
  waiting_ = false;
}
void PunchPanel::tick(Context& c) {
  if (!visible()) return;
  if (generation_ != c.session.projectGeneration()) {
    leave(c);
    return;
  }
  if (waiting_ && !c.session.take()) {
    waiting_ = false;
    const auto& clips = c.session.song().clips;
    const bool placed = version_.lock() != c.session.songVersion() && !clips.empty() &&
                        clips.back().track == range_.track && clips.back().row == range_.first &&
                        clips.back().file.starts_with("recordings/");
    if (placed) {
      c.cursor.seek(c.session, range_.first);
      c.track = range_.track;
      c.cursor.songClips = true;
      c.clipIndex = static_cast<int>(clips.size()) - 1;
      leave(c);
      c.request = Context::Request::ShowClips;
      return;
    }
    notice_ = "No placement · arrangement unchanged";
  }
  if (!waiting_ && version_.lock() != c.session.songVersion()) open(c);
}
int PunchPanel::leadStart() const {
  return std::max(0, range_.first - range_.leadBars * grid_->rowsPerBeat * grid_->beatsPerBar);
}
int PunchPanel::value(int field) const {
  const int options[] = {range_.track + 1, range_.first, range_.end, range_.leadBars, range_.replace ? 1 : 0};
  return options[field];
}
std::pair<int, int> PunchPanel::bounds(int field) const {
  switch (field) {
    case Strip:
      return {1, tracks_};
    case First:
      return {0, range_.end - 1};
    case End:
      return {range_.first + 1, grid_->count()};
    case Lead:
      return {0, 8};
    default:
      return {0, 1};
  }
}
void PunchPanel::set(Context& c, int field, int v) {
  if (!visible() || c.session.take()) return;
  auto [lo, hi] = bounds(field);
  v = std::clamp(v, lo, hi);
  c.session.stopSongPreview();
  if (field == Strip)
    range_.track = v - 1;
  else if (field == First)
    range_.first = v;
  else if (field == End)
    range_.end = v;
  else if (field == Lead)
    range_.leadBars = v;
  else
    range_.replace = v != 0;
  notice_.clear();
}
void PunchPanel::selectCue(Context& c, int direction) {
  const auto& cues = c.session.song().cues;
  const int n = static_cast<int>(cues.size());
  if (cue_ < 0 && direction < 0) cue_ = 0;
  for (int i = 0; i < n; ++i) {
    cue_ = (cue_ + n + direction) % n;
    const auto& cue = cues[cue_];
    if (cue.row < 0 || cue.end <= cue.row) continue;
    c.session.stopSongPreview();
    range_.first = cue.row;
    range_.end = cue.end;
    if (cue.track >= 0) range_.track = cue.track;
    notice_ = "Cue · " + cue.title;
    return;
  }
  notice_ = "No ranges yet · mark a start and end in Ctrl+N";
}

void PunchPanel::arm(Context& c) {
  auto& s = c.session;
  std::string error;
  if (s.recSetup().source == RecSource::Input && (!c.audio || !c.audio->startInput(error))) {
    notice_ = c.audio ? error : "Input requires a live PipeWire connection";
    return;
  }
  if (!s.armPunch(range_, error)) {
    if (c.audio) c.audio->stopInput();
    notice_ = error;
    return;
  }
  version_ = s.songVersion();
  waiting_ = true;
  notice_.clear();
}
void PunchPanel::audition(Context& c) {
  auto& s = c.session;
  if (s.followsClock()) {
    notice_ = "Punch uses internal transport · Esc then F10 switches off MIDI clock";
    return;
  }
  if (c.module.transport().playing.load()) {
    s.stop();
    return;
  }
  try {
    auto backing = s.song();
    if (range_.replace) clearSongAudio(backing, range_.track, range_.first, range_.end);
    s.previewSong(backing, {leadStart(), LoopMode::Once, leadStart(), range_.end});
    notice_ = "Rehearsal · Space stops";
  } catch (const std::exception& ex) {
    notice_ = ex.what();
  }
}

bool PunchPanel::handle(Context& c, const Event& e) {
  if (!shown_) {
    if (e != key('P')) return false;
    if (c.session.review() || (c.session.take() && !c.session.take()->stream)) {
      c.flash = "Finish your current recording first";
      return true;
    }
    open(c);
    return true;
  }
  if (e == key('p') || e == key('?')) return false;
  if (c.session.take() || waiting_) {
    if (e == Event::Escape)
      c.session.cancelTake();
    else if (e == key('r'))
      c.session.stopTake();
    else
      c.flash = "r stops early · Esc cancels";
    return true;
  }
  if (e == Event::Escape || e == key('P'))
    leave(c);
  else if (e == key('r'))
    arm(c);
  else if (e == key(' '))
    audition(c);
  else if (e == key('[') || e == key(']'))
    selectCue(c, e == key(']') ? 1 : -1);
  else if (e == Event::Tab || e == Event::TabReverse || e == Event::ArrowUp || e == Event::ArrowDown) {
    field_ = (field_ + Fields + ((e == Event::ArrowUp || e == Event::TabReverse) ? -1 : 1)) % Fields;
  } else if (e == Event::Home)
    set(c, First, 0);
  else if (e == Event::End)
    set(c, End, grid_->count());
  else if (e == Event::Return || e == key('g')) {
    if (field_ == Mode)
      set(c, Mode, !range_.replace);
    else {
      const auto [lo, hi] = bounds(field_);
      promptNumber(
          c, labels[field_], value(field_), lo, hi,
          [this, field = field_](Context& ctx, double v) { set(ctx, field, static_cast<int>(v)); }, true);
    }
  } else if (auto delta = nudgeOf(e); delta.direction) {
    const int step = delta.coarse && (field_ == First || field_ == End) ? grid_->rowsPerBeat : 1;
    set(c, field_, value(field_) + delta.direction * step);
  } else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '8') {
    set(c, Strip, e.character()[0] - '0');
  } else
    c.flash = "Esc returns to the recorder setup";
  return true;
}
Hints PunchPanel::hints(const Context& c) const {
  if (c.session.take() || waiting_) return {{"r", "Stop early"}, {"Esc", "Cancel"}, {"p", "Panic"}};
  return {{"r", "Record"},   {"Spc", "Rehearse"}, {"[ ]", "Cue range"},
          {"⏎", "Set"},      {"Esc", "Back"},     {"1–8", "Destination"},
          {"↑ ↓", "Choose"}, {"← →", "Adjust"},   {"Home End", "Song edges"}};
}

Element PunchPanel::ruler(Context& c, int width) {
  Elements marks;
  const auto n = grid_->count();
  int head = -1;
  if (c.module.transport().playing.load()) head = c.module.transport().global.load();
  for (int i = 0; i < width; ++i) {
    const int from = static_cast<int>(int64_t(i) * n / width);
    const int end = static_cast<int>(int64_t(i + 1) * n / width);
    auto inside = [&](int at) { return at >= from && at < end; };
    const auto colorAt = inside(head)                                     ? palette::green
                         : inside(range_.first) || inside(range_.end - 1) ? palette::value
                         : from >= range_.first && from < range_.end      ? palette::record
                         : from >= leadStart() && from < range_.first     ? palette::accent
                                                                          : palette::border;
    marks.push_back(text(inside(head)                      ? "◆"
                         : inside(range_.first)            ? "╞"
                         : inside(range_.end - 1)          ? "╡"
                         : inside(grid_->rows[from].first) ? "╷"
                                                           : "━") |
                    color(colorAt));
  }
  auto bar = hbox(marks);
  if (c.session.take()) return bar;
  Hit h;
  h.open.reset();
  h.at = [this, width, n](Context& ctx, int x, int) {
    const int row = std::clamp(static_cast<int>(int64_t(x) * n / width), 0, n - 1);
    field_ = First;
    range_.end = std::max(range_.end, row + 1);
    set(ctx, First, row);
  };
  h.stroke = [this, width, n](Context& ctx, int x, int) {
    field_ = End;
    set(ctx, End, std::clamp(static_cast<int>(int64_t(x + 1) * n / width), range_.first + 1, n));
  };
  return c.hit(bar, std::move(h));
}
Element PunchPanel::waveform(const Take& take, int width) {
  constexpr const char* blocks[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  const auto frames = take.frames.load(std::memory_order_acquire);
  Elements bars;
  for (int i = 0; i < width; ++i) {
    float v = 0;
    int a = i * StreamTake::columns / width;
    int end = std::max(a + 1, (i + 1) * StreamTake::columns / width);
    for (int j = a; j < end; ++j) v = std::max(v, take.stream->peak(j));
    const auto level = v <= 1e-6f ? 0 : std::clamp(static_cast<int>(8.f + std::log2(v)), 1, 8);
    auto ink = i * take.capacity >= frames * width ? palette::border : v > 1 ? palette::record : palette::green;
    bars.push_back(text(blocks[level]) | color(ink));
  }
  return hbox(bars);
}
Element PunchPanel::render(Context& c) {
  const auto* take = c.session.take();
  const bool live = take && take->stream;
  const auto& song = c.session.song();
  const auto span = grid_->frameAt(range_.end) - grid_->frameAt(range_.first);
  const int width = std::max(10, c.width - 6);
  const bool small = c.width < 76;
  const int left = small ? std::clamp(width / 2, 23, 34) : 36;
  const int right = std::max(8, c.width - left - 5);
  auto input = inputName(c.session.recSetup());
  std::string values[] = {
      "T" + std::to_string(range_.track + 1) + " · " + trackLabel(c, range_.track), std::to_string(range_.first),
      std::to_string(range_.end) + " excl.",
      range_.leadBars == 0 ? "Off" : std::to_string(range_.leadBars) + (range_.leadBars == 1 ? " bar" : " bars"),
      range_.replace ? "Replace" : "Layer"};
  Elements fields;
  for (int i = 0; i < Fields; ++i) {
    auto row = paramRow(labels[i], fit(values[i], left - 16), !live && field_ == i, 13);
    if (!live) row = c.value(row, [this, i](Context&) { field_ = i; });
    fields.push_back(row);
  }
  fields.push_back(filler());
  fields.push_back(text(" " + fit("From " + input, left - 4)) | color(palette::lilac));
  auto info = [&](std::string s, Color ink = palette::text) { return text(" " + fit(s, right)) | color(ink); };
  const auto& start = grid_->rows[range_.first];
  const auto& last = grid_->rows[range_.end - 1];
  int overlap = 0;
  for (const auto& a : song.clips)
    if (a.track == range_.track && a.row < range_.end && a.row + a.length > range_.first) ++overlap;
  const auto lead = clockText(grid_->frameAt(range_.first) - grid_->frameAt(leadStart()));
  Elements details;
  details.push_back(
      info(clockText(span) + "   ·   " + std::to_string(range_.end - range_.first) + " rows", palette::value) | bold);
  details.push_back(info("Section " + padded(start.order + 1) + " → " + padded(last.order + 1) + "   ·   " +
                         std::to_string(overlap) + " overlap"));
  details.push_back(info("Play from " + std::to_string(leadStart()) + "   ·   " + lead + " lead", palette::dim));
  details.push_back(filler());
  if (live) {
    const auto done = take->frames.load(std::memory_order_acquire);
    details.push_back(info(done ? "● " + clockText(done) + " recorded" : "◌ Waiting for punch-in",
                           done ? palette::record : palette::accent));
    details.push_back(info("Disk queue  " + std::to_string(100 * take->stream->pending() / StreamTake::capacity) + "%",
                           palette::dim));
    details.push_back(info("r keeps a partial take in the library"));
  } else {
    details.push_back(info(range_.replace ? "Replace song audio in range" : "Keep existing audio and add a layer",
                           range_.replace ? palette::record : palette::green));
    details.push_back(info("Pattern clips and notes stay intact", palette::dim));
    details.push_back(info("Esc to change the recording source", palette::dim));
  }
  auto top =
      hbox({pane("Punch range", vbox(fields), !live) | size(WIDTH, EQUAL, left),
            pane(live ? "Recording" : "Song timing", vbox(details), live ? palette::record : palette::border) | flex}) |
      flex;
  Elements body = {studioBar(c, "PUNCH IN"), top};
  Elements rail = {hbox({text("0"), filler(), text("Lead ") | color(palette::accent),
                         text("  Record ") | color(palette::record), filler(), text(std::to_string(grid_->count()))}),
                   ruler(c, width)};
  if (live)
    rail.push_back(waveform(*take, width));
  else if (c.height >= 20)
    rail.push_back(text("Drag the ruler for a range · [ ] recalls a cue") | color(palette::dim));
  body.push_back(pane("Arrangement", vbox(rail), palette::border));
  const bool tooLong = span > static_cast<int64_t>(SampleLoader::kMaxSeconds * kSampleRate);
  const std::string status = live               ? " Recording to project · Esc discards this take"
                             : !notice_.empty() ? " " + notice_
                             : tooLong
                                 ? " Shorten the recording to 15 minutes or less"
                                 : " ↑ ↓ field   ← → adjust   Shift beat   Enter exact   Space rehearse   r record";
  body.push_back(text(fit(status, c.width)) | color(live || tooLong   ? palette::record
                                                    : notice_.empty() ? palette::value
                                                                      : palette::accent));
  return vbox(body);
}
}  // namespace ion::ui
