#include "ui/scene_panel.h"

#include <algorithm>
#include <numeric>

#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
constexpr const char* names[] = {"Build", "Contrast", "Peel back", "Single", "Custom"};
int passes(const ScenePlan& plan) {
  return std::accumulate(plan.items.begin(), plan.items.end(), 0,
                         [](int total, const Scene& item) { return total + item.repeat; });
}
}  // namespace

void ScenePanel::open(Context& c) {
  if (c.session.take() || c.session.review()) {
    c.flash = "Finish recording before building scenes";
    return;
  }
  c.cursor.sync(c.session);
  pattern_ = c.cursor.patternIndex(c.session);
  const auto& s = c.session.song();
  info_ = inventory(s).at(pattern_).tracks;
  used_.reset();
  for (int t = 0; t < c.session.trackCount(); ++t) used_[t] = info_[t].used();
  if (used_.none()) {
    c.flash = "Add notes, audio or track automation to this pattern first";
    return;
  }
  source_ = c.session.songVersion();
  edit_ = {};
  edit_.plan.order = c.cursor.order;
  edit_.plan.occurrence = pass_ = c.cursor.repeat;
  edit_.plan.ripple = c.cursor.moveAutomation;
  strip_ = c.track;
  if (!used_[strip_]) {
    strip_ = 0;
    while (!used_[strip_]) ++strip_;
  }
  preset(used_.count() > 1 ? 0 : 3);
  c.flash = "Try 1–8 to change layers · Space loops the row · o hears all";
}
void ScenePanel::stop(Context& c) {
  if (preview_ != -2) c.session.stopSongPreview();
  preview_ = -2;
}
void ScenePanel::close(Context& c) {
  stop(c);
  review_.reset();
  source_.reset();
  error_.clear();
  past_.clear();
  future_.clear();
}
void ScenePanel::preset(int index) {
  edit_.preset = index;
  edit_.row = 0;
  auto& items = edit_.plan.items;
  items.clear();
  std::vector<int> tracks;
  for (int i = 0; i < kMaxTracks; ++i) {
    int t = (i + strip_) % kMaxTracks;
    if (used_[t]) tracks.push_back(t);
  }
  auto add = [&](const char* label, PatternTracks keep) { items.push_back({label, keep, 1, {}}); };
  PatternTracks one, last;
  one.set(tracks.front());
  last.set(tracks.back());
  if (index == 0) {
    add("Open", one);
    if (tracks.size() > 2) add("Lift", used_ & ~last);
    add("Full", used_);
    add("Close", last);
  } else if (index == 1) {
    add("Full", used_);
    add("Break", used_ & ~one);
    add("Return", used_);
  } else if (index == 2) {
    auto keep = used_;
    for (auto t : tracks) {
      add("Layer", keep);
      keep.reset(t);
    }
  } else
    add("Scene", used_);
}
void ScenePanel::remember(Context& c) {
  stop(c);
  review_.reset();
  error_.clear();
  past_.push_back(edit_);
  if (past_.size() > 128) past_.pop_front();
  future_.clear();
  edit_.preset = 4;
}
void ScenePanel::toggle(Context& c, int row, int strip) {
  if (!visible() || row < 0 || row >= static_cast<int>(edit_.plan.items.size()) || strip < 0 || strip >= c.session.trackCount())
    return;
  if (review_) {
    select(c, row);
    return;
  }
  edit_.row = row;
  strip_ = strip;
  if (!used_[strip]) {
    c.flash = "Track " + std::to_string(strip + 1) + " has no material in the source pattern";
    return;
  }
  const int running = preview_;
  remember(c);
  edit_.plan.items[row].tracks.flip(strip);
  if (running != -2) play(c, running == -1, true);
}
void ScenePanel::select(Context& c, int row) {
  const int index = std::clamp(row, 0, static_cast<int>(edit_.plan.items.size()) - 1);
  if (index == edit_.row) return;
  edit_.row = index;
  if (preview_ >= 0) play(c, false, true);
}
void ScenePanel::play(Context& c, bool whole, bool restart) {
  int index = whole ? -1 : edit_.row;
  if (!restart && preview_ == index) {
    stop(c);
    return;
  }
  stop(c);
  if (c.session.take() || c.session.review() || c.session.followsClock()) {
    c.flash = "Finish recording or disengage MIDI sync before auditioning";
    return;
  }
  if (source_ != c.session.songVersion()) {
    c.flash = "Pattern changed · reopen Scenes";
    return;
  }
  try {
    std::optional<PlacedPattern> trial;
    if (!review_) trial.emplace(buildScenes(*source_, edit_.plan));
    const auto& result = review_ ? *review_ : *trial;
    const int start = result.index + (whole ? 0 : edit_.row);
    const int count = whole ? static_cast<int>(edit_.plan.items.size()) : 1;
    const int first = result.song.startRow(start), end = result.song.startRow(start + count);
    PlayRequest request{first, LoopMode::Range, first, end};
    request.countBars = 0;
    c.session.previewSong(result.song, request);
    preview_ = index;
    error_.clear();
    c.flash = whole ? "Looping all scenes · F8 stops" : "Looping one scene · ↑ ↓ switches · Space stops";
  } catch (const std::exception& e) {
    error_ = e.what();
  }
}
void ScenePanel::confirm(Context& c) {
  if (c.session.take() || c.session.review() || c.session.followsClock()) {
    c.flash = "Finish recording or disengage MIDI sync before committing scenes";
    return;
  }
  if (source_ != c.session.songVersion()) {
    c.flash = "Song changed · reopen Scenes";
    close(c);
    return;
  }
  if (!review_) {
    try {
      review_.emplace(buildScenes(*source_, edit_.plan));
      error_.clear();
      c.flash = "Review pattern IDs · Enter writes once · Esc edits";
    } catch (const std::exception& e) {
      error_ = e.what();
    }
    return;
  }
  stop(c);
  const auto at = review_->song.startRow(review_->index + edit_.row);
  const auto total = edit_.plan.items.size();
  auto next = std::move(review_->song);
  review_.reset();
  if (!change(c, std::move(next), "Build scenes")) return;
  c.cursor.seek(c.session, at);
  c.cursor.follow = false;
  c.flash = "Built " + std::to_string(total) + (total == 1 ? " section" : " sections") + " · Ctrl+Z undoes all";
  close(c);
}

bool ScenePanel::event(Context& c, const Event& e) {
  auto key = [&](char ch) { return e == Event::Character(ch); };
  if (key('?') || key('p')) return false;
  if (source_ != c.session.songVersion()) {
    close(c);
    c.flash = "Song changed · reopen Scenes";
    return true;
  }
  auto& plan = edit_.plan;
  auto& items = plan.items;
  auto& index = edit_.row;
  const int size = static_cast<int>(items.size());
  if (e == Event::Escape) {
    if (review_) {
      review_.reset();
      c.flash = "Back to editing scenes";
    } else
      close(c);
  } else if (e == Event::Return)
    confirm(c);
  else if (key(' ') || e == Event::F7 || key('o') || e == Event::F6)
    play(c, key('o') || e == Event::F6);
  else if (e == Event::ArrowDown || e == Event::ArrowUp)
    select(c, index + (e == Event::ArrowUp ? -1 : 1));
  else if (e == Event::Home || e == Event::End)
    select(c, e == Event::Home ? 0 : size - 1);
  else if (e == Event::ArrowRight || e == Event::ArrowLeft)
    strip_ = (strip_ + c.session.trackCount() + (e == Event::ArrowRight ? 1 : -1)) % c.session.trackCount();
  else if (review_)
    c.flash = "Enter writes all sections · Esc returns to editing";
  else if (e == Event::CtrlZ || e == Event::CtrlY) {
    const bool undo = e == Event::CtrlZ;
    auto& src = undo ? past_ : future_;
    auto& dest = undo ? future_ : past_;
    if (!src.empty()) {
      stop(c);
      dest.push_back(std::move(edit_));
      edit_ = std::move(src.back());
      src.pop_back();
      error_.clear();
      c.flash = undo ? "Scene edit undone" : "Scene edit restored";
    } else
      c.flash = "No more scene edits in that direction";
  } else if (trackKey(c, e, strip_))
    toggle(c, index, *trackKey(c, e, strip_));
  else if (key('.'))
    toggle(c, index, strip_);
  else if (key('0') || key('*')) {
    remember(c);
    items[index].tracks = key('*') ? used_ : PatternTracks{};
  } else if (key('f')) {
    int next = (edit_.preset + 1) % 4;
    if (edit_.preset == 4) next = 0;
    remember(c);
    preset(next);
    c.flash = "Layout begins on the focused track · Ctrl+Z returns to your edit";
  } else if (key('d') || key('n')) {
    if (size == kMaxScenes) {
      c.flash = "32 scenes in one edit · apply these before adding more";
      return true;
    }
    remember(c);
    auto item = key('d') ? items[index] : Scene{"Scene", used_, 1, {}};
    items.insert(items.begin() + index + 1, std::move(item));
    ++index;
  } else if (e == Event::Delete || key('x')) {
    if (size == 1) {
      c.flash = "Keep at least one scene";
      return true;
    }
    remember(c);
    items.erase(items.begin() + index);
    index = std::min(index, size - 2);
  } else if (e == kShiftUp || e == kShiftDown) {
    const int next = index + (e == kShiftUp ? -1 : 1);
    if (next >= 0 && next < size) {
      remember(c);
      std::swap(items[index], items[next]);
      index = next;
    }
  } else if (key('+') || key('=') || key('-')) {
    int repeat = std::clamp(items[index].repeat + (key('-') ? -1 : 1), 1, 64);
    if (items[index].repeat != repeat) {
      remember(c);
      items[index].repeat = repeat;
    }
  } else if (key('b') || key('j') || key('k')) {
    remember(c);
    if (key('b')) {
      plan.after = !plan.after;
      plan.occurrence = plan.after ? 0 : pass_;
    } else if (key('j'))
      plan.link = !plan.link;
    else
      plan.ripple = !plan.ripple;
  } else if (key('a')) {
    prompt(c, "Scene label", items[index].label, [this](Context& ctx, const std::string& value) {
      if (!visible() || source_ != ctx.session.songVersion()) return;
      if (value.size() > 96) {
        ctx.flash = "Use a shorter label · maximum 96 UTF-8 bytes";
        return;
      }
      remember(ctx);
      edit_.plan.items[edit_.row].label = value;
    });
  } else
    c.flash = "Finish scenes with Enter or Esc · ? shows all controls";
  return true;
}

Hints ScenePanel::hints() const {
  if (review_) return {{"⏎", "Write sections"}, {"Esc", "Edit"}, {"Spc", "Scene"}, {"o", "Hear all"}, {"↑↓", "Choose"}};
  return {{"1–8", "Layers"},
          {"Spc", "Scene"},
          {"o", "Hear all"},
          {"⏎", "Review"},
          {"f", "Layout"},
          {"d", "Copy"},
          {"n", "Full"},
          {"x", "Remove"},
          {"a", "Label"},
          {"+ −", "Repeats"},
          {"↑↓", "Scene"},
          {"←→", "Track"},
          {".", "Toggle track"},
          {"0", "None"},
          {"*", "All layers"},
          {"Shift ↑↓", "Move"},
          {"b", "Expand / insert"},
          {"j", "Link identical patterns"},
          {"k", "Move cues and automation"},
          {"^Z", "Undo scene edit"},
          {"^Y", "Redo scene edit"},
          {"Esc", "Cancel"},
          {"?", "Guide"}};
}

Element ScenePanel::render(Context& c) {
  const auto& plan = edit_.plan;
  const auto& items = plan.items;
  const auto& p = source_->patterns.at(pattern_);
  const int count = static_cast<int>(items.size()), duration = passes(plan) * p.rows;
  const int at = plan.after ? source_->startRow(plan.order + 1) : source_->startRow(plan.order, pass_);
  const int width = c.width - 4;
  const int strips = std::clamp((width - 42) / 3, 1, c.session.trackCount());
  const int cell = std::clamp((width - 42) / strips, 3, 10);
  const int label = std::clamp(width - 28 - cell * strips, 8, 38);
  left_ = std::clamp(std::clamp(left_, strip_ - strips + 1, strip_), 0, c.session.trackCount() - strips);
  auto field = [](const std::string& s, int w, Color ink) {
    return text(fit(s, w)) | size(WIDTH, EQUAL, w) | color(ink);
  };
  auto button = [&](const std::string& name, char key, Color ink = palette::dim) {
    auto el = text(" " + name + " ") | color(ink) | bgcolor(palette::raised);
    return review_ ? el : c.button(std::move(el), Event::Character(key));
  };
  auto format = std::string("f ") + names[edit_.preset];
  auto dest = plan.after ? "b After section" : "b Expand pass " + std::to_string(pass_ + 1);
  auto options = hbox({button(format, 'f', palette::lilac), filler(), button(dest, 'b', palette::value), filler(),
                       button(plan.link ? "j Linked" : "j Independent", 'j', palette::text), filler(),
                       button(plan.ripple ? "k Move cues + lanes" : "k Fixed cues + lanes", 'k', palette::text)});
  Elements heading = {field("  #  ", 5, palette::dim), field("Label", label, palette::dim),
                      field("×", 5, palette::dim)};
  for (int i = left_; i < left_ + strips; ++i) {
    auto name = std::to_string(i + 1);
    if (cell > 5) name += " " + fit(trackLabel(c, i), cell - 4);
    auto title = field(" " + name, cell, strip_ == i ? palette::accent : palette::dim);
    heading.push_back(c.item(std::move(title), [this, i](Context&) { strip_ = i; }, {}, std::nullopt));
  }
  heading.push_back(field("Start", 8, palette::dim));
  heading.push_back(field(review_ ? "Pattern" : "Rows", 8, palette::dim));
  Elements rows = {hbox(std::move(heading)), separator()};
  const int visible = std::min(count, std::max(1, c.height - 16));
  const int first = std::clamp(edit_.row - visible / 2, 0, count - visible);
  const int playing = preview_ != -2 && c.module.transport().playing.load() && c.module.transport().preview.load()
                          ? c.module.transport().global.load()
                          : -1;
  int begin = at;
  // The lower map represents time. Give repeated sections proportionally
  // more width and use the same boundaries for the strip and density rows.
  std::vector<int> tracks;
  int focus = 0;
  for (int t = 0; t < c.session.trackCount(); ++t) {
    if (t == strip_) focus = static_cast<int>(tracks.size());
    if (used_[t]) tracks.push_back(t);
  }
  const int bands = std::min(static_cast<int>(tracks.size()), std::max(0, c.height - 15 - visible));
  int low = std::clamp(focus - bands / 2, 0, static_cast<int>(tracks.size()) - bands);
  const int nameWidth = bands ? std::clamp(width / 5, 12, 24) : 0;
  const int w = std::max(1, width - nameWidth - 1);
  std::vector<Elements> map(bands);
  Elements ribbon;
  if (bands) ribbon.push_back(field("  Layers", nameWidth, palette::dim));
  for (int y = 0; y < bands; ++y) {
    int t = tracks[low + y];
    auto title = field(" " + std::to_string(t + 1) + " " + fit(trackLabel(c, t), nameWidth - 4), nameWidth,
                       strip_ == t ? palette::accent : palette::text);
    map[y].push_back(c.item(title, [this, t](Context&) { strip_ = t; }, {}, std::nullopt));
  }
  auto column = [&](int row) { return static_cast<int>(static_cast<int64_t>(row - at) * w / duration); };
  const int playhead = playing < at || playing >= at + duration ? -1 : column(playing);
  for (int i = 0; i < count; ++i) {
    const auto& scene = items[i];
    const int length = scene.repeat * p.rows;
    int left = column(begin), right = column(begin + length);
    const bool sel = i == edit_.row, running = playing >= begin && playing < begin + length;
    if (right > left) {
      int scale = static_cast<int>((scene.tracks & used_).count() * 8 / used_.count());
      static const char* bars[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
      std::string block;
      for (int col = left; col < right; ++col) block += col + 1 < right || right - left == 1 ? bars[scale] : " ";
      auto ink = running ? palette::green : sel ? palette::accent : i % 2 ? palette::lilac : palette::value;
      ribbon.push_back(c.item(text(block) | color(ink), [this, i](Context& ctx) { select(ctx, i); }, {}, std::nullopt));
      for (int y = 0; y < bands; ++y) {
        const int t = tracks[low + y];
        bool on = scene.tracks[t];
        std::string pattern;
        for (int col = left; col < right; ++col) {
          bool gap = col + 1 == right && right - left > 1;
          pattern += col == playhead ? "┃" : gap ? " " : on ? "━" : "·";
        }
        auto shade = on    ? running ? palette::green
                             : sel   ? palette::accent
                             : i % 2 ? palette::lilac
                                     : palette::value
                     : sel ? palette::faint
                           : palette::border;
        auto segment = text(pattern) | color(shade);
        if (sel) segment = segment | bgcolor(palette::surface);
        map[y].push_back(c.item(segment, [this, i, t](Context& ctx) { toggle(ctx, i, t); }, {}, std::nullopt));
      }
    }
    if (i >= first && i < first + visible) {
      Color ink = sel ? palette::accent : palette::text;
      Elements cells = {field((running ? "▶"
                               : sel   ? "›"
                                       : " ") +
                                  padded(i + 1),
                              5, running ? palette::green : ink),
                        field(scene.label, label, ink), field("×" + padded(scene.repeat), 5, palette::lilac)};
      for (int t = left_; t < left_ + strips; ++t) {
        bool on = scene.tracks[t] && used_[t];
        const auto mark = !used_[t] ? " ·" : on ? " ◆" : " ○";
        auto tile = field(mark, cell,
                          on         ? (sel ? palette::green : palette::value)
                          : used_[t] ? palette::dim
                                     : palette::border);
        if (sel && t == strip_) tile = tile | bgcolor(palette::raised);
        cells.push_back(tile);
      }
      cells.push_back(field(std::to_string(begin), 8, palette::text));
      cells.push_back(field(review_ ? review_->song.order[review_->index + i].pattern : std::to_string(length), 8,
                            review_ ? palette::green : palette::dim));
      auto row = hbox(std::move(cells));
      if (sel) row = row | bgcolor(palette::surface) | bold;
      Hit hit;
      hit.open.reset();
      hit.at = [this, i, label, cell, strips](Context& ctx, int x, int) {
        int offset = x - (10 + label);
        if (offset < 0 || offset >= strips * cell)
          select(ctx, i);
        else
          toggle(ctx, i, left_ + offset / cell);
      };
      rows.push_back(c.hit(row, std::move(hit)));
    }
    begin += length;
  }
  rows.push_back(filler());
  if (bands) rows.push_back(separator());
  for (auto& track : map) rows.push_back(hbox(std::move(track)));
  rows.push_back(hbox(std::move(ribbon)));
  const auto& details = info_[strip_];
  auto amount = [](int n, const std::string& noun) { return std::to_string(n) + " " + noun + (n == 1 ? "" : "s"); };
  const std::string strip = " Track " + std::to_string(strip_ + 1) + " · " + fit(trackLabel(c, strip_), 18) + "   " +
                            amount(details.notes, "note") + "   " + amount(details.clips, "clip") + "   " +
                            amount(details.lanes, "lane") + (details.cuts ? "   " + amount(details.cuts, "cut") : "");
  std::string source = " From " + fit(p.id, 12) + "  ·  " + std::to_string(p.rows) + " rows    →    " +
                       amount(count, "section") + "    " + amount(duration, "row");
  std::string notice = " Pattern layers only · song clips stay at their absolute rows";
  if (review_) {
    auto moved = review_->automation.message();
    notice = " +" + std::to_string(review_->song.patterns.size() - source_->patterns.size()) + " patterns · " +
             std::to_string(review_->song.totalRows()) + " song rows";
    if (!moved.empty()) notice += " · " + moved;
    if (!source_->clips.empty()) notice = " Song clips stay at absolute rows ·" + notice;
  }
  const bool rest = (items[edit_.row].tracks & used_).none();
  if (rest && !review_) notice = " Empty scene · earlier releases and song clips can still sound";
  std::string controls = review_ ? " Enter writes all sections in one edit · Esc returns to layers"
                                 : " d copy   x remove   a label   + − repeats   Shift ↑ ↓ move   ? more";
  if (!error_.empty()) notice = " " + error_;
  return vbox(
      {studioBar(c, review_ ? "REVIEW" : "SCENES"), field(source, width, palette::value) | bold, options,
       pane(review_ ? "Review sections" : "Build sections · 1–8 toggle tracks", vbox(std::move(rows)), true) | flex,
       field(strip, width, palette::text),
       field(notice, width,
             !error_.empty()   ? palette::record
             : review_ || rest ? palette::accent
                               : palette::dim),
       field(controls, width, review_ ? palette::green : palette::dim)});
}
}  // namespace ion::ui
