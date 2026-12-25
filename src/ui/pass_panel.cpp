#include "ui/pass_panel.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <utility>

#include "audio/pipewire_out.h"
#include "project/pass_files.h"
#include "studio/controls.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
Event key(char k) {
  return Event::Character(k);
}
int wrap(int i, int size) {
  return (i + size) % size;
}
const char* sourceName(RecSource source) {
  switch (source) {
    case RecSource::Master:
      return "Master";
    case RecSource::Input:
      return "PipeWire input";
    case RecSource::Tracks:
      return "Track sum";
  }
  return "";
}
std::string tracks(const std::bitset<kMaxTracks>& mask) {
  std::string s;
  for (int t = 0; t < kMaxTracks; ++t)
    if (mask[static_cast<std::size_t>(t)]) {
      if (!s.empty()) s += " ";
      s += std::to_string(t + 1);
    }
  return s.empty() ? "—" : s;
}
std::string filename(const PassSet& s) {
  return std::filesystem::path(s.file).filename().string();
}
std::string target(Context& c, int t) {
  auto name = c.session.song().names[t];
  if (name.empty()) name = engineLabel(c.session.track(t).engine);
  return "T" + std::to_string(t + 1) + " · " + name;
}
const char* level(float peak) {
  constexpr const char* bar[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  return bar[std::clamp(peak < 1.e-6f ? 0 : static_cast<int>(8.f + std::log2(peak)), peak < 1.e-6f ? 0 : 1, 8)];
}
Color ink(int number) {
  const Color colors[] = {palette::green, palette::lilac, palette::value, palette::accent};
  return number ? colors[(number - 1) % 4] : palette::faint;
}
int64_t duration(Context& c, int start, int end) {
  const auto& song = c.session.song();
  const auto& entry = song.order[c.cursor.order];
  auto tempo = entry.bpm > 0 ? entry.bpm : song.bpm;
  const double frames = 60. * kSampleRate / (tempo * song.rowsPerBeat);
  const int rows = pattern(c).rows;
  auto at = [&](int i) { return (i + (i < rows && i % 2 ? song.swing : 0.)) * frames; };
  return std::llround(at(end) - at(start));
}
constexpr int kDetail = 8;  // waveform bins per tracker row
}  // namespace

void PassPanel::setup(Context& c) {
  c.session.stopSongPreview();
  start_ = c.cursor.row;
  end_ = pattern(c).rows;
  track_ = c.track;
  field_ = 0;
  page_ = Page::Setup;
  replace_ = false;
}
void PassPanel::browse(Context& c) {
  c.session.stopSongPreview();
  files_ = listPassSets(c.session.recordingsDir());
  browsing_ = 0;
  page_ = Page::Library;
}
void PassPanel::leave(Context& c) {
  if (!visible()) return;
  if (page_ != Page::Capture) c.session.stopSongPreview();
  page_ = Page::Closed;
  sample_.reset();
  peaks_.clear();
  layout_.reset();
  replace_ = false;
}
int PassPanel::links(Context& c) const {
  int count = 0;
  const auto& id = pattern(c).id;
  for (const auto& entry : c.session.song().order)
    if (entry.pattern == id) count += entry.repeat;
  return count;
}
void PassPanel::record(Context& c) {
  auto& s = c.session;
  std::string error;
  if (s.recSetup().source == RecSource::Input && (!c.audio || !c.audio->startInput(error))) {
    c.flash = c.audio ? error : "Input needs an active PipeWire connection";
    return;
  }
  const auto base = s.song().startRow(c.cursor.order, c.cursor.repeat);
  if (!s.armPasses(base + start_, base + end_, track_, count_, lead_, error)) {
    if (c.audio) c.audio->stopInput();
    c.flash = error;
    return;
  }
  page_ = Page::Capture;
  waiting_ = true;
}
void PassPanel::open(Context& c, PassSet source, bool fresh) {
  c.session.stopSongPreview();
  const bool same = source_ && *source_ == source;
  source_ = std::move(source);
  const auto& set = *source_;
  if (!same || fresh) {
    undo_.clear();
    redo_.clear();
    picks_ = {std::vector<int>(set.rows, set.count), 5};
    row_ = 0;
    anchor_ = -1;
    hover_ = set.count - 1;
    firstDest_ = set.first;
    destTrack_ = set.track;
    if (!fresh && pattern(c).id != set.pattern) {
      firstDest_ = c.cursor.row;
      destTrack_ = c.track;
    }
  }
  page_ = Page::Comp;
  sample_.reset();
  peaks_.clear();
  c.track = destTrack_;
  refresh(c, !same || fresh);
  auto path = c.session.resolveSample(set.file);
  if (!c.session.clipSample(set.file) && !c.session.previewed(path)) c.session.preview(path, false);
  load(c);
}
void PassPanel::refresh(Context& c, bool recall) {
  if (!source_) return;
  replace_ = false;
  peaks_.clear();
  grid_.reset();
  layout_ = c.session.songVersion();
  order_ = c.cursor.order;
  repeat_ = c.cursor.repeat;
  state_ = {};
  problem_.clear();
  try {
    const auto t = c.session.timeline(*layout_);
    const int base = layout_->startRow(order_, repeat_);
    if (firstDest_ < 0 || firstDest_ + source_->rows > pattern(c).rows)
      throw std::invalid_argument("Range crosses this pattern · j changes the start");
    grid_ = compGrid(*t, base + firstDest_, destTrack_, source_->rows);
    state_ = inspectComp(pattern(c), *source_, *grid_);
    if (recall && state_.editable()) {
      picks_ = state_.prior;
      const auto selected = std::find_if(picks_.rows.begin(), picks_.rows.end(), [](int n) { return n > 0; });
      if (selected != picks_.rows.end()) hover_ = *selected - 1;
    }
  } catch (const std::exception& ex) {
    problem_ = ex.what();
  }
}
void PassPanel::load(Context& c) {
  if (!peaks_.empty() || !source_) return;
  const auto& set = *source_;
  auto path = c.session.resolveSample(set.file);
  auto sample = sample_ ? sample_ : c.session.clipSample(set.file);
  if (!sample) sample = c.session.previewed(path);
  if (!sample) return;
  if (sample->frames != set.framesPerPass * set.count || sample->channels != 2) {
    problem_ = "Recording length or channel count changed";
    return;
  }
  sample_ = std::move(sample);
  const auto* l = sample_->channel(0);
  const auto* r = sample_->channel(1);
  peaks_.resize(set.count * set.rows * kDetail);
  // Bins follow the swung grid if available, so each row's display lines up
  // with the clips that will be placed on it.
  for (int take = 0; take < set.count; ++take)
    for (int row = 0; row < set.rows; ++row) {
      auto index = [&](int bin) {
        const double f = static_cast<double>(bin) / kDetail;
        const double phase =
            grid_ ? std::lerp(static_cast<double>(grid_->at[row]), static_cast<double>(grid_->at[row + 1]), f) /
                        static_cast<double>(grid_->at.back())
                  : (row + f) / set.rows;
        return take * set.framesPerPass + std::llround(phase * static_cast<double>(set.framesPerPass));
      };
      for (int b = 0; b < kDetail; ++b) {
        const auto first = index(b), end = index(b + 1);
        float peak = 0;
        for (auto i = first; i < end; ++i) peak = std::max(peak, std::max(std::abs(l[i]), std::abs(r[i])));
        peaks_[(take * set.rows + row) * kDetail + b] = peak;
      }
    }
}
void PassPanel::tick(Context& c) {
  auto& s = c.session;
  if (generation_ != s.projectGeneration()) {
    *this = PassPanel{};
    generation_ = s.projectGeneration();
  }
  if (!visible()) return;
  if (page_ == Page::Capture && !s.take()) {
    if (waiting_ && s.lastPasses())
      open(c, *s.lastPasses(), true);
    else
      setup(c);
    waiting_ = false;
  }
  if (page_ == Page::Setup) {
    const auto rows = pattern(c).rows;
    start_ = std::clamp(start_, 0, rows - 1);
    end_ = std::clamp(end_, start_ + 1, rows);
  }
  if (page_ == Page::Comp) {
    if (layout_ != s.songVersion() || order_ != c.cursor.order || repeat_ != c.cursor.repeat) refresh(c, false);
    load(c);
  }
}
int PassPanel::lo() const {
  return anchor_ < 0 ? row_ : std::min(anchor_, row_);
}
int PassPanel::hi() const {
  return anchor_ < 0 ? row_ : std::max(anchor_, row_);
}
void PassPanel::move(int to, bool mark) {
  if (mark && anchor_ < 0) anchor_ = row_;
  row_ = std::clamp(to, 0, source_->rows - 1);
}
void PassPanel::edit(Context& c, CompPick next) {
  if (next == picks_) return;
  c.session.stopSongPreview();
  if (undo_.size() >= 128) undo_.erase(undo_.begin());
  undo_.push_back(std::move(picks_));
  redo_.clear();
  picks_ = std::move(next);
}
void PassPanel::choose(Context& c, int value, bool all) {
  auto next = picks_;
  std::fill(next.rows.begin() + (all ? 0 : lo()), next.rows.begin() + (all ? source_->rows : hi() + 1), value);
  edit(c, std::move(next));
  anchor_ = -1;
}
void PassPanel::undo(Context& c, bool redo) {
  auto& from = redo ? redo_ : undo_;
  auto& to = redo ? undo_ : redo_;
  if (from.empty()) {
    c.flash = "No more take decisions";
    return;
  }
  c.session.stopSongPreview();
  to.push_back(std::move(picks_));
  picks_ = std::move(from.back());
  from.pop_back();
}

void PassPanel::play(Context& c, bool comp) {
  auto& s = c.session;
  const auto& status = c.module.transport();
  if (status.playing.load() && status.preview.load() && listenComp_ == comp) {
    s.stopSongPreview();
    return;
  }
  if (!grid_ || !sample_ || !problem_.empty()) {
    c.flash = problem_.empty() ? "Waiting for the take to load" : problem_;
    return;
  }
  try {
    CompPick selection = picks_;
    if (!comp) std::fill(selection.rows.begin(), selection.rows.end(), hover_ + 1);
    auto cuts = compClips(*source_, *grid_, selection);
    if (cuts.empty()) throw std::invalid_argument("Pick a take before previewing the comp");
    auto song = s.song();
    std::erase_if(song.clips, [&](const Clip& a) { return !backing_ || a.track == destTrack_; });
    for (auto& p : song.patterns) {
      std::erase_if(p.notes, [&](const Note& note) { return !backing_ || note.track == destTrack_; });
      std::erase_if(p.clips, [&](const Clip& a) { return !backing_ || a.track == destTrack_; });
    }
    auto& p = pattern(c, song);
    p.clips.insert(p.clips.end(), cuts.begin(), cuts.end());
    normalizeSong(song);
    auto plan = compileTimeline(
        song,
        [&](const std::string& name) -> std::optional<std::pair<ParamRef, const ParamInfo*>> {
          if (auto ref = findControl(s, name)) return std::pair{*ref, s.paramInfo(*ref)};
          return std::nullopt;
        },
        [&](const std::string& file) { return file == source_->file ? sample_ : s.clipSample(file); });
    const int at = song.startRow(c.cursor.order, c.cursor.repeat) + firstDest_;
    const int from = at + (anchor_ < 0 ? 0 : lo());
    const int end = at + (anchor_ < 0 ? source_->rows : hi() + 1);
    s.stopPreview();
    s.previewPlan(std::move(plan), {from, loop_ ? LoopMode::Range : LoopMode::Once, from, end, true});
    listenComp_ = comp;
    c.flash = std::string(comp ? "Comp" : "Take " + std::to_string(hover_ + 1)) + " · F8 stops";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}
void PassPanel::apply(Context& c, bool overwrite) {
  if (!grid_ || !problem_.empty()) {
    c.flash = problem_;
    return;
  }
  if (overwrite && state_.overlaps && !state_.editable() && !replace_) {
    replace_ = true;
    c.flash = "Press X again to cut out overlapping audio in this range";
    return;
  }
  replace_ = false;
  try {
    auto actual = readPassSet(c.session.recordingsDir(), source_->file);
    if (actual != *source_) throw std::invalid_argument("Recording metadata changed · reopen in Browse");
    auto song = c.session.song();
    const auto mode = state_.editable() ? CompMode::Update : overwrite ? CompMode::Replace : CompMode::Place;
    installComp(pattern(c, song), *source_, *grid_, picks_, mode);
    c.session.stopSongPreview();
    if (change(c, std::move(song), "Place audio comp")) {
      c.session.commitEdit(c.session.newEditGroup());
      c.cursor.row = firstDest_;
      c.track = destTrack_;
      c.request = Context::Request::ShowTracker;
      c.flash = "Placed editable clips on track " + std::to_string(destTrack_ + 1) + " · D edits · Ctrl+Z undoes";
      source_.reset();
    }
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}
void PassPanel::adjust(Context& c, int dir, bool coarse) {
  auto& s = c.session.recSetup();
  const int rows = pattern(c).rows;
  const int step = dir * (coarse ? c.session.song().rowsPerBeat : 1);
  switch (field_) {
    case 0:
      s.source = static_cast<RecSource>(wrap(static_cast<int>(s.source) + dir, 3));
      break;
    case 1:
      if (s.source != RecSource::Tracks) s.source = RecSource::Tracks;
      c.track = wrap(c.track + dir, c.session.trackCount());
      break;
    case 2:
      s.tap = s.tap == RecTap::Pre ? RecTap::Post : RecTap::Pre;
      break;
    case 3:
      start_ = std::clamp(start_ + step, 0, end_ - 1);
      break;
    case 4:
      end_ = std::clamp(end_ + step, start_ + 1, rows);
      break;
    case 5:
      count_ = std::clamp(count_ + dir, 1, kMaxPasses);
      break;
    case 6:
      lead_ = std::clamp(lead_ + dir, 0, 2);
      break;
    case 7:
      track_ = wrap(track_ + dir, c.session.trackCount());
      break;
  }
}
void PassPanel::exact(Context& c) {
  auto& setup = c.session.recSetup();
  const auto last = pattern(c).rows;
  if (field_ == 1) {
    setup.source = RecSource::Tracks;
    setup.tracks.flip(static_cast<std::size_t>(c.track));
  } else if (field_ == 3)
    promptNumber(
        c, "First row", start_, 0, end_ - 1, [this](Context&, double v) { start_ = static_cast<int>(v); }, true);
  else if (field_ == 4)
    promptNumber(
        c, "End row (exclusive)", end_, start_ + 1, last, [this](Context&, double v) { end_ = static_cast<int>(v); },
        true);
  else if (field_ == 5)
    promptNumber(
        c, "Number of takes", count_, 1, kMaxPasses, [this](Context&, double v) { count_ = static_cast<int>(v); },
        true);
  else
    adjust(c, 1, false);
}
bool PassPanel::audition(Context& c) {
  if (!visible()) return false;
  if (page_ == Page::Comp)
    play(c, false);
  else if (page_ == Page::Setup) {
    int base = c.session.song().startRow(c.cursor.order, c.cursor.repeat);
    if (c.module.transport().playing.load())
      c.session.stop();
    else
      c.session.play({base + start_, LoopMode::Range, base + start_, base + end_});
  }
  return true;
}
bool PassPanel::handle(Context& c, const Event& e) {
  tick(c);
  auto& s = c.session;
  if (!visible()) {
    if (e != key('t') || s.review()) return false;
    if (s.take()) {
      if (!s.take()->passFrames) {
        c.flash = "Finish the current take first";
        return true;
      }
      page_ = Page::Capture;
      waiting_ = true;
    } else if (waiting_ && s.lastPasses()) {
      waiting_ = false;
      open(c, *s.lastPasses(), true);
    } else
      setup(c);
    return true;
  }
  if (page_ == Page::Capture) {
    if (e == Event::Escape) {
      s.cancelTake();
      waiting_ = false;
    } else if (e == key('r')) {
      s.stopTake();
      c.flash = "Stopping at the end of this pass";
    } else
      return false;
    return true;
  }
  if (e != key('X')) replace_ = false;
  if (e == Event::Escape) {
    if (page_ == Page::Comp && anchor_ >= 0)
      anchor_ = -1;
    else if (page_ == Page::Setup)
      leave(c);
    else
      setup(c);
    return true;
  }
  if (e == key('t')) {
    if (page_ == Page::Setup)
      leave(c);
    else
      setup(c);
    return true;
  }
  if (e == key('b')) {
    browse(c);
    return true;
  }
  if (e == Event::Tab || e == Event::TabReverse) {
    if (page_ != Page::Setup)
      setup(c);
    else if (source_)
      open(c, *source_, false);
    else
      browse(c);
    return true;
  }
  if (page_ == Page::Library) {
    const int count = static_cast<int>(files_.size());
    if (count == 0) return false;
    if (e == Event::ArrowUp || e == Event::ArrowDown)
      browsing_ = wrap(browsing_ + (e == Event::ArrowUp ? -1 : 1), count);
    else if (e == Event::PageUp || e == Event::PageDown)
      browsing_ = std::clamp(browsing_ + (e == Event::PageUp ? -10 : 10), 0, count - 1);
    else if (e == Event::Home)
      browsing_ = 0;
    else if (e == Event::End)
      browsing_ = count - 1;
    else if (e == Event::Return)
      open(c, files_[browsing_], false);
    else
      return false;
    return true;
  }
  int digit = -1;
  if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '8')
    digit = e.character()[0] - '1';
  if (page_ == Page::Setup) {
    if (digit >= 0) {
      if (field_ == 1) {
        c.track = digit;
        exact(c);
      } else
        track_ = digit;
    } else if (e == Event::ArrowUp || e == Event::ArrowDown)
      field_ = wrap(field_ + (e == Event::ArrowUp ? -1 : 1), 8);
    else if (const auto n = nudgeOf(e); n.direction)
      adjust(c, n.direction, n.coarse);
    else if (e == Event::Return)
      exact(c);
    else if (e == key('r'))
      record(c);
    else if (e == key('u'))
      isolateCursor(c);
    else if (e == key('0')) {
      start_ = 0;
      end_ = pattern(c).rows;
    } else
      return false;
    return true;
  }
  if (digit >= 0) {
    s.stopSongPreview();
    destTrack_ = c.track = digit;
    refresh(c, false);
  } else if (e == key('j')) {
    int last = pattern(c).rows - source_->rows;
    if (last < 0)
      c.flash = "Select a pattern at least " + std::to_string(source_->rows) + " rows long";
    else
      promptNumber(
          c, "Destination row", std::min(firstDest_, last), 0, last,
          [this](Context& ctx, double v) {
            firstDest_ = static_cast<int>(v);
            ctx.session.stopSongPreview();
            refresh(ctx, false);
          },
          true);
  } else if (e == Event::ArrowUp || e == Event::ArrowDown)
    hover_ = wrap(hover_ + (e == Event::ArrowUp ? -1 : 1), source_->count);
  else if (e == Event::ArrowLeft || e == Event::ArrowRight)
    move(row_ + (e == Event::ArrowLeft ? -1 : 1));
  else if (e == kShiftLeft || e == kShiftRight)
    move(row_ + (e == kShiftLeft ? -1 : 1), true);
  else if (e == Event::Home)
    move(0);
  else if (e == Event::End)
    move(source_->rows - 1);
  else if (e == Event::PageUp || e == Event::PageDown)
    move(row_ + (e == Event::PageUp ? -1 : 1) * s.song().rowsPerBeat);
  else if (e == key('z'))
    anchor_ = anchor_ >= 0 ? -1 : row_;
  else if (e == Event::Return)
    choose(c, hover_ + 1);
  else if (e == Event::Backspace || e == Event::Delete)
    choose(c, 0);
  else if (e == key('a'))
    choose(c, hover_ + 1, true);
  else if (e == key('-') || e == key('+') || e == key('='))
    undo(c, e != key('-'));
  else if (e == key('[') || e == key(']')) {
    auto next = picks_;
    next.fadeMs = std::clamp(next.fadeMs + (e == key('[') ? -1 : 1), 0, 100);
    edit(c, std::move(next));
  } else if (e == key('f'))
    promptNumber(
        c, "Crossfade (ms)", picks_.fadeMs, 0, 100,
        [this](Context& ctx, double v) {
          auto next = picks_;
          next.fadeMs = static_cast<int>(v);
          edit(ctx, std::move(next));
        },
        true);
  else if (e == key('K') || e == key('X'))
    apply(c, e == key('X'));
  else if (e == key('u')) {
    s.stopSongPreview();
    isolateCursor(c);
    refresh(c, false);
  } else if (e == key('c'))
    play(c, true);
  else if (e == key('h')) {
    s.stopSongPreview();
    backing_ = !backing_;
  } else if (e == key('o')) {
    s.stopSongPreview();
    loop_ = !loop_;
  } else if (e == key('d')) {
    if (state_.editable())
      edit(c, state_.prior);
    else
      c.flash = "No earlier comp at this destination";
  } else
    return false;
  return true;
}

Hints PassPanel::hints(Context&) const {
  if (page_ == Page::Capture) return {{"r", "End with pass"}, {"F8", "Keep complete passes"}, {"Esc", "Cancel all"}};
  if (page_ == Page::Library)
    return {{"↑↓", "Recordings"}, {"⏎", "Edit"}, {"PgUp PgDn", "Scroll"}, {"b", "Refresh"}, {"Esc", "Setup"}};
  if (page_ == Page::Setup)
    return {{"r", "Record"},         {"b", "Browse takes"}, {"Spc", "Rehearse"},    {"↑↓", "Option"},
            {"←→", "Value"},         {"⏎", "Set / toggle"}, {"0", "Whole pattern"}, {"1–8", "Track"},
            {"u", "Isolate repeat"}, {"Tab", "Last edit"},  {"Esc", "Recorder"}};
  return {{"↑↓", "Take"},
          {"←→", "Row"},
          {"⏎", "Keep"},
          {"Spc", "Hear take"},
          {"c", "Hear comp"},
          {"z", "Mark range"},
          {"K", "Place"},
          {"X", "Replace range"},
          {"Shift ←→", "Extend"},
          {"PgUp PgDn", "Beat"},
          {"a", "Use all"},
          {"Del", "Gap"},
          {"− +", "Undo / redo pick"},
          {"d", "Recall placed"},
          {"h", "Backing"},
          {"o", "Loop"},
          {"[ ]", "Fade"},
          {"f", "Exact fade"},
          {"1–8", "Track"},
          {"j", "Start row"},
          {"u", "Isolate repeat"},
          {"b", "Browse"},
          {"Tab", "Setup"},
          {"F8", "Stop"},
          {"Esc", "Back"}};
}

Element PassPanel::setupPage(Context& c) {
  const auto& setup = c.session.recSetup();
  const int rows = end_ - start_;
  const double seconds = static_cast<double>(duration(c, start_, end_)) / kSampleRate;
  const bool fits = seconds * count_ <= kMaxPassSeconds;
  const int n = links(c);
  const auto source = sourceName(setup.source);
  const bool selected = setup.source == RecSource::Tracks;
  const std::string after = selected ? tracks(setup.tracks) : "—";
  const std::string fields[] = {"Source", "Inputs", "Tap", "First row", "End row", "Passes", "Rehearse", "Place on"};
  const std::string data[] = {source,
                              after,
                              selected ? (setup.tap == RecTap::Post ? "Post FX" : "Pre FX") : "—",
                              padded(start_, 3),
                              padded(end_, 3) + " · exclusive",
                              std::to_string(count_),
                              lead_ == 0 ? "off" : std::to_string(lead_) + (lead_ == 1 ? " loop" : " loops"),
                              target(c, track_)};
  const bool wide = c.width >= 74;
  const int width = wide ? std::clamp(c.width / 2, 34, 48) : c.width;
  Elements options;
  for (int i = 0; i < 8; ++i) {
    const bool focus = i == field_;
    auto el = paramRow(fields[i], fit(data[i], width - 18), focus, 12);
    options.push_back(c.value(el, [this, i](Context&) { field_ = i; }));
  }
  std::string tips[] = {
      "Choose a recording source. Input opens on record with monitoring off.",
      "Select tracks with 1–8. Left and Right move. Enter toggles the current track.",
      "Pre takes the raw source. Post includes effects and level, ignoring mute and solo.",
      "Recording begins here on each pass. Start follows the tracker cursor when you open setup.",
      "The loop ends before this row. The range must fit in the current pattern.",
      "All complete passes go into one recording. Choose different takes for different rows later.",
      "Play the punch range once or twice before recording begins.",
      "Choose the destination strip for preview and placement. Original recordings stay in the library."};
  auto title = field_ == 1 ? "Sources · T" + std::to_string(c.track + 1) : "Loop recording";
  auto controls = pane(title, vbox(std::move(options)), true);
  const auto window = " " + padded(start_, 3) + "–" + padded(end_ - 1, 3) + " · " + std::to_string(rows) + " rows";
  auto length = decimal(seconds * count_, 2) + " s recorded";
  const int detailWidth = std::max(14, (wide ? c.width - width : c.width) - 6);
  Elements summary{
      text(fit(window, detailWidth)) | color(palette::value) | bold,
      text(" " + decimal(seconds, 2) + " s per pass") | color(palette::dim),
      text(" " + length) | color(fits ? palette::green : palette::record),
      text(" " + decimal(seconds * (count_ + lead_), 2) + " s with lead") | color(palette::dim),
      text(""),
      text(fit(n > 1 ? " Linked · " + std::to_string(n) + " occurrences" : " Independent pattern", detailWidth)) |
          color(n > 1 ? palette::accent : palette::text),
      text(fit(n > 1 ? " u isolates this repetition" : " t returns to regular recording", detailWidth)) |
          color(palette::dim)};
  auto totals = pane("Timing", vbox(std::move(summary)), false);
  auto main = wide ? hbox({controls | size(WIDTH, EQUAL, width), totals | flex}) : controls;
  auto note = std::string(!fits                      ? "Over 180 seconds. Reduce the pass count or shorten the window."
                          : c.session.followsClock() ? "F10 switches to internal time for recording passes."
                                                     : tips[field_]);
  auto top = hbox({c.button(badge("r Record", palette::record), key('r')), text(" "),
                   c.button(badge("b Browse", palette::lilac, false), key('b')), text(" "),
                   c.button(badge("Space Rehearse", palette::value, false), key(' ')), filler(),
                   c.width >= 65 ? text(" 0 full pattern ") | color(palette::dim) : text("")});
  const auto bottom =
      wide ? " Enter sets a value · Tab returns to your last edit · Esc recorder" : window + "   " + length;
  return vbox({studioBar(c, "TAKES"), top, main, paragraph(" " + note) | color(fits ? palette::dim : palette::accent),
               filler(), text(fit(bottom, c.width - 1)) | color(palette::dim)});
}
Element PassPanel::capturePage(Context& c) {
  const auto* take = c.session.take();
  if (!take || !take->passFrames) return text(" Finalizing recorded passes…") | color(palette::value);
  const auto written = take->frames.load(std::memory_order_acquire);
  const auto count = take->passCount.load();
  const auto cycle = static_cast<int>(c.module.transport().loops.load());
  const bool lead = cycle < take->leadCycles && !written;
  const int which = std::min(count - 1, static_cast<int>(written / take->passFrames));
  const int width = std::max(10, c.width - 28);
  const int visible = std::clamp(c.height - 10, 1, std::max(1, count));
  const int top = std::clamp(which - visible / 2, 0, std::max(0, count - visible));
  Elements lanes;
  for (int i = top; i < top + visible; ++i) {
    const auto frames = std::clamp<int64_t>(written - take->passFrames * i, 0, take->passFrames);
    const float fraction = static_cast<float>(frames) / static_cast<float>(take->passFrames);
    auto tint = frames == take->passFrames ? palette::green : frames > 0 ? palette::record : palette::faint;
    const auto word = frames == take->passFrames ? "kept" : frames > 0 ? "live" : "waiting";
    lanes.push_back(hbox({text(" " + padded(i + 1) + " ") | bold | color(tint), valueBar(fraction, width, tint, false),
                          text(" " + std::string(word)) | color(tint)}));
  }
  const std::string pos = lead ? " REHEARSE  " + std::to_string(cycle + 1) + "/" + std::to_string(take->leadCycles)
                               : " ● RECORD  " + std::to_string(std::max(0, which + 1)) + "/" + std::to_string(count);
  return vbox({studioBar(c, "TAKES"),
               text(pos + "   ·   " + sourceName(take->source)) | color(lead ? palette::value : palette::record) | bold,
               pane("Passes", vbox(std::move(lanes)), true), filler(),
               text(" " + decimal(static_cast<double>(written) / kSampleRate, 2) + " s   ·   " +
                    decimal(static_cast<double>(take->passFrames) / kSampleRate, 2) + " s per pass") |
                   color(palette::dim),
               text(fit(" r ends after this pass   F8 keeps complete passes   Esc cancels all", c.width - 1)) |
                   color(palette::accent)});
}
Element PassPanel::libraryPage(Context& c) {
  int n = static_cast<int>(files_.size());
  const int visible = std::min(n, std::max(3, c.height - 10));
  int first = std::clamp(browsing_ - visible / 2, 0, n - visible);
  Elements items;
  const int width = std::max(9, c.width - 43);
  auto col = [](const std::string& v, int w) { return text(fit(v, w - 1)) | size(WIDTH, EQUAL, w); };
  items.push_back(
      hbox({col(" Recording", width), col("Source", 10), col("Rows", 10), col("Takes", 7), text("Length")}) |
      color(palette::dim));
  for (int i = first; i < first + visible; ++i) {
    const auto& set = files_[i];
    auto item = hbox({col(" " + filename(set), width), col(set.pattern, 10),
                      col(padded(set.first, 3) + "–" + padded(set.first + set.rows - 1, 3), 10),
                      col(std::to_string(set.count), 7),
                      text(decimal(static_cast<double>(set.framesPerPass) / kSampleRate, 2) + " s"), filler()});
    if (i == browsing_) item = item | color(palette::bg) | bgcolor(palette::accent);
    items.push_back(c.item(item, [this, i](Context&) { browsing_ = i; }));
  }
  if (!n) items.push_back(text(" No loop recordings yet · Esc returns to setup") | color(palette::dim));
  return vbox({studioBar(c, "TAKES"),
               pane("Recorded passes · " + std::to_string(n), vbox(std::move(items)), true) | flex,
               text(fit(" Open a set at the selected pattern · Enter edits · b refreshes · Esc setup", c.width - 1)) |
                   color(palette::dim)});
}

Element PassPanel::editPage(Context& c) {
  const auto& set = *source_;
  const auto& transport = c.module.transport();
  const bool playing = transport.playing.load() && transport.preview.load();
  const int cursor = playing ? transport.row.load() - firstDest_ : -1;
  const int visible = std::min(set.count, std::max(1, c.height - 14));
  const int top = std::clamp(hover_ - visible / 2, 0, set.count - visible);
  const int label = 8;
  const int available = std::max(8, c.width - label - 5);
  const int cell = std::clamp(available / set.rows, 4, kDetail);
  const int rows = std::min(set.rows, std::max(1, available / cell));
  visibleStart_ = std::clamp(row_ - rows / 2, 0, set.rows - rows);
  const int left = visibleStart_;
  const int right = left + rows;
  auto col = [&](std::string str, int size) { return text(fit(str, size)) | center | ftxui::size(WIDTH, EQUAL, size); };
  Elements lanes;
  auto row = [&](int lane) {
    const bool ruler = lane == -2, assembled = lane == -1;
    const bool current = lane == hover_;
    auto name = ruler       ? " Row"
                : assembled ? " Comp"
                            : (current ? std::string(" › ") : std::string("   ")) + padded(lane + 1);
    auto tint = ruler ? palette::dim : assembled ? palette::value : current ? palette::accent : palette::text;
    auto prefix = text(name) | bold | color(tint) | size(WIDTH, EQUAL, label);
    if (lane >= 0) prefix = c.item(prefix, [this, lane](Context&) { hover_ = lane; }, {}, key(' '));
    Elements cells;
    for (int i = left; i < right; ++i) {
      bool focus = i == row_;
      bool marking = anchor_ >= 0 && i >= lo() && i <= hi();
      const int chosen = picks_.rows[i];
      const auto selected = lane >= 0 && chosen == lane + 1;
      Element point;
      if (ruler) {
        auto labelText = cursor == i ? "▶" : padded(firstDest_ + i, 3);
        point = col(labelText, cell) | color(cursor == i                                            ? palette::green
                                             : focus                                                ? palette::accent
                                             : (firstDest_ + i) % c.session.song().rowsPerBeat == 0 ? palette::text
                                                                                                    : palette::dim);
      } else if (assembled) {
        point = col(chosen ? padded(chosen) : "·", cell) | bold | color(chosen ? palette::bg : palette::dim) |
                bgcolor(chosen ? ink(chosen) : palette::raised);
      } else {
        std::string glyphs;
        for (int x = 0; x < cell; ++x) {
          float peak = 0;
          if (!peaks_.empty()) {
            int offset = (lane * set.rows + i) * kDetail;
            for (int j = x * kDetail / cell; j < (x + 1) * kDetail / cell; ++j)
              peak = std::max(peak, peaks_[offset + j]);
          }
          glyphs += level(peak);
        }
        point = text(glyphs) | size(WIDTH, EQUAL, cell) |
                color(selected  ? ink(chosen)
                      : current ? palette::text
                                : palette::dim);
        if (selected) point = point | bold | bgcolor(palette::raised);
        if (current && (focus || marking))
          point = point | color(palette::bg) | bgcolor(focus ? palette::accent : palette::value);
        else if (focus && !selected)
          point = point | bgcolor(palette::raised);
      }
      cells.push_back(point);
    }
    Hit hit;
    hit.at = [this, cell, left, lane, rows](Context&, int x, int) {
      if (lane >= 0) hover_ = lane;
      row_ = left + std::clamp(x / cell, 0, rows - 1);
      anchor_ = -1;
      replace_ = false;
    };
    hit.stroke = [this, cell, left, rows](Context&, int x, int) {
      move(left + std::clamp(x / cell, 0, rows - 1), true);
    };
    if (lane < 0) hit.open = assembled ? std::optional<Event>(key('c')) : std::nullopt;
    auto line = hbox({prefix, c.hit(hbox(std::move(cells)), std::move(hit)), filler()});
    if (current) line = line | bgcolor(palette::surface);
    lanes.push_back(line);
  };
  row(-2);
  row(-1);
  lanes.push_back(separatorLight() | color(palette::border));
  for (int lane = top; lane < top + visible; ++lane) row(lane);
  auto title = "Take " + padded(hover_ + 1) + "/" + padded(set.count) + " · ";
  title += anchor_ >= 0 ? "Rows " + padded(firstDest_ + lo(), 3) + "–" + padded(firstDest_ + hi(), 3)
                        : "Row " + padded(firstDest_ + row_, 3);
  title += " · Fade " + std::to_string(picks_.fadeMs) + " ms";
  if (set.rows > rows)
    title += " · " + std::to_string(left + 1) + "–" + std::to_string(right) + "/" + std::to_string(set.rows);
  auto head = hbox({text(" " + fit(filename(set), std::max(12, c.width - 38))) | bold | color(palette::text), filler(),
                    text("→ " + fit(target(c, destTrack_), 18) + "  " + padded(firstDest_, 3) + "–" +
                         padded(firstDest_ + set.rows - 1, 3) + " ") |
                        color(palette::value)});
  const auto overlap = state_.overlaps;
  const int uses = links(c);
  const bool taken = overlap && !state_.editable();
  std::string status = state_.editable() ? "K updates this comp"
                       : taken           ? "X replaces " + std::to_string(overlap) + " overlapping clips"
                                         : "K places clips";
  if (uses > 1) status += "  ·  " + std::to_string(uses) + " linked plays, u isolates";
  auto readError = c.session.previewError(c.session.resolveSample(set.file));
  if (!sample_) status = readError.empty() ? "Loading waveform…" : readError;
  if (!problem_.empty()) status = problem_;
  if (replace_) status = "Press X again to replace overlapping audio across this window";
  auto control = [&](char k, std::string text, Color tint, bool active) {
    return c.button(badge(text, tint, active), key(k));
  };
  auto tools = hbox({control(' ', "Space Pass", palette::accent, playing && !listenComp_), text(" "),
                     control('c', "c Comp", palette::value, playing && listenComp_), text(" "),
                     control('o', "o Loop", palette::green, loop_), text(" "),
                     control('h', "h Backing", palette::lilac, backing_), filler(),
                     control(taken ? 'X' : 'K',
                             taken               ? "X Replace"
                             : state_.editable() ? "K Update"
                                                 : "K Place",
                             taken ? palette::record : palette::accent, true)});
  const auto tip = c.width >= 94
                       ? " Drag a range · Enter keeps · a all · Del gap · − + undo/redo · c comp · [ ] fade · j start"
                       : " Enter keeps   z mark   a all   − + undo/redo   [ ] fade   j start";
  return vbox({studioBar(c, "COMP"), head, tools, pane(fit(title, c.width - 6), vbox(std::move(lanes)), true) | flex,
               text(fit(" " + status, c.width - 1)) | bold |
                   color(taken || !problem_.empty() || uses > 1 ? palette::accent : palette::value),
               text(fit(tip, c.width - 1)) | color(palette::dim)});
}

Element PassPanel::render(Context& c) {
  tick(c);
  switch (page_) {
    case Page::Setup:
      return setupPage(c);
    case Page::Capture:
      return capturePage(c);
    case Page::Library:
      return libraryPage(c);
    case Page::Comp:
      return editPage(c);
    case Page::Closed:
      break;
  }
  return text("");
}
}  // namespace ion::ui
