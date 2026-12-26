#include "ui/song_view.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <ftxui/screen/string.hpp>
#include <tuple>

#include "studio/clip_edit.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
Event key(char c) {
  return Event::Character(c);
}
std::string clockText(int64_t frame) {
  const auto cs = std::llround(static_cast<double>(frame) / 480.);
  return std::to_string(cs / 6000) + ":" + padded(static_cast<int>((cs / 100) % 60)) + "." +
         padded(static_cast<int>(cs % 100));
}
const char* level(int value) {
  constexpr const char* blocks[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  return blocks[std::clamp(value, 0, 8)];
}
int amplitude(float peak) {
  return peak < 1e-6f ? 0 : std::clamp(static_cast<int>(8.f + std::log2(peak)), 1, 8);
}
}  // namespace

void SongView::leave(Context& c) {
  if (shown_) c.session.stopSongPreview();
  shown_ = false;
  plan_.reset();
  map_ = {};
  version_.reset();
  move_.reset();
  anchor_ = focus_ = -1;
}

void SongView::toggle(Context& c) {
  if (shown_) {
    leave(c);
    return;
  }
  shown_ = true;
  center_ = true;
  refresh(c);
}
void SongView::refresh(Context& c) {
  if (!shown_) return;
  auto& s = c.session;
  c.cursor.sync(s);
  if (generation_ != s.projectGeneration()) {
    generation_ = s.projectGeneration();
    clipboard_ = {};
    anchor_ = focus_ = -1;
    zoom_ = left_ = snap_ = 0;
    center_ = true;
    move_.reset();
    plan_.reset();
  }
  if (move_ && move_->version != s.songVersion()) {
    move_.reset();
    c.flash = "Song changed · move cancelled";
  }
  if (!plan_ || version_.lock() != s.songVersion() || loading_ != s.samplesLoading()) {
    plan_ = s.timeline(s.song());
    ends_.assign(s.song().clips.size(), -1);
    for (auto region : plan_->songRegions) {
      const auto& r = plan_->regions[region];
      ends_[r.index] = r.end;
    }
    version_ = s.songVersion();
    loading_ = s.samplesLoading();
    map_ = {};
    if (anchor_ >= plan_->count()) anchor_ = -1;
  }
}
void SongView::tick(Context& c) {
  if (!shown_) return;
  const auto& tr = c.module.transport();
  if (!move_ && anchor_ < 0 && c.cursor.follow && tr.playing.load() && !tr.preview.load()) {
    c.cursor.order = tr.order.load();
    c.cursor.repeat = tr.repeat.load();
    c.cursor.row = tr.row.load();
    c.cursor.sync(c.session);
  }
}
void SongView::build(Context& c) {
  refresh(c);
  const int n = plan_->count(), current = c.cursor.global(c.session);
  labelWidth_ = c.width >= 100 ? 19 : c.width >= 70 ? 14 : 8;
  gridWidth_ = std::clamp(c.width - labelWidth_ - 4, 10, 4096);
  const int scale = 1 << zoom_;
  span_ = std::max(1, (n + scale - 1) / scale);
  if (center_ || current < left_ || current >= left_ + span_) {
    left_ = current - span_ / 2;
    center_ = false;
  }
  left_ = std::clamp(left_, 0, n - span_);
  if (width_ != gridWidth_ || map_.first != left_ || map_.end != left_ + span_) {
    width_ = gridWidth_;
    map_ = playbackOverview(c.session.song(), *plan_, left_, left_ + span_, width_, true);
  }
}
int SongView::at(int x) const {
  return left_ + static_cast<int>(static_cast<int64_t>(std::clamp(x, 0, width_ - 1)) * span_ / width_);
}
int SongView::column(int x) const {
  return map_.at(at(x));
}
int SongView::xAt(int row) const {
  if (row < left_) return -1;
  if (row >= left_ + span_) return width_;
  if (span_ >= width_) return map_.at(row);
  return ((row - left_) * width_ + span_ - 1) / span_;
}
int SongView::step(Context& c) const {
  auto& s = c.session.song();
  return snap_ == 0 ? 1 : snap_ == 1 ? s.rowsPerBeat : s.rowsPerBeat * s.beatsPerBar;
}
void SongView::seek(Context& c, int row, bool mark) {
  if (mark && anchor_ < 0) anchor_ = c.cursor.global(c.session);
  c.cursor.seek(c.session, row);
  if (c.module.transport().playing.load()) c.cursor.follow = false;
  focus_ = -1;
}
std::pair<int, int> SongView::range(Context& c) const {
  const int row = c.cursor.global(c.session);
  return anchor_ < 0 ? std::pair{row, row + 1} : std::pair{std::min(anchor_, row), std::max(anchor_, row) + 1};
}

std::vector<int> SongView::overlapping(Context& c) const {
  const auto& list = c.session.song().clips;
  const auto row = c.cursor.global(c.session);
  std::vector<int> indexes;
  const bool ready = plan_ && version_.lock() == c.session.songVersion();
  for (int i = 0; i < static_cast<int>(list.size()); ++i) {
    const auto& clip = list[i];
    if (clip.track != c.track || clip.row >= row + 1 || clip.row + clip.length <= row) continue;
    // An unlooped file can end before its editable crop. Preserve a way
    // to select missing files and trim them even while the sample loads.
    if (ready && ends_[i] >= 0 && ends_[i] <= plan_->rows[row].frame) continue;
    indexes.push_back(i);
  }
  // A later start sits at the front of the selection, then the newer layer.
  std::sort(indexes.begin(), indexes.end(),
            [&](int a, int b) { return std::tie(list[a].row, a) > std::tie(list[b].row, b); });
  return indexes;
}
int SongView::focused(Context& c) const {
  auto ids = overlapping(c);
  if (ids.empty()) return -1;
  return std::find(ids.begin(), ids.end(), focus_) == ids.end() ? ids.front() : focus_;
}
void SongView::next(Context& c, int dir) {
  const auto& list = c.session.song().clips;
  const auto row = c.cursor.global(c.session);
  std::vector<int> items;
  for (int i = 0; i < static_cast<int>(list.size()); ++i)
    if (list[i].track == c.track) items.push_back(i);
  if (items.empty()) {
    c.flash = "No song clips on this track · D opens the browser";
    return;
  }
  std::sort(items.begin(), items.end(),
            [&](int a, int b) { return std::tie(list[a].row, a) < std::tie(list[b].row, b); });
  const auto count = static_cast<int>(items.size());
  auto current = std::find(items.begin(), items.end(), focused(c));
  int index = 0;
  if (current != items.end())
    index = (static_cast<int>(current - items.begin()) + dir + count) % count;
  else {
    auto it = std::lower_bound(items.begin(), items.end(), row, [&](int id, int r) { return list[id].row < r; });
    index = (static_cast<int>(it - items.begin()) + (dir < 0 ? -1 : 0) + count) % count;
  }
  anchor_ = -1;
  seek(c, static_cast<int>(list[items[index]].row));
  focus_ = items[index];
}
void SongView::openClip(Context& c) {
  c.cursor.songClips = true;
  c.clipIndex = focused(c);
  c.request = Context::Request::ShowClips;
}

void SongView::edit(Context& c, char action) {
  const int index = focused(c);
  if (index < 0) {
    c.flash = "Select a song clip first · D opens the clip browser";
    return;
  }
  auto s = c.session.song();
  const auto& a = s.clips[index];
  const auto row = c.cursor.global(c.session);
  std::string label;
  int nextIndex = index;
  double to = row;
  if (action == 'c') {
    splitClip(s, index, row);
    ++nextIndex;
    label = "Split song clip";
  } else if (action == 'd') {
    to = a.row + a.length;
    duplicateClip(s, index, to, a.track);
    nextIndex = static_cast<int>(s.clips.size()) - 1;
    label = "Repeat song clip";
  } else if (action == 'h' || action == 'J') {
    auto ids = overlapping(c);
    if (ids.size() != 2) throw std::invalid_argument("Place the cursor where exactly two song clips overlap");
    const auto curve = action == 'J' ? FadeCurve::Linear : FadeCurve::Power;
    crossfadeAudio(c.session, s, ids[0], ids[1], curve);
    label = action == 'J' ? "Linear crossfade" : "Equal-power crossfade";
  } else if (action == 't') {
    if (anchor_ < 0) throw std::invalid_argument("Mark a range with b first");
    auto [lo, hi] = range(c);
    to = std::max(a.row, double(lo));
    trimClip(s, index, to, std::min(a.row + a.length, double(hi)));
    label = "Trim song clip";
  } else if (action == 'r') {
    s.clips[index].reverse = !a.reverse;
    label = "Reverse song clip";
  } else
    return;
  if (change(c, std::move(s), label)) {
    anchor_ = -1;
    seek(c, static_cast<int>(to));
    focus_ = nextIndex;
    c.flash = label + " · Ctrl+Z undoes";
  }
}

void SongView::copy(Context& c, bool cut, bool erase) {
  Clipboard part;
  const auto& s = c.session.song();
  const auto [lo, hi] = range(c);
  int index = -1;
  if (anchor_ >= 0) {
    part.first = lo;
    part.length = hi - lo;
    for (const auto& clip : s.clips) {
      if (clip.track != c.track) continue;
      const double start = std::max<double>(clip.row, lo), end = std::min<double>(clip.row + clip.length, hi);
      if (end > start) part.clips.push_back(clipWindow(clip, start, end));
    }
  } else {
    index = focused(c);
    if (index >= 0) {
      part.clips = {s.clips[index]};
      part.first = s.clips[index].row;
      part.length = s.clips[index].length;
    }
  }
  if (part.clips.empty()) {
    c.flash = "No song audio selected · Enter edits tracker notes";
    return;
  }
  if (cut || erase) {
    auto result = s;
    if (index < 0)
      clearSongAudio(result, c.track, lo, hi);
    else
      removeClip(result, index);
    if (!change(c, std::move(result), erase ? "Clear song audio" : "Cut song audio")) return;
    focus_ = -1;
  }
  anchor_ = -1;
  if (erase)
    c.flash = "Cleared song audio · Ctrl+Z undoes";
  else {
    clipboard_ = std::move(part);
    c.flash =
        std::string(cut ? "Cut " : "Copied ") + std::to_string(clipboard_.clips.size()) + " song clip(s) · V pastes";
  }
}

void SongView::paste(Context& c) {
  if (clipboard_.clips.empty()) {
    c.flash = "Copy song audio with y first";
    return;
  }
  auto s = c.session.song();
  const int row = c.cursor.global(c.session);
  if (s.clips.size() + clipboard_.clips.size() > kMaxSongClips)
    throw std::invalid_argument("Song would exceed 1024 clips");
  if (row + clipboard_.length > s.totalRows() + 1e-9)
    throw std::invalid_argument("Extend the song before pasting past the end");
  int first = static_cast<int>(s.clips.size());
  for (auto clip : clipboard_.clips) {
    clip.row = row + (clip.row - clipboard_.first);
    clip.track = c.track;
    s.clips.push_back(std::move(clip));
  }
  if (change(c, std::move(s), "Paste song audio")) {
    anchor_ = -1;
    focus_ = first;
    c.flash = "Pasted " + std::to_string(clipboard_.clips.size()) + " song clip(s) · Ctrl+Z undoes";
  }
}

void SongView::markCue(Context& c, bool task) {
  const auto [lo, hi] = range(c);
  prompt(c, task ? "Task for this track" : "Marker title", "",
         [from = lo, end = anchor_ < 0 ? 0 : hi, track = c.track, task](Context& ctx, const std::string& name) {
           if (name.empty()) return;
           auto song = ctx.session.song();
           Cue cue;
           cue.id = newCueId(song);
           cue.row = from;
           cue.end = end;
           cue.track = track;
           cue.status = task ? "open" : "marker";
           cue.title = name;
           song.cues.push_back(std::move(cue));
           if (change(ctx, std::move(song), task ? "Add task" : "Add marker"))
             ctx.flash = "Saved in project cues · Ctrl+N opens details";
         });
}

void SongView::startMove(Context& c) {
  const int index = focused(c);
  if (index < 0) {
    c.flash = "Move a song clip · [ ] visits clip starts";
    return;
  }
  const auto& clip = c.session.song().clips[index];
  move_ = Move{index, clip, c.track, c.cursor.global(c.session), c.session.songVersion()};
  anchor_ = -1;
  seek(c, static_cast<int>(clip.row));
  c.cursor.follow = false;
}
void SongView::finishMove(Context& c, bool commit, bool copy) {
  if (!move_) return;
  const auto& m = *move_;
  int index = m.index;
  if (commit) {
    if (c.session.songVersion() != m.version) {
      move_.reset();
      c.flash = "Project changed · move cancelled";
      return;
    }
    const double row = c.cursor.global(c.session) + (m.source.row - std::floor(m.source.row));
    if (row + m.source.length > m.version->totalRows() + 1e-9)
      throw std::invalid_argument("Move earlier or extend the song to fit");
    auto s = *m.version;
    if (copy) {
      duplicateClip(s, index, row, c.track);
      index = static_cast<int>(s.clips.size()) - 1;
    } else {
      s.clips[index].row = row;
      s.clips[index].track = c.track;
    }
    if (!change(c, std::move(s), copy ? "Copy song clip" : "Move song clip")) return;
    c.flash = copy ? "Clip copied · Ctrl+Z undoes" : "Clip moved · Ctrl+Z undoes";
  } else {
    c.track = m.track;
    seek(c, m.start);
    c.flash = "Move cancelled";
  }
  focus_ = index;
  move_.reset();
}

bool SongView::moveEvent(Context& c, const Event& e) {
  if (e == Event::Escape || e == Event::CtrlC || e == Event::CtrlZ)
    finishMove(c, false, false);
  else if (e == Event::Return || e == key('d'))
    finishMove(c, true, e == key('d'));
  else if (e == key('p') || e == key('?') || e == key(' '))
    return false;
  else if (e == key('z'))
    snap_ = (snap_ + 1) % 3;
  else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == kShiftLeft || e == kShiftRight) {
    const bool back = e == Event::ArrowLeft || e == kShiftLeft;
    const int distance = e == kShiftLeft || e == kShiftRight ? c.session.song().rowsPerBeat : step(c);
    seek(c, c.cursor.global(c.session) + (back ? -distance : distance));
  } else if (e == Event::ArrowUp || e == Event::ArrowDown)
    c.track = std::clamp(c.track + (e == Event::ArrowUp ? -1 : 1), 0, c.session.trackCount() - 1);
  else if (trackKey(c, e))
    c.track = trackKey(c, e).value_or(-1);
  else if (e == Event::Home)
    seek(c, 0);
  else if (e == Event::End)
    seek(c, plan_->count() - static_cast<int>(std::ceil(move_->source.length +
                                                        (move_->source.row - std::floor(move_->source.row)))));
  else
    c.flash = "Place with arrows · Enter moves · d copies · Esc cancels";
  return true;
}

void SongView::selectAt(Context& c, int track, int row) {
  if (!shown_) return;
  c.track = track;
  anchor_ = -1;
  seek(c, row);
}

bool SongView::event(Context& c, const Event& e) {
  try {
    const bool wasMoving = moving();
    refresh(c);
    if (wasMoving && !move_) return true;
    if (move_) return moveEvent(c, e);
    const int row = c.cursor.global(c.session);
    const auto& timing = plan_->rows[row];
    if (e == Event::Escape) {
      if (anchor_ >= 0)
        anchor_ = -1;
      else
        leave(c);
    } else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == kShiftLeft || e == kShiftRight) {
      const bool back = e == Event::ArrowLeft || e == kShiftLeft;
      seek(c, row + (back ? -step(c) : step(c)), e == kShiftLeft || e == kShiftRight);
    } else if (e == Event::ArrowUp || e == Event::ArrowDown) {
      c.track = std::clamp(c.track + (e == Event::ArrowUp ? -1 : 1), 0, c.session.trackCount() - 1);
      focus_ = -1;
    } else if (e == kShiftUp || e == key('<'))
      seek(c, timing.first == row && row > 0 ? plan_->rows[row - 1].first : timing.first);
    else if (e == kShiftDown || e == key('>'))
      seek(c, timing.end);
    else if (e == Event::PageUp || e == Event::PageDown)
      seek(c, row + (e == Event::PageUp ? -1 : 1) * std::max(1, span_ / 2));
    else if (e == Event::Home)
      seek(c, 0);
    else if (e == Event::End)
      seek(c, plan_->count() - 1);
    else if (e == key('b'))
      anchor_ = anchor_ >= 0 ? -1 : row;
    else if (e == key('f'))
      c.cursor.follow = !c.cursor.follow;
    else if (e == key('z'))
      snap_ = (snap_ + 1) % 3;
    else if (e == key('[') || e == key(']'))
      next(c, e == key('[') ? -1 : 1);
    else if (e == Event::Tab) {
      auto items = overlapping(c);
      if (items.size() > 1) {
        auto it = std::find(items.begin(), items.end(), focused(c));
        focus_ = it + 1 == items.end() ? items.front() : *(it + 1);
      } else
        c.flash = "Tab switches between overlapping song clips";
    } else if (e == key('j') || e == key('g'))
      promptNumber(
          c, "Song row", row, 0, plan_->count() - 1, [this](Context& ctx, double n) { seek(ctx, static_cast<int>(n)); },
          true);
    else if (e == key('+') || e == key('=') || e == key('-') || e == key('0')) {
      if (e == key('0'))
        zoom_ = 0;
      else if (e == key('-'))
        zoom_ = std::max(0, zoom_ - 1);
      else if ((1 << zoom_) < plan_->count())
        zoom_ = std::min(zoom_ + 1, 17);
      center_ = true;
    } else if (e == key('G')) {
      auto [from, end] = range(c);
      if (anchor_ < 0) {
        from = timing.first;
        end = timing.end;
      }
      c.session.play({from, LoopMode::Range, from, end});
    } else if (e == key('P')) {
      auto [from, end] = range(c);
      c.punchRows = std::pair{from, anchor_ < 0 ? plan_->count() : end};
      c.request = Context::Request::ShowPunch;
    } else if (e == key('D'))
      openClip(c);
    else if (e == Event::Return)
      c.request = Context::Request::ShowTracker;
    else if (e == key('k') || e == key('Q'))
      markCue(c, e == key('Q'));
    else if (e == key('e'))
      startMove(c);
    else if (e == key('y') || e == Event::CtrlX || e == key('x') || e == Event::Delete)
      copy(c, e == Event::CtrlX || e == key('x'), e == Event::Delete);
    else if (e == key('V') || e == Event::CtrlV)
      paste(c);
    else if (e == key('c') || e == key('d') || e == key('h') || e == key('J') || e == key('t') || e == key('r'))
      edit(c, e.character().front());
    else
      return false;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}
bool SongView::audition(Context& c) {
  if (move_) c.flash = "Playing saved positions · Enter commits this move";
  return studioSpace(c);
}
Hints SongView::hints() const {
  if (move_)
    return {{"⏎", "Move"},    {"d", "Copy"}, {"Esc", "Cancel"},       {"← →", "Place"},
            {"↑ ↓", "Track"}, {"z", "Step"}, {"Shift ← →", "By beat"}};
  return {{"H", "Order"},   {"b", "Range"}, {"+ −", "Zoom"}, {"G", "Loop"},      {"P", "Punch"}, {"D", "Clip"},
          {"⏎", "Tracker"}, {"e", "Move"},  {"c", "Split"},  {"h", "Crossfade"}, {"?", "Guide"}};
}
Hints SongView::guide() const {
  if (move_) return hints();
  return {{"H", "Order list"},
          {"← →", "Position"},
          {"↑ ↓", "Track"},
          {"z", "Step by row, beat or bar"},
          {"< >", "Occurrence"},
          {"PgUp PgDn", "Half page"},
          {"j", "Go to absolute row"},
          {"+ − 0", "Zoom in / out / full song"},
          {"f", "Follow playback"},
          {"b", "Mark rows or clear selection"},
          {"Shift ← →", "Extend selection"},
          {"G", "Loop marked rows or occurrence"},
          {"P", "Punch into marked rows"},
          {"⏎", "Tracker at cursor"},
          {"D", "Edit waveform / add audio"},
          {"[ ]", "Song clip starts"},
          {"Tab", "Choose overlapping clip"},
          {"e", "Move or copy song clip"},
          {"c", "Split at row"},
          {"d", "Duplicate after"},
          {"r", "Reverse"},
          {"t", "Trim to marked rows"},
          {"h", "Equal-power crossfade"},
          {"J", "Linear crossfade"},
          {"y", "Copy clip or range of song audio"},
          {"V", "Paste at row"},
          {"x", "Cut clip or range"},
          {"Del", "Clear clip or range"},
          {"k", "Mark location or range"},
          {"Q", "Add task"},
          {"^N", "All cues"},
          {"Esc", "Clear range / back"}};
}

namespace {
// Group adjacent glyphs with identical styling. This keeps a wide empty
// terminal inexpensive, particularly when following the transport.
struct Line {
  Elements items;
  std::string run;
  Color fg = palette::dim, bg = palette::surface;
  bool underline = false;
  void flush() {
    if (run.empty()) return;
    auto group = text(run) | color(fg) | bgcolor(bg);
    items.push_back(underline ? group | underlined : group);
    run.clear();
  }
  void add(const std::string& ch, Color ink, Color paper, bool under = false) {
    if (fg != ink || bg != paper || under != underline) flush();
    fg = ink;
    bg = paper;
    underline = under;
    run += ch;
  }
  Element finish() {
    flush();
    return hbox(std::move(items));
  }
};
}  // namespace
Element SongView::header(Context& c) {
  const auto& s = c.session.song();
  const auto cur = c.cursor.global(c.session);
  const auto bar = s.rowsPerBeat * s.beatsPerBar;
  const auto [a, b] = range(c);
  int skipSection = 0, skipRow = 0;
  Line order, ruler;
  // A labelled entry starts a section that lasts until the next label: show the names, not
  // every entry's number, when there's any label.
  struct Section {
    int first, end;
    std::string name;
  };
  std::vector<Section> sections;
  int total = 0;
  for (const auto& entry : s.order) {
    const int p = s.index(entry.pattern);
    if (p < 0) continue;
    if (!entry.label.empty() || sections.empty()) {
      if (!sections.empty()) sections.back().end = total;
      sections.push_back({total, 0, entry.label.empty() ? s.patterns[static_cast<std::size_t>(p)].name : entry.label});
    }
    total += s.patterns[static_cast<std::size_t>(p)].rows * entry.repeat;
  }
  if (!sections.empty()) sections.back().end = total;
  const bool named = std::any_of(s.order.begin(), s.order.end(), [](const auto& e) { return !e.label.empty(); });
  const auto sectionAt = [&](int row) {
    std::size_t i = 0;
    while (i + 1 < sections.size() && sections[i].end <= row) ++i;
    return i;
  };
  for (int x = 0; x < width_; ++x) {
    const auto& bin = map_.columns[column(x)];
    const auto& head = plan_->rows[bin.row];
    const auto& time = bin.sections && head.row > 0 ? plan_->rows[head.end] : head;
    const bool start = x == 0 || column(x - 1) != column(x);
    const auto bg = time.order % 2 == 0 ? palette::raised : palette::borderSubtle;
    if (named) {
      if (x >= skipSection) {
        const auto i = sectionAt(x == 0 ? bin.row : bin.end - 1);
        const auto& section = sections[i];
        const int w = std::max(1, (section.end >= total ? width_ : std::min(width_, xAt(section.end))) - x);
        const auto label = fit("▏" + section.name, w);
        order.add(label + std::string(static_cast<std::size_t>(std::max(0, w - string_width(label))), ' '),
                  cur >= section.first && cur < section.end ? palette::accent : palette::text,
                  i % 2 == 0 ? palette::raised : palette::borderSubtle);
        skipSection = x + w;
      }
    } else if (x >= skipSection) {
      if (start && (x == 0 || bin.sections)) {
        const int next = xAt(time.end);
        const int w = std::max(1, next - x);
        const auto& section = s.order[time.order];
        const auto name = section.label.empty() ? s.patterns[time.pattern].name : section.label;
        std::string label = w <= 2 ? "│" : "▏" + std::to_string(time.order + 1);
        if (w > 5) label += " " + name;
        if (w > 5 && section.repeat > 1) label += " ×" + std::to_string(time.repeat + 1);
        label = fit(label, w);
        order.add(label, cur >= time.first && cur < time.end ? palette::accent : palette::text, bg);
        skipSection = x + string_width(label);
      } else
        order.add(" ", palette::faint, bg);
    }
    if (x >= skipRow) {
      const bool selected = anchor_ >= 0 && a < bin.end && b > bin.row;
      const auto paper = selected ? palette::selectedOff : palette::surface;
      const int nextBar = ((bin.row + bar - 1) / bar) * bar;
      if (start && bin.cues) {
        ruler.add(bin.tasks ? "!" : "◆", bin.tasks ? palette::accent : palette::lilac, paper);
        skipRow = x + 1;
      } else if (start && (nextBar < bin.end || x == 0) && x + 9 < width_) {
        const auto label = std::to_string(x == 0 ? bin.row : nextBar);
        int space = string_width(label) + 2;
        for (int j = 1; j < space; ++j)
          if (column(x + j) != column(x) && map_.columns[column(x + j)].cues) space = j;
        if (space >= string_width(label)) {
          ruler.add(label + std::string(static_cast<std::size_t>(space - string_width(label)), ' '), palette::dim,
                    paper);
          skipRow = x + space;
        } else
          ruler.add("┊", palette::dim, paper);
      } else if (start && bin.busPoints)
        ruler.add("●", palette::lilac, paper);
      else if (start && bin.row <= cur && cur < bin.end)
        ruler.add("▼", palette::accent, paper);
      else
        ruler.add(start && bin.row % s.rowsPerBeat == 0 ? "┊" : " ", palette::faint, paper);
    }
  }
  Hit hit;
  const int first = left_, span = span_, w = width_;
  const auto address = [first, span, w](int x) {
    return first + static_cast<int>(static_cast<int64_t>(std::clamp(x, 0, w - 1)) * span / w);
  };
  hit.at = [this, address](Context& ctx, int x, int) { selectAt(ctx, ctx.track, address(x)); };
  hit.stroke = [this, address](Context& ctx, int x, int) {
    if (shown_) seek(ctx, address(x), !move_);
  };
  auto labels = vbox({text(named ? " Section" : " Order") | color(palette::value),
                      text(labelWidth_ >= 12 ? " Row · cues" : " Row") | color(palette::dim)}) |
                size(WIDTH, EQUAL, labelWidth_);
  return hbox({text(" "), labels, c.hit(vbox({order.finish(), ruler.finish()}), std::move(hit)), text(" ")});
}

Element SongView::strip(Context& c, int track, int height) {
  const bool selected = track == c.track;
  const auto& song = c.session.song();
  const auto& tr = c.module.transport();
  const auto scope = static_cast<uint16_t>(track);
  const bool mute = c.session.param({scope, kMute}) > 0, solo = c.session.param({scope, kSolo}) > 0;
  const auto& m = c.module.status().track[track];
  const int cur = c.cursor.global(c.session);
  const int play = tr.playing.load() && !tr.preview.load() ? tr.global.load() : -1;
  const auto [lo, hi] = range(c);
  const int index = selected ? focused(c) : -1;
  const auto* clip = index < 0 ? nullptr : &song.clips[index];
  int64_t last = clip ? plan_->frameAt(clip->row + clip->length) : 0;
  if (clip && ends_[index] >= 0) last = ends_[index];
  const int bar = song.rowsPerBeat * song.beatsPerBar;
  const auto tint = mute ? palette::record : solo ? palette::green : selected ? palette::accent : palette::dim;
  const auto tag = std::string(mute ? "M" : solo ? "S" : "T") + std::to_string(track + 1);
  const auto paper = selected ? palette::borderSubtle : track % 2 ? palette::surface : palette::bg;
  const auto title = fit(trackLabel(c, track), labelWidth_ - 5);
  Elements labels = {
      hbox({text(" " + tag + " ") | bold | color(tint), text(title) | color(selected ? palette::text : palette::dim)})};
  if (height >= 2)
    labels.push_back(hbox(
        {text(" "), levelBar(std::max(m.peakLeft.load(), m.peakRight.load()), labelWidth_ - 3, selected), text(" ")}));
  if (height >= 3) labels.push_back(text(labelWidth_ >= 10 ? "    Auto" : "   A") | color(palette::faint));
  while (static_cast<int>(labels.size()) < height) labels.push_back(text(""));
  auto label = vbox(labels) | size(WIDTH, EQUAL, labelWidth_) | bgcolor(paper);
  Elements rows;
  for (int y = 0; y < height; ++y) {
    Line glyphs;
    for (int x = 0; x < width_; ++x) {
      const auto& bin = map_.columns[column(x)];
      const auto& lane = bin.tracks[track];
      const bool start = x == 0 || column(x - 1) != column(x);
      const bool mark = selected && anchor_ >= 0 && lo < bin.end && hi > bin.row;
      const bool cursor = cur >= bin.row && cur < bin.end;
      const bool playing = play >= bin.row && play < bin.end;
      const bool grid = start && (bin.row % bar == 0 || bin.sections);
      const bool beat = start && bin.row % song.rowsPerBeat == 0;
      const bool audio = lane.songClips || lane.patternClips;
      const bool note = lane.attacks || lane.held || lane.cuts;
      const bool point = start && (lane.songPoints || lane.patternPoints);
      const bool under =
          clip && bin.row < clip->row + clip->length && bin.stop > plan_->frameAt(clip->row) && bin.frame < last;
      const bool preview = selected && move_ && bin.end > cur &&
                           bin.row < cur + (move_->source.row - std::floor(move_->source.row)) + move_->source.length;
      const bool wave = height == 1 ? audio && !note : y == 1;
      const bool data = height < 3 ? (y == 0 && !note && !(height == 1 && wave)) : y == 2;
      const bool band = bin.row / bar % 2 != 0;
      Color ink = grid ? palette::faint : palette::border;
      Color bg = mark        ? palette::selectedOff
                 : selected  ? (band ? palette::borderSubtle : palette::raised)
                 : track % 2 ? (band ? palette::raised : palette::surface)
                             : (band ? palette::surface : palette::bg);
      std::string glyph = grid ? "│" : beat ? "·" : " ";
      if (wave && audio) {
        glyph = lane.peak > 1e-6f ? level(amplitude(lane.peak)) : "─";
        if (lane.songClips + lane.patternClips > 1 && start) glyph = "╳";
        ink = lane.songClips ? palette::green : palette::value;
      } else if (data && point) {
        glyph = lane.songPoints ? "◆" : "◇";
        ink = palette::lilac;
      } else if (y == 0 && note) {
        glyph = lane.attacks ? level((lane.velocity + 15) / 16) : lane.cuts && start ? "×" : "─";
        ink = lane.attacks ? palette::value : lane.cuts ? palette::record : palette::dim;
      } else if (y >= 3) {
        glyph = grid ? "┼" : "─";
        ink = palette::border;
      }
      if (mute) ink = palette::faint;
      if (preview && wave) {
        ink = palette::bg;
        bg = palette::lilac;
        glyph = "▒";
      }
      if (cursor || playing) {
        if (selected) {
          bg = playing ? palette::green : palette::accent;
          ink = palette::bg;
        } else if (start) {
          bg = playing ? palette::green : palette::selectedOff;
          if (playing) ink = palette::bg;
        }
      }
      glyphs.add(glyph, ink, bg, wave && under);
    }
    rows.push_back(glyphs.finish());
  }
  Hit hit;
  const int first = left_, span = span_, w = width_;
  auto address = [first, span, w](int x) {
    return first + static_cast<int>(static_cast<int64_t>(std::clamp(x, 0, w - 1)) * span / w);
  };
  hit.at = [this, track, address](Context& ctx, int x, int) { selectAt(ctx, track, address(x)); };
  hit.stroke = [this, address](Context& ctx, int x, int) {
    if (shown_) seek(ctx, address(x), !move_);
  };
  for (int y = 0; y < height; ++y) {
    hit.open = move_ ? Event::Return : y == 1 ? key('D') : y == 2 ? key('U') : Event::Return;
    rows[y] = c.hit(rows[y], hit);
  }
  auto id = c.item(label, [this, track](Context& ctx) {
    ctx.track = track;
    focus_ = -1;
  });
  return hbox({text(" "), id, vbox(std::move(rows)), text(" ")});
}

Element SongView::footer(Context& c) {
  const auto& s = c.session.song();
  const auto row = c.cursor.global(c.session);
  const auto [a, b] = range(c);
  const int index = focused(c);
  const auto& col = map_.columns[map_.at(row)].tracks[c.track];
  const auto stepLabel = snap_ == 0 ? "row" : snap_ == 1 ? "beat" : "bar";
  Elements first = {c.button(badge("T" + std::to_string(c.track + 1), palette::accent), key('T')),
                    c.button(text(" Row " + std::to_string(row) + " ") | color(palette::text) | bold, key('g')),
                    text(clockText(plan_->rows[row].frame) + " ") | color(palette::dim)};
  if (anchor_ >= 0) {
    first.push_back(
        badge("MARK " + std::to_string(a) + "…" + std::to_string(b - 1) + " · " + std::to_string(b - a) + " rows",
              palette::accent, false));
  } else if (move_)
    first.push_back(
        badge("MOVE T" + std::to_string(move_->track + 1) + " → T" + std::to_string(c.track + 1), palette::lilac));
  else
    first.push_back(text(" of " + clockText(plan_->duration())) | color(palette::dim));
  first.push_back(filler());
  first.push_back(c.button(badge(stepLabel, palette::value, false), key('z')));
  if (c.width >= 92)
    first.push_back(
        c.button(text(c.cursor.follow ? " Follow " : " Free ") | color(c.cursor.follow ? palette::green : palette::dim),
                 key('f')));
  first.push_back(c.button(text(" ×" + std::to_string(1 << zoom_) + " ") | color(palette::accent), key('+')));
  Elements lines = {hbox(first)};
  const auto& clips = s.clips;
  if (move_) {
    auto to = row + (move_->source.row - std::floor(move_->source.row));
    bool valid = to + move_->source.length <= s.totalRows() + 1e-9;
    lines.push_back(text(" " + fit(std::filesystem::path(move_->source.file).filename().string(), 20) + " → " +
                         decimal(to) + "…" + decimal(to + move_->source.length) +
                         (valid ? "  Enter move · d copy · Esc cancel" : "  Beyond end")) |
                    color(valid ? palette::lilac : palette::record));
  } else if (index >= 0) {
    const auto& clip = clips[index];
    int layers = static_cast<int>(overlapping(c).size());
    auto file = std::filesystem::path(clip.file).filename().string();
    const auto info = " Song #" + std::to_string(index + 1) + "  " + fit(file, std::clamp(c.width - 60, 8, 34)) + "  " +
                      decimal(clip.row) + "…" + decimal(clip.row + clip.length) + (clip.reverse ? " REV" : "");
    lines.push_back(
        hbox({text(fit(info, c.width - 19)) | color(palette::green), filler(),
              text(layers > 1 ? std::to_string(layers) + " layers · Tab " : "D waveform ") | color(palette::dim)}));
  } else if (col.patternClips) {
    lines.push_back(text(" Linked pattern audio · Enter opens tracker · D then G switches clip scope") |
                    color(palette::value));
  } else {
    lines.push_back(hbox({text(" ▅ Notes  ") | color(palette::value), text("▃ Audio  ") | color(palette::green),
                          text("◆ Automation  ") | color(palette::lilac),
                          text("│ Occurrence  ·  +/- zoom  0 fit") | color(palette::dim)}));
  }
  if (c.height >= 28) {
    const auto& timing = plan_->rows[row];
    const auto& order = s.order[timing.order];
    const auto& pattern = s.patterns[timing.pattern];
    const std::string detail = " " + fit(order.label.empty() ? pattern.name : order.label, 18) + " ×" +
                               std::to_string(timing.repeat + 1) + "/" + std::to_string(order.repeat) + "   ";
    lines.push_back(hbox(
        {text(detail) | color(palette::dim),
         text("View " + std::to_string(left_) + "…" + std::to_string(left_ + span_ - 1) + " ") | color(palette::value),
         filler(),
         text(anchor_ >= 0 ? clockText(plan_->rows[b].frame - plan_->rows[a].frame) + " marked  "
                           : "Click or drag to select  ") |
             color(palette::dim)}));
  }
  return vbox(std::move(lines)) | bgcolor(palette::surface);
}
Element SongView::render(Context& c) {
  build(c);
  const bool frame = c.height >= 26;
  // Two lane rows per strip fit at 80 × 24. At 35 lines and above,
  // automation has an independent lane and each track has a meter.
  int available = c.height - 8 - (frame ? 2 : 0) - (c.height >= 28 ? 1 : 0);
  const int count = c.session.trackCount();
  // Songs with more tracks than lines show the ones around the selected track.
  const int shown = std::clamp(available / (count > 8 ? 2 : 1), 1, count);
  int lanes = std::clamp(available / shown, 1, 4);
  top_ = std::clamp(std::clamp(top_, c.track - shown + 1, c.track), 0, count - shown);
  Elements grid = {header(c)};
  for (int track = top_; track < top_ + shown; ++track) {
    int h = lanes + (track == c.track && available > lanes * shown && lanes < 3 ? 1 : 0);
    grid.push_back(strip(c, track, h));
  }
  grid.push_back(filler());
  auto view = vbox(std::move(grid));
  if (frame)
    view = pane(move_ ? "Place song clip" : "Overview · notes / audio" + std::string(lanes >= 3 ? " / automation" : "") +
                                             (shown < count ? " · tracks " + std::to_string(top_ + 1) + "–" + std::to_string(top_ + shown) + " of " + std::to_string(count) : ""),
                view, true);
  else
    view = hbox({text(" "), view, text(" ")});
  return vbox({studioBar(c, "SONG VIEW"), view | flex, footer(c)});
}
}  // namespace ion::ui
