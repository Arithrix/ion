#include "ui/chord_take_panel.h"

#include <algorithm>
#include <cmath>

#include "studio/chord_play.h"
#include "studio/pads.h"
#include "studio/polyphony.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
std::string labels(std::span<const int> notes) {
  std::string label;
  for (int n : notes) label += (label.empty() ? "" : "  ") + noteName(n);
  return label;
}
}  // namespace

void ChordTakePanel::open(Context& c, Chord shape, bool pads, bool withSong, const PadLayout* page) {
  *this = {};
  shape_ = std::move(shape);
  backing_ = withSong;
  if (page) page_ = *page;
  take_.arm(c.session, c.module, c.track, shape_, pads, page);
}

void ChordTakePanel::cancel(Context& c) {
  take_.cancel(c.session);
  c.session.stopSongPreview();
  *this = {};
}

void ChordTakePanel::refresh(Context& c) {
  slots_ = take_.slots(timed_);
  auto h = c.session.song().harmony;
  const auto offset = h.draft.size();
  h.draft.insert(h.draft.end(), slots_.begin(), slots_.end());
  voices_ = voiceDraft(h);
  voices_.erase(voices_.begin(), voices_.begin() + static_cast<std::ptrdiff_t>(offset));
  selected_ = std::clamp(selected_, 0, std::max(0, take_.count() - 1));
}

void ChordTakePanel::tick(Context& c, bool finish) {
  if (!take_.armed()) return;
  take_.drain(c.session, c.module, finish);
  if (take_.count() != static_cast<int>(slots_.size())) {
    selected_ = take_.count() - 1;
    refresh(c);
  }
}

void ChordTakePanel::preview(Context& c, bool single, bool loop) {
  if (slots_.empty()) {
    c.flash = "F3 resumes capture · play a chord on the controller";
    return;
  }
  const auto& tr = c.module.transport();
  if (!single && tr.playing.load() && tr.preview.load() && (tr.mode.load() != LoopMode::Once) == loop) {
    c.session.stop();
    return;
  }
  try {
    auto temp = Song::scratch();
    const auto& s = c.session.song();
    temp.bpm = s.bpm;
    temp.swing = s.swing;
    temp.rowsPerBeat = s.rowsPerBeat;
    temp.beatsPerBar = s.beatsPerBar;
    temp.order[0].bpm = s.order[c.cursor.order].bpm;
    temp.harmony = s.harmony;
    auto& list = temp.harmony.draft;
    int offset = static_cast<int>(list.size());
    list.insert(list.end(), slots_.begin(), slots_.end());
    auto demo =
        previewDraft(temp, 0, c.track, single ? &slots_[selected_] : nullptr, offset + (single ? selected_ : 0));
    int at = backing_ ? c.cursor.global(c.session) : 0;
    int skip = 0;
    if (single)
      for (int i = 0; i < selected_; ++i) skip += slots_[i].rows;
    if (backing_) at += skip;
    const bool withSong = backing_ && at < s.totalRows();
    if (!withSong) at = 0;
    previewStart_ = at - skip;
    c.session.previewSong(demo, {at, loop ? LoopMode::Song : LoopMode::Once}, withSong ? c.track : -1);
    if (backing_ && !withSong) c.flash = "Past end of arrangement · hearing take alone";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}

ChordTakePanel::Action ChordTakePanel::handle(Context& c, const Event& e) {
  if (e == Event::F5 || e == Event::F6 || e == Event::F7 || e == Event::F8 || e == Event::F10 ||
      e == Event::Character('?') || e == Event::CtrlS)
    return Action::Pass;
  if (e == Event::Escape) return Action::Cancel;
  if (e == Event::Character('p')) {
    if (take_.armed()) tick(c, true);
    c.session.panic();
    c.flash = "All notes off · F3 resumes capture";
    return Action::Handled;
  }
  if (e == Event::F3) {
    if (take_.armed())
      tick(c, true);
    else
      take_.arm(c.session, c.module, c.track, shape_, take_.pads(), page_ ? &*page_ : nullptr);
  } else if (e == Event::Tab || e == Event::TabReverse) {
    tick(c, true);
    take_.arm(c.session, c.module, c.track, shape_, !take_.pads(), page_ ? &*page_ : nullptr);
  } else if (e == Event::Character('t')) {
    c.session.stopSongPreview();
    timed_ = !timed_;
    refresh(c);
  } else if (e == Event::Character('b')) {
    c.session.stopSongPreview();
    backing_ = !backing_;
  } else if (e == Event::Character(' ') || e == Event::Character('o') || e == Event::Character('z')) {
    tick(c, true);
    preview(c, e == Event::Character('z'), e == Event::Character('o'));
  } else if (e == Event::Return) {
    tick(c, true);
    if (slots_.empty()) {
      c.flash = "No chords captured · F3 to resume";
    } else {
      auto s = c.session.song();
      auto& list = s.harmony.draft;
      list.insert(list.end(), slots_.begin(), slots_.end());
      if (change(c, std::move(s), "Chords · append MIDI take")) {
        c.flash = "Added " + std::to_string(slots_.size()) + " slots to draft · Ctrl+Z undoes · i writes notes";
        return Action::Accept;
      }
    }
  } else if (e == Event::Character('x') || e == Event::Backspace || e == Event::Delete) {
    tick(c, true);
    c.session.stopSongPreview();
    take_.remove(selected_);
    refresh(c);
  } else if ((e == Event::ArrowUp || e == Event::ArrowDown) && !slots_.empty()) {
    selected_ = std::clamp(selected_ + (e == Event::ArrowUp ? -1 : 1), 0, take_.count() - 1);
  } else if (e == Event::F4) {
    int needed = 0;
    for (std::size_t i = 0; i < voices_.size(); ++i)
      needed = std::max(needed, playPolyphony(slots_[i], static_cast<int>(voices_[i].pitches.size())));
    if (!needed)
      c.flash = "Record a chord first";
    else if (fitVoices(c.session, c.track, needed))
      c.flash = "Adjusted voices to fit the take";
    else {
      c.flash = polyphony(c.session, c.track).warning(needed);
      if (c.flash.empty()) c.flash = "No voice adjustment needed";
    }
  } else
    c.flash = "Review this take · Enter adds it to the draft · Esc discards it";
  return Action::Handled;
}

Hints ChordTakePanel::hints() const {
  return {{"F3", take_.armed() ? "Review" : "Resume"},
          {"Tab", "Keys / pads"},
          {"Spc", "Hear"},
          {"t", "Timing"},
          {"⏎", "Append"},
          {"Esc", "Discard"},
          {"↑↓", "Select"},
          {"z", "Hear slot"},
          {"o", "Loop"},
          {"b", "Backing"},
          {"x", "Remove"},
          {"F4", "Fit voices"}};
}

Element ChordTakePanel::render(Context& c) {
  const auto& tr = c.module.transport();
  const bool running = tr.playing.load() && tr.preview.load();
  int playing = -1;
  int position = tr.global.load() - previewStart_;
  int total = 0, needed = 0;
  for (int i = 0; i < take_.count(); ++i) {
    total += slots_[i].rows;
    needed = std::max(needed, playPolyphony(slots_[i], static_cast<int>(voices_[i].pitches.size())));
    if (running && playing < 0 && position < total) playing = i;
  }
  const int focus = playing >= 0 ? playing : selected_;
  const bool keyboard = c.height >= 28;
  const int visible = std::max(1, c.height - (keyboard ? 16 : 12));
  const int start = std::clamp(focus - visible / 2, 0, std::max(0, take_.count() - visible));
  Elements rows;
  if (!take_.count()) {
    rows.push_back(filler());
    for (const auto* line :
         {take_.mapped() ? "  Press any assigned trigger. Single keys are ignored."
          : take_.pads() ? "  Play any white key to add a chord."
                         : "  Play a chord. Lift your fingers to start the next one.",
          "  F7 loops the pattern while you play.", "  t compares even steps with timing captured during playback.",
          "  F3 pauses for review. Space plays the take."})
      rows.push_back(text(line) | color(palette::text));
  }
  for (int i = start; i < std::min(take_.count(), start + visible); ++i) {
    const auto& chord = slots_[i];
    const auto& v = voices_[i];
    Elements cells = {text(std::string(i == playing     ? "▶"
                                       : i == selected_ ? "›"
                                                        : " ") +
                           padded(i + 1) + " ") |
                          color(i == playing ? palette::green : palette::accent),
                      text(fit(v.name, 18)) | color(palette::lilac) | bold | size(WIDTH, EQUAL, 19),
                      text(padded(chord.rows, 3) + " r   ") | color(palette::value),
                      text("v " + padded(chord.velocity, 3) + "   ") | color(palette::text),
                      text(padded(static_cast<int>(std::lround(100 * chord.gate)), 3) + "%   ") | color(palette::dim)};
    if (c.width >= 64) cells.push_back(text(fit(labels(v.pitches), c.width - 49)) | color(palette::value));
    cells.push_back(filler());
    rows.push_back(c.item(
        hbox(cells) | bgcolor(i == focus ? palette::raised : palette::bg), [this, i](Context&) { selected_ = i; }, {},
        Event::Character('z')));
  }
  rows.push_back(filler());
  auto header =
      hbox({c.button(badge(take_.armed() ? "● CAPTURE" : "REVIEW", take_.armed() ? palette::record : palette::green),
                     Event::F3),
            text("  CH " + channelText(take_.channel()) + "  ") | color(palette::dim),
            c.button(badge(take_.mapped() ? "Mapped pads"
                           : take_.pads() ? "White key pads"
                                          : "Played keys",
                           palette::lilac),
                     Event::Tab),
            text("  "),
            c.button(badge(timed_ ? "Played timing" : std::to_string(shape_.rows) + " rows each", palette::value),
                     Event::Character('t')),
            filler(), c.button(badge(backing_ ? "+ Song" : "Solo", palette::accent, backing_), Event::Character('b'))});
  auto notes = take_.monitored();
  if (notes.empty() && !voices_.empty()) notes = voices_[focus].pitches;
  std::string caption = " ";
  if (take_.pedal()) caption += "Pedal  ";
  if (!notes.empty()) {
    auto found = identifyChord(notes);
    if (!found.empty()) caption += found.front().name + "    ";
    caption += labels(notes);
  } else
    caption += take_.armed() ? "Waiting for MIDI" : "Press F3 to record";
  const auto warning = !take_.warning().empty() ? take_.warning() : polyphony(c.session, c.track).warning(needed);
  Elements body = {studioBar(c, "CHORD TAKE"), header, text(caption) | bold | color(palette::green)};
  if (keyboard && !notes.empty()) body.push_back(pitchView(notes, {}, c.width));
  body.push_back(pane("Take · " + std::to_string(take_.count()) + "/" + std::to_string(take_.capacity()) + " slots · " +
                          std::to_string(total) + " rows",
                      vbox(rows), true) |
                 flex);
  auto status = warning.empty() ? timed_ ? " Played timing during transport · even steps when stopped"
                                         : " Even steps · t switches to timing captured during playback"
                                : " " + warning;
  body.push_back(text(status) | color(warning.empty() ? palette::dim : palette::record));
  body.push_back(text(" Enter appends to draft    x removes slot    Esc discards take") | color(palette::accent));
  return vbox(body);
}
}  // namespace ion::ui
