#include "ui/chord_read_panel.h"

#include <algorithm>
#include <cmath>

#include "studio/polyphony.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;

void ChordReadPanel::open(Context& c) {
  *this = {};
  song_ = c.session.songVersion();
  order_ = c.cursor.order;
  repeat_ = c.cursor.repeat;
  source_.track = c.track;
  source_.pattern = song_->order[order_].pattern;
  source_.transpose = song_->order[order_].transpose;
  source_.from = c.cursor.row;
  source_.end = pattern(c).rows;
  refresh(c);
}
void ChordReadPanel::close(Context& c) {
  c.session.stopSongPreview();
  *this = {};
}

int ChordReadPanel::first() const {
  return mark_ < 0 ? 0 : std::min(mark_, focus_);
}
int ChordReadPanel::count() const {
  return mark_ < 0 ? static_cast<int>(reading_.stacks.size()) : std::abs(mark_ - focus_) + 1;
}
void ChordReadPanel::move(int index) {
  focus_ = std::clamp(index, 0, std::max(0, static_cast<int>(reading_.stacks.size()) - 1));
  confirm_ = false;
}
void ChordReadPanel::refresh(Context& c) {
  c.session.stopSongPreview();
  confirm_ = false;
  mark_ = -1;
  error_.clear();
  try {
    reading_ = readChords(*song_, source_);
    move(focus_);
  } catch (const std::exception& ex) {
    error_ = ex.what();
    reading_ = {};
    focus_ = 0;
  }
}

void ChordReadPanel::preview(Context& c, bool original, bool single, bool loop) {
  if (c.session.followsClock()) {
    c.flash = "F10 leaves external clock before auditioning";
    return;
  }
  if (reading_.stacks.empty()) {
    c.flash = error_;
    return;
  }
  if (c.session.songVersion() != song_) {
    c.flash = "Source changed · Esc and Z to read it again";
    return;
  }
  if (auto issue = auditionProblem(c, source_.track); !issue.empty()) {
    c.flash = issue;
    return;
  }
  try {
    const int start = single ? focus_ : first();
    const int size = single ? 1 : count();
    const auto& last = reading_.stacks[start + size - 1];
    const auto row = reading_.stacks[start].row;
    const auto base = song_->startRow(order_, repeat_);
    const auto at = base + row;
    const auto end = base + last.row + last.slot.rows;
    if (original) {
      c.session.previewPlan(c.session.timeline(*song_), {at, LoopMode::Once, at, end});
      previewRow_ = base;
      hearing_ = "Source";
    } else {
      auto temp = Song::scratch();
      temp.bpm = song_->bpm;
      temp.rowsPerBeat = song_->rowsPerBeat;
      temp.beatsPerBar = song_->beatsPerBar;
      temp.swing = song_->swing;
      temp.order[0].bpm = song_->order[order_].bpm;
      temp.harmony = song_->harmony;
      temp.harmony.draft = reading_.slots(start, size);
      auto preview = previewDraft(temp, 0, source_.track);
      previewRow_ = backing_ ? base : -row;
      c.session.previewSong(preview, {backing_ ? at : 0, loop ? LoopMode::Song : LoopMode::Once},
                            backing_ ? source_.track : -1);
      hearing_ = single ? "Chord" : loop ? "Loop" : "Draft";
    }
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}

bool ChordReadPanel::keep(Context& c, ChordDestination dest, const std::string& name) {
  if (c.session.songVersion() != song_) {
    c.flash = "Source changed · Esc and Z to read it again";
    return false;
  }
  try {
    c.session.stopSongPreview();
    auto s = *song_;
    newSlot_ = dest == ChordDestination::Append ? static_cast<int>(s.harmony.draft.size()) : 0;
    keepReading(s.harmony, reading_, dest, first(), count(), name);
    const bool same = s.harmony == song_->harmony;
    if (!same && !change(c, std::move(s), "Chords · read tracker")) return false;
    song_ = c.session.songVersion();
    if (dest == ChordDestination::Idea) {
      c.flash = "Saved " + name + " · V in Chords compares drafts";
      return true;
    }
    c.track = source_.track;
    c.cursor.order = order_;
    c.cursor.repeat = repeat_;
    c.cursor.row = reading_.stacks[first()].row;
    c.flash = std::to_string(count()) + " slots in draft · tracker unchanged";
    return true;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
    return false;
  }
}

ChordReadPanel::Result ChordReadPanel::handle(Context& c, const Event& e) {
  auto key = [&](char k) { return e == Event::Character(k); };
  if (key('?') || key('p') || e == Event::F8 || e == Event::F10 || e == Event::CtrlS) return Result::Pass;
  if (e == Event::Escape) {
    if (confirm_)
      confirm_ = false;
    else if (mark_ >= 0)
      mark_ = -1;
    else
      return Result::Cancel;
    return Result::Handled;
  }
  if (e != Event::Return) confirm_ = false;
  if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::PageUp || e == Event::PageDown)
    move(focus_ + (e == Event::ArrowUp ? -1 : e == Event::ArrowDown ? 1 : e == Event::PageUp ? -8 : 8));
  else if (e == Event::Home || e == Event::End)
    move(e == Event::Home ? 0 : kMaxDraftSlots);
  else if (e == Event::ArrowLeft || e == Event::ArrowRight) {
    source_.window = std::clamp(source_.window + (e == Event::ArrowLeft ? -1 : 1), 1, 64);
    refresh(c);
  } else if (key('[') || key(']')) {
    source_.track = (source_.track + (key('[') ? c.session.trackCount() - 1 : 1)) % c.session.trackCount();
    refresh(c);
  } else if (key('-') || key('+') || key('=')) {
    source_.minimum = std::clamp(source_.minimum + (key('-') ? -1 : 1), 1, 12);
    refresh(c);
  } else if (key('f') || key('t') || key('0')) {
    if (key('f')) source_.fold = !source_.fold;
    if (key('t')) source_.trim = !source_.trim;
    if (key('0')) {
      source_.from = 0;
      source_.end = song_->patterns[song_->index(source_.pattern)].rows;
    }
    refresh(c);
  } else if (key('j') || key('k')) {
    const bool from = key('j');
    promptNumber(
        c, from ? "First tracker row" : "End row · exclusive", from ? source_.from : source_.end,
        from ? 0 : source_.from + 1, from ? source_.end - 1 : song_->patterns[song_->index(source_.pattern)].rows,
        [this, from](Context& ctx, double v) {
          (from ? source_.from : source_.end) = static_cast<int>(v);
          refresh(ctx);
        },
        true);
  } else if (key('b')) {
    c.session.stopSongPreview();
    backing_ = !backing_;
    c.flash = backing_ ? "Hear slots against the current arrangement" : "Hear slots in isolation";
  } else if (e == Event::Tab || e == Event::TabReverse)
    replace_ = !replace_;
  else if (!count())
    c.flash = error_;
  else if (e == Event::F4) {
    int needed = 0;
    for (int i = first(); i < first() + count(); ++i)
      needed = std::max(needed, static_cast<int>(reading_.stacks[i].voice.pitches.size()));
    if (fitVoices(c.session, source_.track, needed))
      c.flash = "Adjusted polyphony to fit this selection";
    else {
      c.flash = polyphony(c.session, source_.track).warning(needed);
      if (c.flash.empty()) c.flash = "Enough voices for this selection";
    }
  } else if (key('z')) {
    mark_ = mark_ < 0 ? focus_ : -1;
  } else if (key('a') || key(' ') || key('o') || key('s')) {
    preview(c, key('a'), key('s'), key('o'));
  } else if (key('n')) {
    prompt(c, "Save selection as a separate chord draft", "",
           [this](Context& ctx, const std::string& name) { keep(ctx, ChordDestination::Idea, name); });
  } else if (e == Event::Return) {
    if (!confirm_ && ((replace_ && !song_->harmony.draft.empty()) || !reading_.exact(first(), count()))) {
      confirm_ = true;
      return Result::Handled;
    }
    confirm_ = false;
    if (keep(c, replace_ ? ChordDestination::Replace : ChordDestination::Append, {})) return Result::Accept;
  } else
    c.flash = "Enter keeps these slots · n saves a separate idea · Esc closes";
  return Result::Handled;
}

Hints ChordReadPanel::hints() const {
  return {{"Spc", "Draft"},
          {"a", "Source"},
          {"s", "Chord"},
          {"o", "Loop"},
          {"z", "Mark"},
          {"Tab", "Append / replace"},
          {"⏎", "Keep"},
          {"n", "Save idea"},
          {"Esc", "Close"},
          {"↑↓", "Choose chord"},
          {"←→", "Group attacks across rows"},
          {"+ -", "Minimum keys"},
          {"[ ]", "Source strip"},
          {"j k", "From and exclusive end row"},
          {"0", "Whole pattern"},
          {"t", "Trim trailing silence"},
          {"f", "Fold oversized stacks by octaves"},
          {"F4", "Fit voices for selected chords"},
          {"b", "Hear draft with backing"}};
}

Element ChordReadPanel::render(Context& c) {
  auto action = [&](const std::string& title, char key, Color ink) {
    return c.button(text(title) | color(ink), Event::Character(key));
  };
  const int n = static_cast<int>(reading_.stacks.size());
  const int width = std::max(18, c.width);
  const bool wide = width >= 100;
  const auto& tr = c.module.transport();
  const bool playing = tr.playing.load() && tr.preview.load();
  const int at = tr.global.load() - previewRow_;
  const auto& track = c.session.track(source_.track);
  auto top =
      hbox({action(" [ ", '[', palette::accent),
            text(std::to_string(source_.track + 1) + " " + fit(trackLabel(c, source_.track), wide ? 20 : 10)) | bold |
                color(palette::text),
            action(" ] ", ']', palette::accent), text(" │ ") | color(palette::border),
            action("j From " + padded(source_.from, 3) + "  ", 'j', palette::value),
            action("k End " + padded(source_.end, 3) + "  ", 'k', palette::value), action("0 All", '0', palette::dim),
            filler(), action(backing_ ? " b +Song " : " b Solo ", 'b', backing_ ? palette::green : palette::dim)});
  auto adjust =
      hbox({c.button(text(" ◀ ") | color(palette::accent), Event::ArrowLeft),
            text("Group " + std::to_string(source_.window) + "r") | color(palette::value),
            c.button(text(" ▶ ") | color(palette::accent), Event::ArrowRight), text(" │ ") | color(palette::border),
            action("− ", '-', palette::accent),
            text("Min " + std::to_string(source_.minimum) + " keys") | color(palette::value),
            action(" +", '+', palette::accent), text(" │ ") | color(palette::border),
            action(source_.fold ? "f Fold on" : "f Fold off", 'f', source_.fold ? palette::accent : palette::dim),
            text(" │ ") | color(palette::border), action(source_.trim ? "t Trim end" : "t Full end", 't', palette::dim),
            filler(), playing ? text("▶ " + hearing_ + " ") | bold | color(palette::green) : text("")});
  Elements body = {studioBar(c, "READ CHORDS"), top, adjust};
  if (!n) {
    Elements empty = {filler(),
                      text("  " + fit(error_, width - 6)) | color(palette::accent) | bold,
                      text(""),
                      text("  [ ]   Change strip       0   Read the whole pattern") | color(palette::text),
                      text("  − +   Minimum keys       ← → Group nearby rows") | color(palette::text),
                      text("  f     Fold wide stacks   Esc Return to Chords") | color(palette::text),
                      filler()};
    body.push_back(pane("Tracker → Chords", vbox(empty), true) | flex);
    body.push_back(text("  Source notes and draft unchanged") | color(palette::dim));
    return vbox(body);
  }

  const int side = std::clamp(width / 2, 32, 61);
  const int left = width - side - 2;
  const int label = std::max(5, left - (wide ? 26 : 19));
  Elements list = {
      hbox({text(" Row   ") | color(palette::dim), text("Chord") | color(palette::dim) | size(WIDTH, EQUAL, label),
            filler(), text(wide ? "Rows   Vel  Keys  " : "Rows   Keys ") | color(palette::dim)}),
      separator()};
  const int visible = std::max(1, c.height - 12);
  int heard = -1;
  for (int i = 0; i < n; ++i) {
    const auto& item = reading_.stacks[i];
    if (playing && item.row <= at && at < item.row + item.slot.rows) heard = i;
  }
  const int focus = heard < 0 ? focus_ : heard;
  const int start = std::clamp(focus - visible / 2, 0, std::max(0, n - visible));
  for (int i = start; i < std::min(n, start + visible); ++i) {
    const auto& item = reading_.stacks[i];
    bool chosen = mark_ >= 0 && i >= first() && i < first() + count();
    auto line = hbox({text(i == heard    ? "▶"
                           : i == focus_ ? "›"
                           : chosen      ? "◆"
                                         : " ") |
                          color(i == heard ? palette::green : palette::accent),
                      text(padded(item.row, 3) + "  ") | color(palette::dim),
                      text(fit(item.name, label)) | size(WIDTH, EQUAL, label) | bold | color(palette::lilac), filler(),
                      text(" " + padded(item.slot.rows, 3) + "  ") | color(palette::value),
                      text(wide ? padded(item.slot.velocity, 3) + "   " : "") | color(palette::text),
                      text(padded(static_cast<int>(item.voice.pitches.size())) + " ") | color(palette::text),
                      text(item.differences.empty() ? "✓ " : "≈ ") |
                          color(item.differences.empty() ? palette::green : palette::accent)});
    list.push_back(c.item(
        line | bgcolor(i == focus_ ? palette::raised
                       : chosen    ? palette::border
                                   : palette::bg),
        [this, i](Context&) { move(i); }, {}, Event::Character('s')));
  }
  list.push_back(filler());

  auto& stack = reading_.stacks[focus];
  auto& spec = stack.slot;
  Elements info = {hbox({text(" " + fit(stack.name, side - 12)) | color(palette::lilac) | bold, filler(),
                         text(stack.voice.degree + " ") | color(palette::accent)})};
  std::string names;
  for (int note : stack.voice.pitches) names += (names.empty() ? "" : " ") + noteName(note);
  info.push_back(text(" " + fit(names, side - 4)) | color(palette::value));
  if (c.height >= 27 || (stack.differences.empty() && c.height >= 23))
    info.push_back(pitchView(stack.voice.pitches, stack.pitches, side - 4));
  info.push_back(separator());
  auto summary = " Vel " + std::to_string(spec.velocity) + "   Gate " + decimal(spec.gate * 100., 1) + "%";
  info.push_back(text(summary) | color(palette::text));
  info.push_back(text(" Strum " + decimal(spec.strum, 3) + "   Length " + std::to_string(spec.rows) + "r") |
                 color(palette::text));
  if (!stack.differences.empty()) {
    info.push_back(text(" Changes in the draft") | color(palette::accent) | bold);
    for (const auto& reason : stack.differences) info.push_back(text(" · " + reason) | color(palette::accent));
  } else
    info.push_back(text(" ✓ Matches this note stack") | color(palette::green));
  info.push_back(filler());
  auto warning = polyphony(c.session, source_.track).warning(static_cast<int>(stack.voice.pitches.size()));
  if (track.engine == EngineType::None) warning = auditionProblem(c, source_.track);
  if (!warning.empty()) info.push_back(text(" " + fit(warning, side - 4)) | color(palette::record));
  info.push_back(hbox({action(" a Source  ", 'a', palette::dim), action("Spc Draft  ", ' ', palette::value),
                       action("s Chord", 's', palette::green)}));
  body.push_back(hbox({pane(std::to_string(n) + (n == 1 ? " stack · " : " stacks · ") + fit(source_.pattern, 10),
                            vbox(list), true) |
                           flex,
                       pane("Slot " + std::to_string(focus + 1), vbox(info), false) | size(WIDTH, EQUAL, side)}) |
                 flex);
  std::string details;
  if (reading_.cuts || reading_.sustained || reading_.ignored)
    details = " Skipped " + std::to_string(reading_.ignored) + " attacks · " + std::to_string(reading_.cuts) +
              " cuts · " + std::to_string(reading_.sustained) + " prior holds";
  else
    details = reading_.exact(first(), count()) ? " Selected notes match the draft"
                                               : " ≈ Review simplified notes before keeping";
  body.push_back(text(details) | color(reading_.exact(first(), count()) ? palette::green : palette::accent));
  if (confirm_) {
    std::string ask = std::string(" Enter confirms ") +
                      (replace_ ? "replacing the current draft" : "appending these slots") + " · Esc cancels";
    body.push_back(text(ask) | bold | color(palette::record));
  } else {
    body.push_back(hbox({action(mark_ >= 0 ? " z Clear " : " z Mark ", 'z', palette::accent),
                         text(std::to_string(count()) + " selected ") | color(palette::value), filler(),
                         action(" n Save idea ", 'n', palette::lilac),
                         c.button(badge(replace_ ? "Tab Replace" : "Tab Append", palette::accent, false), Event::Tab),
                         c.button(badge("Enter Keep", palette::green), Event::Return)}));
  }
  return vbox(body);
}
}  // namespace ion::ui
