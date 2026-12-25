#include <algorithm>
#include <chrono>
#include <cmath>

#include "studio/check.h"
#include "studio/overdub.h"
#include "ui/groove_panel.h"
#include "ui/kit_panel.h"
#include "ui/note_fields.h"
#include "ui/print_panel.h"
#include "ui/setup_panel.h"
#include "ui/step_grid.h"
#include "ui/step_text_panel.h"
#include "ui/studio.h"
#include "ui/tracker_inspector.h"

namespace ion::ui {
namespace {
using namespace ftxui;
using Clock = std::chrono::steady_clock;

using namespace notes;
std::string displayNote(int n) {
  if (n == -1) return "OFF";
  std::string str = noteName(n);
  if (str.size() == 2) str.insert(1, "-");
  return str;
}

struct Rect {
  int top, bottom, left, right;
  bool contains(int row, int tr) const { return row >= top && row <= bottom && tr >= left && tr <= right; }
  bool contains(const Note& n) const { return contains(n.row, n.track); }
};

class Tracker final : public Screen {
  int field_ = 0, voice_ = 0, step_ = 1;
  bool entry_ = false, add_ = false, armed_ = false, quantize_ = true, quick_ = false;
  uint64_t generation_ = 0;
  std::string project_;
  bool allChannels_ = false;
  ExpressionCapture expression_ = ExpressionCapture::Pattern;
  Overdub recorder_;
  GroovePanel groove_;
  PrintPanel print_;
  KitPanel kits_;
  SetupPanel setups_;
  StepTextPanel text_;
  TrackerInspector inspector_;
  Note defaults_{};
  StepGrid grid_{defaults_, [this](Context& ctx, int pitch, int velocity) { hear(ctx, pitch, velocity); }};
  std::optional<std::pair<int, int>> anchor_;
  std::vector<Note> clipboard_;
  int clipRows_ = 0, clipTracks_ = 0;
  struct Audition {
    int track, pitch;
    Clock::time_point end;
  };
  std::vector<Audition> auditions_;
  // A number being typed into the field, digit by digit, and the cell it's for.
  std::string typed_;
  std::array<int, 4> typedAt_{};
  // Notes played on the computer keyboard while the pattern plays, waiting for their length.
  struct Playing {
    int pitch;
    std::string pattern;
    Note note;
    double start;
  };
  std::vector<Playing> playing_;
  uint32_t run_ = 0;
  uint64_t group_ = 0;
  Rect selection(const Context& c) const {
    const auto [r, t] = anchor_.value_or(std::pair{c.cursor.row, c.track});
    return {std::min(r, c.cursor.row), std::max(r, c.cursor.row), std::min(t, c.track), std::max(t, c.track)};
  }
  void sync(Context& c) {
    c.cursor.sync(c.session);
    if (generation_ != c.session.projectGeneration()) {
      generation_ = c.session.projectGeneration();
      groove_.close(c);
      print_.close(c);
      kits_.close(c);
      setups_.close(c);
      text_.close(c);
      if (grid_.visible() && project_ != c.session.name()) grid_.close(c);
      project_ = c.session.name();
      anchor_.reset();
      recorder_ = {};
      allChannels_ = false;
      expression_ = ExpressionCapture::Pattern;
      quick_ = armed_ = entry_ = false;
      voice_ = 0;
    }
    if (anchor_ && anchor_->first >= pattern(c).rows) anchor_.reset();
  }
  std::vector<int> cell(Context& c) const {
    const auto& notes = pattern(c).notes;
    auto it =
        std::lower_bound(notes.begin(), notes.end(), c.cursor.row, [](const Note& n, int row) { return n.row < row; });
    std::vector<int> out;
    while (it != notes.end() && it->row == c.cursor.row) {
      if (it->track == c.track) out.push_back(static_cast<int>(it - notes.begin()));
      ++it;
    }
    return out;
  }
  void move(Context& c, int rows, int tracks = 0) {
    c.cursor.row = std::clamp(c.cursor.row + rows, 0, pattern(c).rows - 1);
    c.track = std::clamp(c.track + tracks, 0, c.session.trackCount() - 1);
    voice_ = 0;
    if (c.module.transport().playing.load()) c.cursor.follow = false;
  }
  void hear(Context& c, int pitch, int velocity) {
    if (pitch < 0) return;
    pitch += c.session.song().order[c.cursor.order].transpose;
    if (pitch < 0 || pitch > 127) {
      c.flash = "Section transpose would silence this key";
      return;
    }
    if (auto issue = auditionProblem(c, c.track); !issue.empty()) {
      c.flash = issue;
      return;
    }
    std::erase_if(auditions_, [&](const auto& a) { return a.track == c.track && a.pitch == pitch; });
    c.session.trackMidi(c.track, {0x90, static_cast<uint8_t>(pitch), static_cast<uint8_t>(velocity)});
    auditions_.push_back({c.track, pitch, Clock::now() + std::chrono::milliseconds(c.session.config().gateMs)});
  }
  void insert(Context& c, int pitch, bool stack, bool audible = true) {
    Song s = c.session.song();
    auto& notes = pattern(c, s).notes;
    const auto existing = cell(c);
    auto n = defaults_;
    n.row = c.cursor.row;
    n.track = c.track;
    n.note = pitch;
    if (!existing.empty() && !stack && pitch >= 0) {
      auto& dest = notes[existing[voice_ % existing.size()]];
      dest.note = pitch;
      n = dest;
    } else {
      if (pitch < 0) std::erase_if(notes, [&](const Note& old) { return old.track == n.track && old.row == n.row; });
      notes.push_back(n);
    }
    if (!change(c, std::move(s), "Tracker · note")) return;
    if (audible) hear(c, n.note, n.velocity);
    if (!stack) move(c, step_);
    anchor_.reset();
  }
  bool live(Context& c) const {
    const auto& tr = c.module.transport();
    return tr.playing.load() && !tr.preview.load() && c.cursor.follow;
  }
  // Played with the pattern running: the note goes where the song is, not at the cursor.
  void record(Context& c, int pitch) {
    const auto& tr = c.module.transport();
    if (run_ != tr.run.load()) {
      run_ = tr.run.load();
      group_ = c.session.newEditGroup();
      playing_.clear();
    }
    auto song = c.session.song();
    double at = tr.position.load();
    const auto here = locateCue(song, static_cast<int>(at));
    if (quantize_) {
      at = std::round(at);
      // Just ahead of the loop point: the note belongs to the next pass.
      const int start = song.startRow(here.order, here.repeat), rows = song.patterns[song.index(song.order[here.order].pattern)].rows;
      if (tr.mode.load() == LoopMode::Pattern && at >= start + rows) at = start;
      if (at >= song.totalRows()) at = tr.mode.load() == LoopMode::Song ? 0 : song.totalRows() - 1;
    }
    const int row = static_cast<int>(at);
    const auto place = locateCue(song, row);
    auto& p = song.patterns[song.index(song.order[place.order].pattern)];
    auto n = defaults_;
    n.row = place.local;
    n.track = c.track;
    n.note = pitch;
    n.delay = at - row;
    std::erase_if(p.notes, [&](const Note& old) {
      return old.track == n.track && old.row == n.row && (old.note == n.note || (!add_ && old.note < 0));
    });
    p.notes.push_back(n);
    const auto id = p.id;
    commit(c, std::move(song));
    playing_.push_back({pitch, id, n, tr.elapsedRows.load()});
  }
  void commit(Context& c, Song song) {
    std::string error;
    c.session.commitEdit();
    if (!c.session.setSong(std::move(song), "Tracker · play in", error)) c.flash = error;
    c.session.commitEdit(group_);
  }
  void finish(Context& c, int pitch) {
    const auto& tr = c.module.transport();
    for (auto it = playing_.begin(); it != playing_.end();) {
      if (it->pitch != pitch) {
        ++it;
        continue;
      }
      auto song = c.session.song();
      const int index = song.index(it->pattern);
      if (index >= 0 && run_ == tr.run.load()) {
        auto& notes = song.patterns[index].notes;
        // Whatever changed the note meanwhile (undo, an edit) keeps it.
        auto n = std::find(notes.begin(), notes.end(), it->note);
        if (n != notes.end()) {
          n->gate = std::clamp(tr.elapsedRows.load() - it->start, .1, 512.);
          commit(c, std::move(song));
        }
      }
      it = playing_.erase(it);
    }
  }
  void adjust(Context& c, double value, bool relative) {
    const auto ids = cell(c);
    if (!anchor_ && ids.empty()) {
      setField(defaults_, field_, value + (relative ? fieldValue(defaults_, field_) : 0));
      c.flash = "Entry default · " + std::string(fields[field_]) + " " + decimal(fieldValue(defaults_, field_), 3);
      return;
    }
    auto s = c.session.song();
    auto& notes = pattern(c, s).notes;
    auto update = [&](Note& n) {
      if (field_ == 0 && n.note < 0 && relative) return;
      setField(n, field_, value + (relative ? fieldValue(n, field_) : 0));
    };
    if (anchor_) {
      const auto rect = selection(c);
      for (auto& n : notes)
        if (rect.contains(n)) update(n);
    } else
      update(notes[ids[voice_ % ids.size()]]);
    change(c, std::move(s), "Tracker · " + std::string(fields[field_]));
  }
  void copy(Context& c, bool cut) {
    auto rect = selection(c);
    clipboard_.clear();
    clipRows_ = rect.bottom - rect.top + 1;
    clipTracks_ = rect.right - rect.left + 1;
    for (auto n : pattern(c).notes)
      if (rect.contains(n)) {
        n.row -= rect.top;
        n.track -= rect.left;
        clipboard_.push_back(n);
      }
    if (cut) erase(c, true);
    c.flash = std::string(cut ? "Cut " : "Copied ") + std::to_string(clipRows_) + " rows × " +
              std::to_string(clipTracks_) + " tracks · V pastes";
    anchor_.reset();
  }
  void paste(Context& c) {
    if (!clipRows_) {
      c.flash = "Use y to copy first";
      return;
    }
    if (c.cursor.row + clipRows_ > pattern(c).rows || c.track + clipTracks_ > c.session.trackCount()) {
      c.flash = "Paste would cross the edge of the grid";
      return;
    }
    Song s = c.session.song();
    auto& notes = pattern(c, s).notes;
    Rect area{c.cursor.row, c.cursor.row + clipRows_ - 1, c.track, c.track + clipTracks_ - 1};
    std::erase_if(notes, [&](const auto& n) { return area.contains(n); });
    for (auto n : clipboard_) {
      n.row += c.cursor.row;
      n.track += c.track;
      notes.push_back(n);
    }
    if (change(c, std::move(s), "Tracker · paste")) move(c, clipRows_);
    anchor_.reset();
  }
  void erase(Context& c, bool whole) {
    auto s = c.session.song();
    auto& notes = pattern(c, s).notes;
    auto rect = selection(c);
    if (anchor_ || whole)
      std::erase_if(notes, [&](const Note& n) { return rect.contains(n); });
    else {
      auto ids = cell(c);
      if (!ids.empty()) notes.erase(notes.begin() + ids[voice_ % ids.size()]);
    }
    change(c, std::move(s), "Tracker · clear");
    anchor_.reset();
  }
  void shift(Context& c, int dir) {
    Song s = c.session.song();
    auto& p = pattern(c, s);
    if (dir > 0 && std::any_of(p.notes.begin(), p.notes.end(),
                               [&](auto& n) { return n.track == c.track && n.row == p.rows - 1; })) {
      c.flash = "Last row occupied · extend pattern in Arrange";
      return;
    }
    if (dir < 0) std::erase_if(p.notes, [&](const auto& n) { return n.track == c.track && n.row == c.cursor.row; });
    for (auto& n : p.notes)
      if (n.track == c.track && n.row >= c.cursor.row) n.row += dir;
    change(c, std::move(s), dir > 0 ? "Tracker · insert row" : "Tracker · pull row");
  }
  void drain(Context& c, bool finish = false) {
    CaptureTarget target{c.track,        c.cursor.order, c.cursor.row, step_,
                         defaults_.gate, quantize_,      allChannels_, expression_};
    auto warning = recorder_.drain(c.session, c.module, target, finish);
    if (!warning.empty()) c.flash = warning;
    if (target.row != c.cursor.row) move(c, target.row - c.cursor.row);
  }
  void edit(Context& c, bool on) {
    entry_ = on;
    typed_.clear();
    c.flash = on ? "Edit on · notes are written at the cursor, or where the song is while it plays"
                 : "Edit off · keys only play";
  }
  void arm(Context& c, bool on) {
    if (on) {
      recorder_.arm(c.session, c.module);
      c.flash = std::string(allChannels_ ? "All channels" : "Selected channel") +
                (expression_ == ExpressionCapture::Off       ? " · notes only"
                 : expression_ == ExpressionCapture::Pattern ? " · notes + pattern expression"
                                                             : " · notes + song expression") +
                " · F9 ends";
    } else if (armed_) {
      c.flash = "MIDI disarmed";
      drain(c, true);
    }
    if (!on) quick_ = false;
    armed_ = on;
  }

 public:
  bool reviewing() const override {
    return groove_.active() || print_.active() || text_.active() || kits_.active() || setups_.active();
  }
  bool active() const override {
    return armed_ || !auditions_.empty() || print_.busy() || kits_.busy() || setups_.busy();
  }
  void stopAudition(Context& c) override {
    if (print_.active()) print_.stop(c);
    kits_.stop(c);
    setups_.stop(c);
    if (quick_) arm(c, false);
  }
  void locate(Context& c, const Finding& issue) override {
    sync(c);
    if (grid_.visible()) grid_.close(c);
    anchor_.reset();
    field_ = issue.code == "chance_silent" ? 4 : 0;
    voice_ = 0;
    const auto items = cell(c);
    const auto found = std::find(items.begin(), items.end(), issue.at.source);
    if (found != items.end()) voice_ = static_cast<int>(found - items.begin());
  }
  void leave(Context& c) override {
    groove_.close(c);
    print_.close(c);
    kits_.close(c);
    setups_.close(c);
    text_.close(c);
    for (const auto& a : auditions_) c.session.trackMidi(a.track, {0x80, static_cast<uint8_t>(a.pitch), 0});
    auditions_.clear();
    if (armed_) arm(c, false);
    entry_ = false;
  }
  void tick(Context& c) override {
    sync(c);
    print_.tick(c);
    kits_.tick(c);
    setups_.tick(c);
    const auto now = Clock::now();
    std::erase_if(auditions_, [&](const auto& a) {
      if (now < a.end) return false;
      c.session.trackMidi(a.track, {0x80, static_cast<uint8_t>(a.pitch), 0});
      return true;
    });
    if (armed_) drain(c);
    const auto& tr = c.module.transport();
    if (!groove_.active() && !print_.active() && !text_.active() && !kits_.active() && !setups_.active() &&
        c.cursor.follow && tr.playing.load() && !tr.preview.load()) {
      c.cursor.order = tr.order.load();
      c.cursor.repeat = tr.repeat.load();
      c.cursor.row = tr.row.load();
      c.cursor.sync(c.session);
    }
  }
  bool audition(Context& c) override { return studioSpace(c); }
  bool beforeGlobal(Context& c, const Event& e) override {
    sync(c);
    if (setups_.active()) return setups_.handle(c, e);
    if (kits_.active()) return kits_.handle(c, e);
    if (text_.active()) return text_.handle(c, e);
    if (print_.active()) return print_.handle(c, e);
    if (groove_.active()) return groove_.handle(c, e);
    if (e == Event::CtrlW) {
      if (quick_) {
        c.session.stop();
        arm(c, false);
      } else if (c.session.followsClock()) {
        c.flash = "Following MIDI clock · use F9 and send Start, or disable F10 first";
      } else {
        if (!armed_) arm(c, true);
        quick_ = true;
        PlayRequest request{c.cursor.global(c.session) - c.cursor.row, LoopMode::Pattern};
        request.countBars = std::max(1, c.session.config().guide.countBars);
        c.session.play(request);
        c.flash = "Pattern overdub · Ctrl+W or F8 stops and disarms";
      }
      return true;
    }
    return false;
  }
  bool writing() const override { return entry_ && !reviewing(); }
  KeyPlay keyPlay(Context& c) override {
    return {c.session.song().order[c.cursor.order].transpose, entry_ ? defaults_.velocity : -1};
  }
  void key(Context& c, int pitch, bool down) override {
    if (!down) {
      finish(c, pitch);
      return;
    }
    if (!writing() || grid_.visible()) return;
    sync(c);
    if (live(c))
      record(c, pitch);
    else
      insert(c, pitch, add_, false);
  }
  bool typesValue(Context& c, const Event& e) override {
    if (!writing() || !e.is_character() || e.character().size() != 1) return false;
    const char k = e.character()[0];
    if (k == 'a') {
      insert(c, -1, false);
      return true;
    }
    if (field_ == 0 || !((k >= '0' && k <= '9') || (k == '.' && (field_ == 2 || field_ == 3)))) return false;
    const std::array<int, 4> at = {c.cursor.global(c.session), c.track, field_, voice_};
    if (at != typedAt_) typed_.clear();
    typedAt_ = at;
    typed_ += k;
    double value = std::atof(typed_.c_str());
    // Another digit than the field has room for starts a new number.
    if (value > maximum[field_] || typed_.size() > 5) value = std::atof((typed_ = k).c_str());
    if (value >= minimum[field_] && value <= maximum[field_]) adjust(c, value, false);
    return true;
  }
  bool onEvent(Context& c, const Event& e) override {
    sync(c);
    const auto& song = c.session.song();
    auto key = [&](char k) { return e == Event::Character(k); };
    if (setups_.active()) return setups_.handle(c, e);
    if (kits_.active()) return kits_.handle(c, e);
    if (text_.active()) return text_.handle(c, e);
    if (print_.active()) return print_.handle(c, e);
    if (groove_.active()) return groove_.handle(c, e);
    if (grid_.visible() && grid_.event(c, e)) return true;
    if (key('i') && !grid_.visible()) {
      if (armed_)
        c.flash = "End MIDI recording with F9 before setting up tracks";
      else
        setups_.open(c);
      return true;
    }
    if (key('K') && !grid_.visible()) {
      if (armed_)
        c.flash = "End MIDI recording with F9 before auditioning kits";
      else
        kits_.open(c);
      return true;
    }
    if (key('t') && !grid_.visible()) {
      if (armed_) {
        c.flash = "End MIDI recording with F9 before typing steps";
        return true;
      }
      auto r = selection(c);
      const auto ids = cell(c);
      const int pitch = ids.empty() ? -1 : pattern(c).notes[ids[voice_ % ids.size()]].note;
      text_.open(c, r.top, anchor_ ? r.bottom + 1 : pattern(c).rows, pitch);
      return true;
    }
    if (key('P') && !grid_.visible()) {
      if (armed_) {
        c.flash = "End MIDI recording with F9 before printing";
        return true;
      }
      auto r = selection(c);
      const int start = c.cursor.global(c.session) - c.cursor.row;
      print_.open(c, start + (anchor_ ? r.top : 0), start + (anchor_ ? r.bottom + 1 : pattern(c).rows));
      return true;
    }
    if (key('k') && !grid_.visible()) {
      if (armed_) {
        c.flash = "End MIDI recording with F9 before editing timing";
        return true;
      }
      auto r = selection(c);
      if (!anchor_) {
        r.top = 0;
        r.bottom = pattern(c).rows - 1;
      }
      const auto ids = cell(c);
      auto pitch = ids.empty() ? -1 : pattern(c).notes[ids[voice_ % ids.size()]].note;
      groove_.open(c, {r.left, r.right, r.top, r.bottom + 1, {}}, pitch);
      return true;
    }
    if (key('G') || (grid_.visible() && e == Event::Escape)) {
      auto ids = cell(c);
      anchor_.reset();
      entry_ = false;
      if (grid_.visible()) {
        const int attack = grid_.close(c);
        auto found = std::find(ids.begin(), ids.end(), attack);
        voice_ = found == ids.end() ? 0 : static_cast<int>(found - ids.begin());
      } else {
        grid_.open(c, ids.empty() ? -1 : ids[voice_ % ids.size()]);
        c.flash = "Arrows move · Enter toggles a hit · d mouse tool · G tracker";
      }
      return true;
    }
    if (key(';')) {
      inspector_.toggleHolds(c);
    } else if (key('\'')) {
      inspector_.update(c);
      const auto& hold = inspector_.source(c.track, c.cursor.row);
      if (hold.head < 0) {
        c.flash = "No earlier gate here in this pattern";
      } else {
        const auto& source = pattern(c).notes[hold.head];
        c.cursor.row = source.row;
        c.cursor.follow = false;
        const auto attacks = cell(c);
        voice_ = static_cast<int>(std::find(attacks.begin(), attacks.end(), hold.head) - attacks.begin());
        c.flash = "Gate from " + displayNote(source.note) + " at row " + padded(source.row, 3);
      }
    } else if (e == Event::F4) {
      inspector_.toggle(c);
    } else if (e == Event::F3) {
      if (armed_ || c.session.take() || c.session.review() || c.session.followsClock()) {
        c.flash = "Finish recording or disengage MIDI sync before auditioning rows";
      } else {
        const auto area = selection(c);
        const int start = song.startRow(c.cursor.order, c.cursor.repeat);
        PlayRequest request{start + area.top, LoopMode::Range, start + area.top, start + area.bottom + 1};
        request.cycles = 1;
        request.countBars = 0;
        c.session.previewSong(song, request);
        c.flash = "Hear all strips · " + (area.top == area.bottom
                                              ? "row " + padded(area.top, 3)
                                              : "rows " + padded(area.top, 3) + "–" + padded(area.bottom, 3));
      }
    } else if (key('{') || key('}')) {
      inspector_.jump(c, key('{') ? -1 : 1);
      voice_ = 0;
    } else if (e == Event::Escape) {
      // First what's in progress, then Edit on and off.
      if (anchor_)
        anchor_.reset();
      else if (armed_)
        arm(c, false);
      else
        edit(c, !entry_);
    } else if (e == Event::Return) {
      edit(c, !entry_);
    } else if (key('e'))
      c.request = Context::Request::ChooseEngine;
    else if (e == Event::ArrowUp)
      move(c, -1);
    else if (e == Event::ArrowDown)
      move(c, 1);
    else if (e == Event::ArrowLeft)
      move(c, 0, -1);
    else if (e == Event::ArrowRight)
      move(c, 0, 1);
    else if (e == Event::Home)
      move(c, -kMaxRows);
    else if (e == Event::End)
      move(c, kMaxRows);
    else if (e == Event::PageUp)
      move(c, -song.rowsPerBeat * song.beatsPerBar);
    else if (e == Event::PageDown)
      move(c, song.rowsPerBeat * song.beatsPerBar);
    else if (key('<') || key('>')) {
      anchor_.reset();
      c.cursor.moveOrder(c.session, key('<') ? -1 : 1);
    } else if (key('f'))
      c.cursor.follow = !c.cursor.follow;
    else if (key('[') || key(']'))
      c.octaveHere() = std::clamp(c.octaveHere() + (key('[') ? -1 : 1), -2, 8);
    else if (key('h') || key('H'))
      add_ = !add_;
    else if (key('!'))
      insert(c, -1, false);
    else if (key('z')) {
      auto ids = cell(c);
      if (ids.empty()) hear(c, defaults_.note, defaults_.velocity);
      for (int i : ids) {
        const auto& n = pattern(c).notes[i];
        hear(c, n.note, n.velocity);
      }
    } else if (key('a')) {
      auto ids = cell(c);
      voice_ = ids.empty() ? 0 : (voice_ + 1) % static_cast<int>(ids.size());
    } else if (e == Event::Tab || e == Event::TabReverse)
      field_ = (field_ + (e == Event::Tab ? 1 : 5)) % 6;
    else if (key('-') || key('+') || key('=') || e == kShiftUp || e == kShiftDown) {
      const bool coarse = e == kShiftUp || e == kShiftDown;
      const double small[] = {1, 1, 0.1, 0.01, 1, 1}, big[] = {12, 10, 1, 0.1, 10, 4};
      adjust(c, (coarse ? big : small)[field_] * (key('-') || e == kShiftDown ? -1 : 1), true);
    } else if (key('/')) {
      auto ids = cell(c);
      const auto& n = ids.empty() ? defaults_ : pattern(c).notes[ids[voice_ % ids.size()]];
      promptNumber(
          c, fields[field_], fieldValue(n, field_), minimum[field_], maximum[field_],
          [this](Context& ctx, double v) {
            if (field_ == 0 && cell(ctx).empty() && !anchor_)
              insert(ctx, static_cast<int>(v), add_);
            else
              adjust(ctx, v, false);
          },
          field_ != 2 && field_ != 3);
    } else if (key('j'))
      promptNumber(
          c, "Jump to row", c.cursor.row, 0, pattern(c).rows - 1,
          [this](Context& ctx, double v) { move(ctx, static_cast<int>(v) - ctx.cursor.row); }, true);
    else if (key('\\'))
      promptNumber(
          c, "Advance after entry", step_, 0, 64, [this](Context&, double v) { step_ = static_cast<int>(v); }, true);
    else if (e == Event::Insert)
      shift(c, 1);
    else if (e == Event::Backspace)
      shift(c, -1);
    else if (e == Event::Delete)
      erase(c, false);
    else if (key('b')) {
      if (anchor_)
        anchor_.reset();
      else
        anchor_ = {{c.cursor.row, c.track}};
    } else if (key('y'))
      copy(c, false);
    else if (key('x') || e == Event::CtrlX)
      copy(c, true);
    else if (key('V') || e == Event::CtrlV)
      paste(c);
    else if (key('g')) {
      auto area = selection(c);
      const int start = song.startRow(c.cursor.order, c.cursor.repeat);
      c.session.play({start + area.top, LoopMode::Range, start + area.top, start + area.bottom + 1});
    } else if (key('r') || e == Event::F9)
      arm(c, !armed_);
    else if (key('u'))
      isolateCursor(c);
    else if (key('Q')) {
      quantize_ = !quantize_;
      c.flash = quantize_ ? "MIDI · nearest row" : "MIDI · preserve fractional timing";
    } else if (key('J')) {
      if (armed_) drain(c);
      allChannels_ = !allChannels_;
      c.flash = allChannels_ ? "MIDI · record all strips by channel" : "MIDI · record only the selected strip";
    } else if (key('Y')) {
      if (armed_) drain(c);
      expression_ = expression_ == ExpressionCapture::Pattern ? ExpressionCapture::Song
                    : expression_ == ExpressionCapture::Song  ? ExpressionCapture::Off
                                                              : ExpressionCapture::Pattern;
      c.flash = expression_ == ExpressionCapture::Off
                    ? "MIDI · record notes only"
                    : std::string("MIDI · bend, wheel and pressure → ") +
                          (expression_ == ExpressionCapture::Pattern ? "pattern" : "song") + " lanes · U to edit";
    } else if (key('n'))
      prompt(c, "Track name", song.names[c.track], [](Context& ctx, const std::string& name) {
        auto s = ctx.session.song();
        s.names[ctx.track] = name;
        change(ctx, std::move(s), "Track name");
      });
    else
      return false;
    return true;
  }
  Hints guide(Context& c) override {
    if (setups_.active()) return setups_.hints();
    if (kits_.active()) return kits_.hints();
    if (text_.active()) return text_.hints();
    if (print_.active()) return print_.hints();
    if (groove_.active()) return groove_.hints();
    if (entry_) return hints(c);
    if (grid_.visible()) return grid_.guide();
    return {{"⏎", "Write notes with the keyboard"},
            {"i", "Studio setups · load a starting set of instruments on vacant tracks"},
            {"G", "Piano roll or drum step grid for this strip"},
            {"F4", "Show strip inspector · keyboard guide, notes and pattern activity"},
            {"F3", "Hear one row or marked rows once across all tracks"},
            {"{ }", "Previous or next attack, cut or clip start on this strip"},
            {"Spc", "Play from cursor or stop"},
            {"F9", "Arm MIDI step entry or overdub"},
            {"^W", "Count in and overdub the pattern · F8 stops"},
            {"^E", "Metronome and count-in settings"},
            {"Q", "Quantize incoming MIDI"},
            {"k", "Timing and groove · current strip or marked block"},
            {"K", "Hear and load built-in drum kits or one piece"},
            {"t", "Type or read a compact line of steps"},
            {"P", "Print audio to a clip, instrument or file"},
            {"J", "Record selected strip or all MIDI channels"},
            {"Y", "Bend, wheel and pressure · pattern, song or notes only"},
            {"e", "Choose an instrument · Sampler, Drum Sampler or synth"},
            {"z", "Hear the cell"},
            {";", "Show or hide written gates"},
            {"'", "Go to the attack of a held note"},
            {"a", "Cycle voices in a chord"},
            {"H", "Stack notes in a cell"},
            {"!", "Insert a strip release"},
            {"Tab", "Next field · Shift+Tab goes back"},
            {"+ -", "Adjust the field · Shift+Up/Down for large steps"},
            {"/", "Type an exact field value"},
            {"[ ]", "Lower or raise keyboard octave"},
            {"\\", "Set row advance after note entry"},
            {"n", "Rename track"},
            {"u", "Isolate this repetition"},
            {"b", "Mark or clear a rectangular block"},
            {"y", "Copy cell or selected block"},
            {"x", "Cut cell or selected block"},
            {"V", "Paste block"},
            {"Ins", "Insert one row on the strip"},
            {"BS", "Pull up a row"},
            {"Del", "Erase selected notes"},
            {"g", "Loop selected rows"},
            {"f", "Follow playback with the cursor"},
            {"j", "Jump to a row"},
            {"< >", "Previous or next order entry"},
            {"PgUp PgDn", "Move one bar"},
            {"Home End", "First or last row"}};
  }
  Hints hints(Context&) override {
    if (setups_.active()) return setups_.hints();
    if (kits_.active()) return kits_.hints();
    if (text_.active()) return text_.hints();
    if (print_.active()) return print_.hints();
    if (groove_.active()) return groove_.hints();
    if (grid_.visible()) return grid_.hints();
    if (entry_)
      return {{"Esc", "Leave write"}, {"z…/  q…p", "Two octaves"},
              {"[ ]", "Octave"},      {"H", "Stack notes"},
              {"!", "Release"},       {"Tab", "Field"},
              {"+ -", "Adjust"},      {"F9", "MIDI"},
              {"^S", "Save"}};
    return {{"Spc", "Play"},
            {"⏎", "Write"},
            {"G", "Grid"},
            {"F4", "Info"},
            {"F3", "Row"},
            {"k", "Groove"},
            {"P", "Print"},
            {"t", "Steps"},
            {"K", "Kits"},
            {"i", "Setup"},
            {"e", "Instrument"},
            {"A", "Arrange"},
            {"C", "Chords"},
            {"Tab", "Field"},
            {"+ - /", "Adjust / type value"},
            {"a z", "Cycle voice / hear cell"},
            {"[ ] H", "Octave / stack"},
            {"F9 Q", "MIDI arm / quantize"},
            {"J", "One / all MIDI channels"},
            {"u", "Isolate repeat"},
            {"b y x V", "Block / copy / cut / paste"},
            {"g f", "Loop rows / follow"},
            {"Ins BS Del", "Insert / pull / erase"},
            {"< > j", "Order / jump"},
            {"! \\ n", "Release / step / name"},
            {"PgUp PgDn", "Move one bar"},
            {"?", "Guide"}};
  }
  Element render(Context& c) override {
    sync(c);
    if (setups_.active()) return setups_.render(c);
    if (kits_.active()) return kits_.render(c);
    if (text_.active()) return text_.render(c);
    if (print_.active()) return print_.render(c);
    if (groove_.active()) return groove_.render(c);
    if (grid_.visible()) return grid_.render(c, armed_);
    const auto& song = c.session.song();
    const auto& pat = pattern(c);
    const auto& cur = c.cursor;
    const auto& tr = c.module.transport();
    auto ids = cell(c);
    if (ids.empty())
      voice_ = 0;
    else
      voice_ %= static_cast<int>(ids.size());
    const Note& n = ids.empty() ? defaults_ : pat.notes[ids[voice_]];
    auto rect = selection(c);
    Elements tools = {
        c.button(badge(entry_ ? "● EDIT" : "○ EDIT", entry_ ? palette::record : palette::dim, entry_), Event::Return),
        c.button(badge(armed_ ? "● MIDI" : "○ MIDI", armed_ ? palette::record : palette::dim, armed_), Event::F9),
        c.button(badge(allChannels_ ? "J all" : "J one", allChannels_ ? palette::accent : palette::dim, false),
                 Event::Character('J')),
        c.button(badge(quantize_ ? "Q grid" : "Q free", palette::dim, false), Event::Character('Q')),
        c.button(badge(expression_ == ExpressionCapture::Pattern ? "Y Expr·pat"
                       : expression_ == ExpressionCapture::Song  ? "Y Expr·song"
                                                                 : "Y Notes only",
                       expression_ == ExpressionCapture::Off ? palette::dim : palette::lilac, false),
                 Event::Character('Y')),
        c.button(badge(cur.follow ? "Follow" : "Free", cur.follow ? palette::green : palette::dim, false),
                 Event::Character('f')),
        text("  Oct " + std::to_string(c.octaveHere()) + "  Step " + std::to_string(step_)) | color(palette::text),
        c.button(badge(add_ ? "Stack" : "Single", add_ ? palette::lilac : palette::dim, false), Event::Character('H')),
        filler()};
    if (anchor_)
      tools.push_back(text(" Block " + std::to_string(rect.bottom - rect.top + 1) + " × " +
                           std::to_string(rect.right - rect.left + 1) + " ") |
                      color(palette::accent));
    else if (c.width >= 100)
      tools.push_back(text(" ch " + channelText(c.session.track(c.track).channel) + "  " +
                           fit(trackLabel(c, c.track), 14) + " ") |
                      color(palette::dim));
    if (c.width >= 124) {
      tools.push_back(c.button(text(" F7 loop ") | color(palette::value), Event::F7));
      tools.push_back(c.button(text(" F8 stop ") | color(palette::value), Event::F8));
    }
    inspector_.update(c);
    const int side = inspector_.width(c);
    const int width = std::max(12, c.width - 8 - side);
    // All the tracks if they fit, or fewer that can be read.
    const int tracks = c.session.trackCount();
    const int columns = std::clamp(width / (tracks * 9 <= width ? 9 : 11), 1, tracks);
    const int cw = width / columns;
    const int left = std::clamp(c.track - columns / 2, 0, c.session.trackCount() - columns);
    const int count = std::max(1, c.height - 10);
    const int top = std::clamp(cur.row - count / 2, 0, std::max(0, pat.rows - count));
    Elements headers = {text(" Row  ") | color(palette::dim)};
    Elements meters = {text("      ")};
    for (int track = left; track < left + columns; ++track) {
      const auto type = c.session.track(track).engine;
      Color color1 = type == EngineType::None ? palette::dim : engineColor(type);
      const auto scope = static_cast<uint16_t>(track);
      bool mute = c.session.param({scope, kMute}) > 0, solo = c.session.param({scope, kSolo}) > 0;
      const auto tag = std::string(mute ? "M" : solo ? "S" : " ") + std::to_string(track + 1) + " ";
      auto h =
          hbox({text(tag) | bold |
                    color(mute   ? palette::record
                          : solo ? palette::green
                                 : color1),
                text(fit(trackLabel(c, track), cw - static_cast<int>(tag.size()) - 1)) | color(track == c.track ? palette::text : color1), filler()}) |
          size(WIDTH, EQUAL, cw) | bgcolor(track == c.track ? palette::raised : palette::surface);
      headers.push_back(c.action(h, [this, track](Context& ctx) {
        ctx.track = track;
        voice_ = 0;
      }));
      const auto& meter = c.module.status().track[track];
      meters.push_back(
          hbox({text(" "), levelBar(std::max(meter.peakLeft.load(), meter.peakRight.load()), cw - 2), text(" ")}));
    }
    Elements grid = {hbox(headers), hbox(meters)};
    const int occurrence = song.cues.empty() && song.clips.empty() ? 0 : song.startRow(cur.order, cur.repeat);
    std::vector<std::vector<const Clip*>> globalAudio(static_cast<std::size_t>(pat.rows));
    for (const auto& a : song.clips) {
      const int r = static_cast<int>(a.row) - occurrence;
      if (r >= 0 && r < pat.rows) globalAudio[static_cast<std::size_t>(r)].push_back(&a);
    }
    auto it =
        std::lower_bound(pat.notes.begin(), pat.notes.end(), top, [](const Note& a, int row) { return a.row < row; });
    for (int row = top; row < std::min(top + count, pat.rows); ++row) {
      const bool playing = tr.playing.load() && !tr.preview.load() &&
                           tr.pattern.load() == cur.patternIndex(c.session) && tr.row.load() == row;
      const bool beat = row % song.rowsPerBeat == 0;
      const auto cue = std::find_if(song.cues.begin(), song.cues.end(),
                                    [&](const Cue& item) { return item.row == occurrence + row; });
      const bool pinned = cue != song.cues.end();
      const bool bar = row % (song.rowsPerBeat * song.beatsPerBar) == 0;
      const auto bg = playing          ? Color::RGB(30, 58, 50)
                      : row == cur.row ? palette::raised
                      : bar            ? Color::RGB(29, 33, 50)
                      : beat           ? palette::surface
                                       : palette::bg;
      Elements line = {text(std::string(playing          ? "▶"
                                        : row == cur.row ? "›"
                                                         : " ") +
                            padded(row, 3) +
                            (pinned ? (cue->status == "open"   ? "○│"
                                       : cue->status == "done" ? "✓│"
                                                               : "◆│")
                             : bar  ? " ┃"
                                    : " │")) |
                       color(playing          ? palette::green
                             : row == cur.row ? palette::accent
                             : pinned         ? palette::lilac
                             : bar            ? palette::lilac
                             : beat           ? palette::value
                                              : palette::faint)};
      for (int t = left; t < left + columns; ++t) {
        while (it != pat.notes.end() && (it->row < row || (it->row == row && it->track < t))) ++it;
        auto first = it;
        while (it != pat.notes.end() && it->row == row && it->track == t) ++it;
        const int voices = static_cast<int>(it - first);
        const bool selected = row == cur.row && t == c.track;
        const auto type = c.session.track(t).engine;
        const auto ink = type == EngineType::None ? palette::value : engineColor(type);
        const auto paper = selected                           ? (entry_ ? palette::record : palette::accent)
                           : anchor_ && rect.contains(row, t) ? Color::RGB(60, 48, 81)
                                                              : bg;
        const auto& audio = globalAudio[static_cast<std::size_t>(row)];
        const auto at = std::find_if(audio.begin(), audio.end(), [t](const Clip* a) { return a->track == t; });
        const Clip* whole = at == audio.end() ? nullptr : *at;
        const Clip* clip = nullptr;
        for (const auto& a : pat.clips)
          if (a.track == t && row == static_cast<int>(a.row)) {
            clip = &a;
            break;
          }
        Elements bits;
        bits.reserve(6);
        bits.push_back(text(" "));
        if (voices) {
          auto& note = first[selected ? voice_ % voices : 0];
          const auto drum = drumLabel(c, t, note.note);
          const auto pitch = drum.empty() ? displayNote(note.note) : drum;
          bits.push_back(text(pitch) | bold | color(selected ? palette::bg : note.note < 0 ? palette::record : ink));
          const bool fx = cw >= 16 && (note.ratchet > 1 || note.chance < 100 || note.delay > 0);
          const int room = cw - 2 - static_cast<int>(pitch.size()) - (fx ? 2 : 0);
          auto value = voices > 1 ? "+" + std::to_string(voices - 1) : " " + padded(note.velocity, 3);
          std::string gate;
          if (cw >= 13 && note.note >= 0) {
            gate = " " + (note.gate < .05 ? std::string("<.1") : decimal(note.gate, 1));
            if (static_cast<int>(value.size() + gate.size()) > room && voices == 1)
              value = " " + std::to_string(note.velocity);
            if (static_cast<int>(value.size() + gate.size()) > room && note.gate >= 1)
              gate = " " + decimal(note.gate, 0);
            if (static_cast<int>(value.size() + gate.size()) > room) gate.clear();
          }
          if (static_cast<int>(value.size()) > room && voices == 1)
            value = (note.velocity >= 100 ? "" : " ") + std::to_string(note.velocity);
          bits.push_back(text(value) | color(selected ? palette::bg : voices > 1 ? palette::lilac : palette::dim));
          if (!gate.empty()) bits.push_back(text(gate) | color(selected ? palette::bg : palette::green));
          if (fx)
            bits.push_back(text(note.ratchet > 1 ? " ×" : " ~") | color(selected ? palette::bg : palette::accent));
        } else if (const auto& held = inspector_.hold(t, row); !whole && !clip && held.voices) {
          bits.push_back(text(held.mark()) | color(selected ? palette::bg : beat ? palette::dim : palette::faint));
        } else
          bits.push_back(text(whole || clip ? fit("▥ " + audioLabel(whole ? whole->file : clip->file), cw - 2)
                              : beat ? "···  ··"
                                     : " ·   · ") |
                         color(selected ? palette::bg
                               : whole  ? palette::green
                               : clip   ? palette::chip
                               : beat   ? palette::dim
                                        : palette::border));
        bits.push_back(filler());
        auto body = hbox(bits) | size(WIDTH, EQUAL, cw - 1) | bgcolor(paper);
        line.push_back(c.item(hbox({body, text(t == left + columns - 1 ? " " : "│") | color(palette::borderSubtle)}),
                              [this, row, t](Context& ctx) {
                                ctx.cursor.row = row;
                                ctx.track = t;
                                voice_ = 0;
                                ctx.cursor.follow = false;
                              }));
      }
      grid.push_back(hbox(line) | bgcolor(bg));
    }
    grid.push_back(filler());
    int uses = 0;
    for (const auto& o : song.order)
      if (o.pattern == pat.id) uses += o.repeat;
    std::string gridTitle = "Pattern " + fit(pat.id, 12) + " · " + std::to_string(pat.rows) + " rows";
    if (uses > 1) gridTitle += " · " + std::to_string(uses) + " uses" + (entry_ ? "" : " · u isolate");
    auto table = pane(gridTitle, vbox(grid), entry_ ? palette::record : palette::border) | flex;
    Elements main = {table};
    if (side)
      main.push_back(inspector_.render(c, ids, voice_, entry_, anchor_.has_value(), [this](int i) { voice_ = i; }));
    Elements detail;
    if (c.width >= 96)
      detail.push_back(text(ids.empty()
                                ? " Defaults "
                                : " Voice " + std::to_string(voice_ + 1) + "/" + std::to_string(ids.size()) + " ") |
                       color(palette::dim));
    for (int i = 0; i < 6; ++i) {
      const auto label = std::string(fields[i]) + " " + (i != 0 ? decimal(fieldValue(n, i), 3)
                                                          : displayNote(n.note) + (drumLabel(c, c.track, n.note).empty() ? "" : " " + drumLabel(c, c.track, n.note)));
      detail.push_back(c.item(
          badge(label, field_ == i ? palette::accent : palette::value, field_ == i),
          [this, i](Context&) { field_ = i; }, {}, Event::Character('/')));
    }
    detail.push_back(filler());
    if (const auto& held = inspector_.hold(c.track, cur.row); !entry_ && ids.empty() && held.head >= 0 && c.width >= 92)
      detail.push_back(c.button(badge("' From " + padded(pat.notes[held.head].row, 3), palette::lilac, false),
                                Event::Character('\'')));
    else if (!entry_ && c.session.track(c.track).engine == EngineType::None && c.width >= 74 && !inspector_.fresh(c))
      detail.push_back(c.button(badge("e Instrument", palette::accent), Event::Character('e')));
    const bool newSong = !armed_ && !entry_ && !anchor_ && !side && !tr.playing.load() && inspector_.fresh(c);
    auto toolbar = newSong ? inspector_.startBar(c) : hbox(tools);
    return vbox({studioBar(c, "TRACKER"), toolbar, hbox(main) | flex, hbox(detail) | bgcolor(palette::surface)});
  }
};
}  // namespace
std::unique_ptr<Screen> makeTrackerScreen() {
  return std::make_unique<Tracker>();
}
}  // namespace ion::ui
