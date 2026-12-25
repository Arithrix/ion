#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <optional>

#include "library/sample_index.h"
#include "studio/check.h"
#include "studio/clip_edit.h"
#include "ui/clip_waveform.h"
#include "ui/sample_view.h"
#include "ui/stretch_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;

enum Field { Strip, Start, Length, Mode, Beats, Offset, Span, Gain, Pitch, Reverse, FadeIn, FadeOut, InCurve, OutCurve };
struct FieldSpec {
  const char* name;
  double min, max, step, coarse;
};
constexpr FieldSpec fields[] = {
    {"Track", 1, kMaxTracks, 1, 1},           {"Start row", 0, 511.999, 1, 4},  {"Rows", .001, 512, 1, 4},
    {"Playback", 0, 3, 1, 1},        {"Beats", .25, 4096, 1, 4},        {"Offset s", 0, 86400, .001, .1}, {"Source s", 0, 86400, .001, .1},
    {"Gain dB", -96, 24, .5, 3},     {"Pitch st", -36, 36, 1, 12},     {"Reverse", 0, 1, 1, 1},
    {"Fade in ms", 0, 60000, 1, 20}, {"Fade out ms", 0, 60000, 1, 20}, {"In curve", 0, 2, 1, 1},
    {"Out curve", 0, 2, 1, 1}};
constexpr int fieldCount = static_cast<int>(std::size(fields));
constexpr const char* modes[] = {"Once", "Loop", "Fit · varispeed", "Loop · in time"};
double valueOf(const Clip& clip, int field) {
  const double values[] = {double(clip.track + 1),
                           clip.row,
                           clip.length,
                           double(clip.mode),
                           clip.beats,
                           clip.offset,
                           clip.span,
                           clip.gain,
                           clip.pitch,
                           clip.reverse ? 1. : 0.,
                           clip.fadeIn,
                           clip.fadeOut,
                           double(clip.inCurve),
                           double(clip.outCurve)};
  return values[field];
}
std::string describe(const Clip& a, int field) {
  if (field == InCurve || field == OutCurve) return fadeName(field == InCurve ? a.inCurve : a.outCurve);
  if (field == Reverse) return a.reverse ? "Yes" : "No";
  if (field == Mode) return modes[static_cast<int>(a.mode)];
  if (field == Pitch && a.mode == ClipMode::Fit) return "Auto";
  if (field == Span && a.span == 0) return "To end";
  if (field == Beats && a.mode != ClipMode::Stretch) return "—";
  auto val = decimal(valueOf(a, field), 4);
  if ((field == FadeIn && a.carryIn > 0) || (field == FadeOut && a.carryOut > 0)) val += " · linked";
  return val;
}
class Clips final : public Screen {
  bool browser_ = false;
  bool scrollList_ = false;
  int slot_ = 0, field_ = 0;
  int order_ = -1;
  uint64_t generation_ = 0;
  std::string pattern_;
  ClipWaveform wave_;
  StretchPanel stretch_;
  std::optional<Clip> copied_;

  struct View {
    const std::vector<Clip>& clips;
    int rows;
    std::string id;
  };
  static View lane(Context& c) {
    const auto& p = pattern(c);
    if (c.cursor.songClips) {
      const auto& s = c.session.song();
      return {s.clips, s.totalRows(), ""};
    }
    return {p.clips, p.rows, p.id};
  }
  static ClipLane editing(Context& c, Song& s) { return c.cursor.songClips ? ClipLane(s) : ClipLane(pattern(c, s)); }
  static int position(Context& c) { return c.cursor.songClips ? c.cursor.global(c.session) : c.cursor.row; }
  static void move(Context& c, int row) {
    if (c.cursor.songClips)
      c.cursor.seek(c.session, row);
    else
      c.cursor.row = row;
  }
  static FieldSpec specification(Context& c, int field) {
    auto spec = fields[field];
    if (field == Strip) spec.max = c.session.trackCount();
    if (field == Start) spec.max = lane(c).rows - .001;
    if (field == Length && c.cursor.songClips) spec.max = kMaxSongRows;
    return spec;
  }
  const Clip& clip(Context& c) const { return lane(c).clips[slot_]; }

  void sync(Context& c) {
    if (generation_ != c.session.projectGeneration()) {
      generation_ = c.session.projectGeneration();
      order_ = -1;
      copied_.reset();
      wave_.release();
    }
    const auto p = lane(c);
    const int count = static_cast<int>(p.clips.size());
    const int current = c.cursor.songClips ? -2 : c.cursor.order;
    const bool entering = pattern_ != p.id || order_ != current;
    if (entering) {
      pattern_ = p.id;
      order_ = current;
      const auto at = position(c);
      slot_ = 0;
      browser_ = !count;
      for (int i = 0; i < count; ++i) {
        const auto& a = p.clips[i];
        if (a.track != c.track) continue;
        if (static_cast<int>(a.row) == at) {
          slot_ = i;
          break;
        }
        const auto& picked = p.clips[slot_];
        if (picked.track != c.track || (a.row <= at && a.row + a.length > at) ||
            (!(picked.row <= at && picked.row + picked.length > at) &&
             std::abs(a.row - at) < std::abs(picked.row - at)))
          slot_ = i;
      }
    }
    slot_ = std::clamp(slot_, 0, std::max(0, count - 1));
    if (!count) {
      browser_ = true;
      wave_.release();
    } else if (!browser_) {
      wave_.load(c, p.clips[slot_]);
      if (entering) wave_.focus(position(c));
    }
  }

  void select(Context& c, int index, bool start = true) {
    const auto& clips = lane(c).clips;
    c.session.stopPreview();
    c.session.stopSongPreview();
    if (c.samples) c.samples->typing = false;
    browser_ = clips.empty();
    if (browser_) {
      slot_ = 0;
      wave_.release();
      return;
    }
    slot_ = std::clamp(index, 0, static_cast<int>(clips.size()) - 1);
    const auto& a = clips[slot_];
    if (start) move(c, static_cast<int>(a.row));
    c.track = a.track;
    wave_.load(c, a);
    wave_.focus(start ? a.row : static_cast<double>(position(c)));
  }

  void set(Context& c, int field, double input) {
    auto s = c.session.song();
    auto p = editing(c, s);
    if (slot_ >= static_cast<int>(p.clips.size())) return;
    auto& a = p.clips[slot_];
    double v = std::clamp(input, fields[field].min, specification(c, field).max);
    switch (field) {
      case Strip:
        a.track = static_cast<int>(v) - 1;
        break;
      case Start:
        a.row = std::min(v, p.rows - .001);
        break;
      case Length:
        a.length = v;
        break;
      case Mode:
        a.mode = static_cast<ClipMode>(static_cast<int>(v));
        if (a.mode == ClipMode::Stretch && a.beats <= 0) {
          // As many beats as its name or the index says, or as fits this song best.
          const auto about = sampleAbout(c.session.paths(), c.session.resolveSample(a.file));
          const auto sample = c.session.clipSample(a.file);
          const double seconds = a.span > 0 ? a.span : (sample ? sample->seconds() : about.info.seconds) - a.offset;
          const auto loop = loopLength(seconds, about.bpm);
          a.beats = loop ? loop->beats : std::clamp(4 * std::exp2(std::round(std::log2(std::max(seconds, .01) * s.bpm / 240))), 1., 4096.);
          if (loop && loop->seconds > 0 && a.span <= 0) a.span = loop->seconds;
          c.flash = "Follows the tempo · lasts " + decimal(a.beats, 2) + " beats" + (loop ? "" : ", a guess · Beats changes it");
        }
        break;
      case Beats:
        if (a.mode != ClipMode::Stretch) {
          c.flash = "Beats is for Loop · in time · f changes the playback";
          return;
        }
        a.beats = v;
        break;
      case Offset:
        a.offset = v;
        break;
      case Span:
        a.span = v;
        break;
      case Gain:
        a.gain = static_cast<float>(v);
        break;
      case Pitch:
        if (a.mode == ClipMode::Fit) {
          c.flash = "Fit changes speed to match length · f switches to Once";
          return;
        }
        a.pitch = static_cast<float>(v);
        break;
      case Reverse:
        a.reverse = v > .5;
        break;
      case InCurve:
        a.inCurve = static_cast<FadeCurve>(static_cast<int>(v));
        a.carryIn = 0;
        break;
      case OutCurve:
        a.outCurve = static_cast<FadeCurve>(static_cast<int>(v));
        a.carryOut = 0;
        break;
      case FadeIn:
        a.fadeIn = static_cast<float>(v);
        a.carryIn = 0;
        break;
      case FadeOut:
        a.fadeOut = static_cast<float>(v);
        a.carryOut = 0;
        break;
    }
    const int track = a.track, row = static_cast<int>(a.row);
    c.session.stopSongPreview();
    if (change(c, std::move(s), "Clip · " + std::string(fields[field].name))) {
      c.track = track;
      if (field == Start) move(c, row);
      sync(c);
    }
  }

  void append(Context& c, Clip next, const std::string& label) {
    auto s = c.session.song();
    auto p = editing(c, s);
    const int index = static_cast<int>(p.clips.size());
    p.clips.push_back(std::move(next));
    if (change(c, std::move(s), label)) {
      select(c, index);
      c.flash = "Placed on track " + std::to_string(c.track + 1) + " · a hears this clip · Space plays the song";
    }
  }
  void place(Context& c, const std::string& path) {
    if (!path.empty())
      append(c, {path, c.track, double(position(c)), double(lane(c).rows - position(c))}, "Place audio clip");
  }
  void edit(Context& c, char action) {
    auto s = c.session.song();
    auto p = editing(c, s);
    const auto& a = p.clips[slot_];
    auto [from, end] = wave_.range();
    const auto pos = wave_.cursor();
    std::string label;
    int index = slot_;
    try {
      if (action == 'y' || action == 'X') {
        copied_ = wave_.marked() ? clipWindow(a, from, end) : a;
        if (action == 'y') {
          c.flash = "Copied " + decimal(copied_->length, 4) + " rows · V pastes at the cursor";
          return;
        }
      }
      if (action == 'x' || action == 'X') {
        if (wave_.marked())
          eraseClipRange(p, index, from, end);
        else
          removeClip(p, index);
        label = action == 'X' ? "Cut clip" : "Delete clip";
      } else if (action == 'd') {
        duplicateClip(p, index, a.row + a.length, a.track);
        index = static_cast<int>(p.clips.size()) - 1;
        label = "Repeat clip";
      } else if (action == 'c') {
        splitClip(p, index, pos);
        ++index;
        label = "Split clip";
      } else if (action == 't') {
        if (!wave_.marked()) {
          c.flash = "z marks one edge · j / k move · t keeps the selection";
          return;
        }
        trimClip(p, index, from, end);
        label = "Trim clip";
      } else if (action == 'u') {
        if (a.trimIn == 0 && a.trimOut == 0) {
          c.flash = "No hidden material";
          return;
        }
        revealClip(p, index);
        label = "Reveal clip";
      }
      if (!label.empty() && change(c, std::move(s), label)) {
        select(c, index);
        c.flash = label + " · Ctrl+Z undoes";
      }
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  }
  BrowserTarget target() {
    BrowserTarget t;
    t.loadHint = "⏎ places clip";
    t.focus = [this](Context&) { browser_ = true; };
    t.load = [this](Context& ctx, const SampleBrowse::Entry& e) {
      if (e.kind == SampleBrowse::Entry::Kind::Audio)
        place(ctx, e.path.string());
      else
        ctx.flash = "Choose a WAV, FLAC or AIFF file";
    };
    return t;
  }
  bool type(Context& c, const Event& e) {
    auto& b = *c.samples;
    if (e == Event::Return) {
      b.typing = false;
      return true;
    }
    if (e == Event::Escape) {
      b.typing = false;
      b.setFilter({});
      return true;
    }
    if (e == Event::Backspace) {
      auto f = b.filter;
      eraseGlyph(f);
      b.setFilter(f);
      return true;
    }
    if (e.is_character()) {
      b.setFilter(b.filter + e.character());
      return true;
    }
    b.typing = false;
    return false;
  }
  Element list(Context& c, int width, int height) {
    const auto p = lane(c);
    const int count = static_cast<int>(p.clips.size());
    const int visible = std::max(1, height - 4);
    const auto first = std::clamp(slot_ - visible / 2, 0, std::max(0, count - visible));
    Elements items;
    if (!count) {
      items.push_back(filler());
      items.push_back(text("  Add a recording or sample") | bold | color(palette::value));
      items.push_back(text("  Enter places the selected file"));
      items.push_back(text("  n types a path · Tab completes it") | color(palette::dim));
    } else {
      for (int i = first; i < std::min(first + visible, count); ++i) {
        const auto& clip = p.clips[i];
        auto base = std::filesystem::path(clip.file).filename().string();
        const auto label = fit(base, std::max(6, width - 24));
        auto position = decimal(clip.row, 2) + "+" + decimal(clip.length, 2);
        const bool current = i == slot_;
        auto lead = std::string(current ? "›" : " ") + padded(i + 1) + " ";
        auto row = hbox({text(lead) | color(palette::accent),
                         text("T" + std::to_string(clip.track + 1) + "  ") | color(palette::lilac),
                         text(label) | color(current ? palette::value : palette::text), filler(),
                         text(position + " ") | color(palette::dim)}) |
                   bgcolor(current ? palette::raised : palette::bg);
        items.push_back(c.item(
            row, [this, i](Context& ctx) { select(ctx, i); }, [this](Context&) { scrollList_ = true; },
            Event::Character('a')));
      }
    }
    items.push_back(filler());
    if (count && height >= 7) {
      const auto& clip = p.clips[slot_];
      auto hidden = clip.trimIn > 0 || clip.trimOut > 0;
      const auto source = c.session.clipSample(clip.file);
      const auto meta = source ? secondsText(source->seconds()) + " · " + std::to_string(source->channels) + " ch · " +
                                     rateText(source->sourceRate)
                               : "";
      items.push_back(text(" " + meta) | color(palette::dim));
      auto message = clip.row + clip.length > p.rows
                         ? std::string(c.cursor.songClips ? "Cropped at song end" : "Cropped at pattern end")
                     : hidden
                         ? "Hidden  " + decimal(clip.trimIn, 3) + " / " + decimal(clip.trimOut, 3) + " r  ·  u reveal"
                         : "[ previous  ·  ] next";
      items.push_back(text(" " + fit(message, width - 3)) |
                      color(hidden || clip.row + clip.length > p.rows ? palette::accent : palette::dim));
    }
    return pane(std::string(c.cursor.songClips ? "Song clips · " : "Clips · ") + std::to_string(count) +
                    (c.cursor.songClips ? "" : "   " + p.id),
                vbox(items), false);
  }

  Element controls(Context& c, int height) {
    const auto& a = clip(c);
    const int visible = std::max(1, height - 2);
    const int first = std::clamp(field_ - visible / 2, 0, std::max(0, fieldCount - visible));
    Elements settings;
    for (int i = first; i < std::min(fieldCount, first + visible); ++i) {
      auto row = paramRow(fields[i].name, describe(a, i), field_ == i, 13);
      settings.push_back(c.value(row, [this, i](Context&) { field_ = i; }));
    }
    settings.push_back(filler());
    return pane(
        "Clip " + std::to_string(slot_ + 1) + " · " + std::to_string(field_ + 1) + "/" + std::to_string(fieldCount),
        vbox(settings), true);
  }

 public:
  bool active() const override { return stretch_.busy(); }
  void locate(Context& c, const Finding& issue) override {
    c.cursor.songClips = issue.at.songClip;
    sync(c);
    field_ = issue.code == "empty_window" ? Offset : Strip;
    if (issue.at.clip >= 0) select(c, issue.at.clip);
  }
  bool reviewing() const override { return stretch_.active(); }
  bool beforeGlobal(Context& c, const Event& e) override { return stretch_.active() && stretch_.handle(c, e); }
  void tick(Context& c) override {
    if (stretch_.active()) {
      stretch_.tick(c);
      if (!stretch_.active()) select(c, slot_);
    }
  }
  bool capturesText(Context& c) override { return browser_ && c.samples && c.samples->typing; }
  bool audition(Context& c) override {
    c.session.stopPreview();
    return studioSpace(c);
  }
  void leave(Context& c) override {
    c.session.stopPreview();
    c.session.stopSongPreview();
    if (c.samples) c.samples->typing = false;
    wave_.release();
    order_ = -1;
  }
  bool onEvent(Context& c, const Event& e) override {
    sync(c);
    auto key = [&](char k) { return e == Event::Character(k); };
    if (capturesText(c) && type(c, e)) return true;
    if (scrollList_) {
      scrollList_ = false;
      select(c, slot_ + (e == Event::ArrowUp ? -1 : 1));
      return true;
    }
    if (key('G')) {
      c.session.stopPreview();
      c.session.stopSongPreview();
      c.cursor.songClips = !c.cursor.songClips;
      wave_.release();
      sync(c);
      c.flash = c.cursor.songClips ? "Song clips · play once across section boundaries"
                                   : "Pattern clips · repeat with every use of this pattern";
    } else if (key('n'))
      prompt(
          c, "Audio file · absolute or project-relative", "",
          [this](Context& ctx, const std::string& path) { place(ctx, path); }, true);
    else if (key('<') || key('>')) {
      c.session.stopSongPreview();
      c.cursor.moveOrder(c.session, key('<') ? -1 : 1);
      order_ = -1;
      sync(c);
    } else if (e == Event::Tab || e == Event::TabReverse) {
      if (browser_)
        select(c, slot_, false);
      else {
        c.session.stopSongPreview();
        browser_ = true;
      }
    } else if (key('V')) {
      if (!copied_)
        c.flash = "y copies a clip or selection first";
      else {
        auto pasted = *copied_;
        pasted.row = browser_ ? static_cast<double>(position(c)) : wave_.cursor();
        pasted.track = c.track;
        append(c, std::move(pasted), "Paste clip");
      }
    } else if (key('/') && !browser_) {
      c.session.stopSongPreview();
      browser_ = true;
      c.samples->typing = true;
    } else if (browser_)
      return sampleBrowserEvent(c, e, target());
    else if (key('h'))
      stretch_.open(c, slot_);
    else if (key('[') || key(']'))
      select(c, slot_ + (key('[') ? -1 : 1));
    else if (e == Event::ArrowUp || e == Event::ArrowDown)
      field_ = std::clamp(field_ + (e == Event::ArrowUp ? -1 : 1), 0, fieldCount - 1);
    else if (key('j') || key('k') || key('J') || key('K'))
      wave_.move(c, (key('j') || key('J')) ? -1 : 1, key('J') || key('K'));
    else if (e == Event::Home)
      wave_.at(c, clip(c).row);
    else if (e == Event::End)
      wave_.at(c, clip(c).row + clip(c).length);
    else if (key(' '))
      return audition(c);
    else if (key('Q'))
      wave_.snap();
    else if (key('+') || key('-') || key('0'))
      wave_.zoom(key('+') ? 1 : key('-') ? -1 : 0);
    else if (key('a') || key('o'))
      wave_.hear(c, key('o'));
    else if (key('z') || (e == Event::Escape && wave_.marked()))
      wave_.mark();
    else if (key('g')) {
      const auto& a = clip(c);
      promptNumber(c, "Clip cursor · row", wave_.cursor(), a.row, std::min<double>(lane(c).rows, a.row + a.length),
                   [this](Context& ctx, double row) { wave_.at(ctx, row); });
    } else if (key('r'))
      set(c, Reverse, !clip(c).reverse);
    else if (key('f'))
      set(c, Mode, (static_cast<int>(clip(c).mode) + 1) % 4);
    else if (e == Event::CtrlX)
      edit(c, 'X');
    else if (e == Event::Delete)
      edit(c, 'x');
    else if (key('x') || key('y') || key('d') || key('c') || key('t') || key('u'))
      edit(c, e.character()[0]);
    else {
      const auto& a = clip(c);
      const auto spec = specification(c, field_);
      if (auto delta = nudgeOf(e); delta.direction)
        set(c, field_,
            field_ == Reverse ? !a.reverse
                              : valueOf(a, field_) + delta.direction * (delta.coarse ? spec.coarse : spec.step));
      else if (e == Event::Return) {
        if (field_ == Reverse)
          set(c, Reverse, !a.reverse);
        else if (field_ == Mode || field_ == InCurve || field_ == OutCurve)
          set(c, field_, (static_cast<int>(valueOf(a, field_)) + 1) % (field_ == Mode ? 4 : 3));
        else
          promptNumber(
              c, spec.name, valueOf(a, field_), spec.min, spec.max,
              [this, field = field_](Context& ctx, double v) { set(ctx, field, v); }, field_ == Strip);
      } else
        return false;
    }
    return true;
  }
  Hints hints(Context& c) override {
    if (stretch_.active()) return stretch_.hints();
    const auto scope = c.cursor.songClips ? "Pattern" : "Song clips";
    if (browser_)
      return {{"G", scope},   {"Tab", "Edit clip"}, {"n", "File"},   {"⏎", "Place"}, {"/", "Filter browser"},
              {"V", "Paste"}, {"< >", "Order"},     {"Spc", "Play"}, {"?", "Guide"}};
    return {{"G", scope},   {"Tab", "Browser"}, {"a", "Hear"},   {"o", "Loop"}, {"z", "Mark"},     {"h", "Stretch"},
            {"c", "Split"}, {"t", "Trim"},      {"j k", "Move"}, {"Q", "Snap"}, {"f", "Playback"}, {"r", "Reverse"},
            {"x", "Erase"}, {"V", "Paste"},     {"u", "Reveal"}, {"?", "Guide"}};
  }
  Hints guide(Context& c) override {
    if (stretch_.active()) return stretch_.hints();
    auto h = hints(c);
    if (!browser_)
      h.insert(h.end(), {{"n", "Place by file path"},
                         {"/", "Filter browser"},
                         {"↑↓ ←→", "Select / adjust field"},
                         {"⏎", "Type exact value or toggle"},
                         {"g", "Set cursor to row"},
                         {"J K", "Move by a beat"},
                         {"[ ]", "Select a clip"},
                         {"Home End", "Move to start or end"},
                         {"+ -", "Zoom at cursor"},
                         {"0", "Fit entire clip"},
                         {"y", "Copy clip or range"},
                         {"^X", "Cut clip or range"},
                         {"d", "Repeat clip"},
                         {"< >", "Change section"},
                         {"Spc", "Play arrangement"}});
    return h;
  }
  Element render(Context& c) override {
    sync(c);
    if (stretch_.active()) return stretch_.render(c);
    const auto height = std::max(8, c.height - 5);
    const int width = std::max(20, c.width / 2);
    if (browser_) {
      auto left = sampleBrowserPane(c, width, height, true, target()) | size(WIDTH, EQUAL, width);
      return vbox({studioBar(c, c.cursor.songClips ? "SONG AUDIO" : "AUDIO CLIPS"),
                   hbox({left, list(c, c.width - width, height) | flex}) | flex,
                   text(" Place on strip " + std::to_string(c.track + 1) + " · row " + padded(position(c), 3) +
                        "  /  S moves the tracker cursor") |
                       color(palette::value)});
    }
    const int waveHeight = std::clamp(height - 13, 5, 16);
    const int tableHeight = std::max(3, height - waveHeight);
    const int listWidth = std::max(20, c.width - std::clamp(c.width / 2, 30, 49));
    auto left = list(c, listWidth, tableHeight) | size(WIDTH, EQUAL, listWidth);
    auto status = wave_.marked() ? " t keep range   x erase range   y copy   V paste   z clear mark"
                                 : " j k move   g exact row   + − zoom   Q snap   f mode   r reverse   h stretch";
    return vbox({studioBar(c, c.cursor.songClips ? "SONG AUDIO" : "AUDIO CLIPS"), wave_.pane(c, waveHeight),
                 hbox({left, controls(c, tableHeight) | flex}) | flex, text(status) | color(palette::value)});
  }
};
}  // namespace
std::unique_ptr<Screen> makeClipsScreen() {
  return std::make_unique<Clips>();
}
}  // namespace ion::ui
