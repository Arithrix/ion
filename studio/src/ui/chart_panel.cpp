#include "ui/chart_panel.h"

#include <algorithm>
#include <stdexcept>

#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "studio/setup.h"
#include "studio/sounds.h"
#include "ui/edit_line.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
bool active(Context& c) {
  auto& tr = c.module.transport();
  return tr.playing.load() && tr.preview.load();
}
int wrap(int x, int size) {
  return (x + size) % size;
}
std::string modeName(const Chart& request) {
  if (request.mode == "append") return "Append";
  if (request.mode == "insert") return "Before " + std::to_string(request.at + 1);
  if (request.mode == "slot") return "Replace " + std::to_string(request.at + 1);
  return "Replace all";
}
std::string slotLength(int rows) {
  return std::to_string(rows) + (rows == 1 ? " row" : " rows");
}
std::string keys(const Voiced& voice) {
  std::string out;
  for (int key : voice.pitches) out += (out.empty() ? "" : " ") + noteName(key);
  return out;
}
}  // namespace

bool ChartPanel::open(Context& c, int slot, bool backing) {
  if (c.session.take() || c.session.review()) {
    c.flash = "Finish recording before editing chords";
    return false;
  }
  song_ = c.session.songVersion();
  track_ = c.track;
  edit_ = {};
  if (slot >= 0 && slot < static_cast<int>(song_->harmony.draft.size())) {
    edit_.slot = edit_.chart.at = slot;
    edit_.chart.mode = "slot";
  }
  focus_ = 0;
  typing_ = true;
  backing_ = backing;
  undo_.clear();
  redo_.clear();
  notice_.clear();
  invalidate(c);
  return true;
}
void ChartPanel::stop(Context& c) {
  if (running_) c.session.stopSongPreview();
  if (guest_) c.session.auditionSound(nullptr);
  guest_ = running_ = false;
}
void ChartPanel::close(Context& c) {
  stop(c);
  trial_.reset();
  song_.reset();
  voices_.clear();
  starts_.clear();
  undo_.clear();
  redo_.clear();
}
void ChartPanel::invalidate(Context& c) {
  stop(c);
  confirm_ = Action::Stay;
  trial_.reset();
  error_.clear();
  dirty_ = true;
}
void ChartPanel::checkpoint(Context& c) {
  if (undo_.size() >= 128) undo_.erase(undo_.begin());
  undo_.push_back(edit_);
  redo_.clear();
  invalidate(c);
}
void ChartPanel::rebuild() {
  if (!dirty_) return;
  dirty_ = false;
  voices_.clear();
  starts_.clear();
  trial_.reset();
  peak_ = 0;
  if (!song_ || edit_.chart.line.empty()) return;
  try {
    auto next = applyChart(*song_, edit_.chart);
    auto voiced = voiceDraft(next.harmony);
    starts_.push_back(0);
    for (size_t i = 0; i < voiced.size(); ++i) {
      const auto& slot = next.harmony.draft[i];
      peak_ = std::max(peak_, playPolyphony(slot, static_cast<int>(voiced[i].pitches.size())));
      starts_.push_back(starts_.back() + slot.rows);
    }
    trial_ = std::move(next);
    voices_ = std::move(voiced);
    followCaret();
  } catch (const std::exception& e) {
    error_ = e.what();
  }
}
void ChartPanel::followCaret() {
  if (!trial_) return;
  const auto& offsets = trial_->tokens;
  auto at = std::upper_bound(offsets.begin(), offsets.end(), edit_.caret);
  focus_ = trial_->start + std::max(0, static_cast<int>(at - offsets.begin()) - 1);
}
void ChartPanel::recall(Context& c, bool reference) {
  auto& h = song_->harmony;
  if (h.draft.empty()) {
    notice_ = "No saved slots · type a degree or chord first";
    return;
  }
  if (reference) {
    int ref = std::min(edit_.slot, static_cast<int>(h.draft.size()) - 1);
    auto token = "@" + std::to_string(ref);
    const auto& line = edit_.chart.line;
    if (edit_.caret > 0 && line[edit_.caret - 1] != ' ' && line[edit_.caret - 1] != '|') token = " " + token;
    if (edit_.caret < line.size() && line[edit_.caret] != ' ' && line[edit_.caret] != '|') token += " ";
    if (line.size() + token.size() > kMaxChartBytes) {
      notice_ = "Chord sheet exceeds 32 KiB";
      return;
    }
    checkpoint(c);
    edit_.chart.line.insert(edit_.caret, token);
    edit_.caret += token.size();
    notice_ = "Inserted slot " + std::to_string(ref + 1);
  } else {
    bool refs = false;
    auto line = chartLine(h, refs);
    checkpoint(c);
    edit_.chart = {line, "replace"};
    edit_.caret = line.size();
    notice_ = refs ? "Read draft · @ keeps the exact original slot" : "Read draft · each duration is in rows";
  }
  typing_ = true;
}
void ChartPanel::hear(Context& c, Listen what) {
  rebuild();
  bool original = what == Listen::Original;
  if (!original && !trial_) {
    notice_ = error_.empty() ? "Enter a chord first" : error_;
    return;
  }
  if (original && song_->harmony.draft.empty()) {
    notice_ = "The original draft is empty";
    return;
  }
  if (running_ && active(c) && what == listening_ && what != Listen::Slot) {
    stop(c);
    return;
  }
  stop(c);
  Song stage;
  stage.rowsPerBeat = song_->rowsPerBeat;
  stage.beatsPerBar = song_->beatsPerBar;
  stage.swing = song_->swing;
  auto tempo = song_->order.at(c.cursor.order).bpm;
  stage.bpm = tempo > 0 ? tempo : song_->bpm;
  stage.harmony = original ? song_->harmony : trial_->harmony;
  const auto* single = what == Listen::Slot ? &stage.harmony.draft.at(focus_) : nullptr;
  const auto first = what == Listen::Added ? trial_->start : single ? focus_ : -1;
  if (what == Listen::Added) stage.harmony.draft.resize(trial_->start + trial_->count);
  auto trial = previewDraft(stage, 0, track_, single, first);
  auto origin = c.cursor.global(c.session);
  if (first > 0) origin += starts_[first];
  if (backing_ && origin >= song_->totalRows()) throw std::invalid_argument("Past song end · b hears the draft alone");
  origin_ = backing_ ? origin : 0;
  std::unique_ptr<SoundPreview> sound;
  if (setupOccupancy(c.session)[track_] == Occupied::Free)
    sound = prepareSound(*setupSound(0, 0), track_);
  else if (auto issue = auditionProblem(c, track_); !issue.empty())
    notice_ = issue;
  c.session.previewSong(trial, {origin_, LoopMode::Song}, backing_ ? track_ : -1);
  if (sound) {
    c.session.auditionSound(std::move(sound));
    guest_ = true;
    notice_ = "Temporary Felt Tines · draft only";
  }
  sounding_ = first;
  listening_ = what;
  running_ = true;
}
void ChartPanel::select(Context& c, int slot) {
  if (!trial_) return;
  focus_ = std::clamp(slot, 0, static_cast<int>(voices_.size()) - 1);
  if (focus_ >= trial_->start && focus_ < trial_->start + trial_->count)
    edit_.caret = trial_->tokens[focus_ - trial_->start];
  if (running_ && listening_ == Listen::Slot) hear(c, Listen::Slot);
}
ChartPanel::Action ChartPanel::keep(Context& c, Action action) {
  rebuild();
  if (!trial_) {
    notice_ = error_.empty() ? "Type a degree or chord first" : error_;
    return Action::Stay;
  }
  if (c.session.songVersion() != song_) {
    notice_ = "Project changed · reopen the sheet";
    return Action::Stay;
  }
  if (song_->harmony == trial_->harmony) {
    c.flash = "Draft unchanged";
    return action;
  }
  if (trial_->removed && confirm_ != action) {
    confirm_ = action;
    return Action::Stay;
  }
  Song next = *song_;
  next.harmony = trial_->harmony;
  stop(c);
  if (!change(c, std::move(next), "Chord sheet")) return Action::Stay;
  c.flash = "Kept " + std::to_string(trial_->count) + (trial_->count == 1 ? " chord" : " chords") +
            " · Space hears · Q splits · N writes";
  return action;
}
ChartPanel::Action ChartPanel::handle(Context& c, const Event& e) {
  auto key = [&](char ch) { return e == Event::Character(ch); };
  if (key('?') || (!typing_ && key('p'))) return Action::Pass;
  if (!song_ || song_ != c.session.songVersion() || c.track != track_) {
    c.flash = "Project changed · reopen Chord sheet";
    return Action::Close;
  }
  notice_.clear();
  try {
    if (e == Event::Escape) {
      if (confirm_ != Action::Stay) {
        confirm_ = Action::Stay;
        return Action::Stay;
      }
      return Action::Close;
    }
    if (!typing_ && (e == Event::Return || key('Q'))) return keep(c, key('Q') ? Action::Parts : Action::Apply);
    confirm_ = Action::Stay;
    if (e == Event::CtrlZ || e == Event::CtrlY) {
      auto& source = e == Event::CtrlZ ? undo_ : redo_;
      auto& dest = e == Event::CtrlZ ? redo_ : undo_;
      if (!source.empty()) {
        dest.push_back(std::move(edit_));
        edit_ = std::move(source.back());
        source.pop_back();
        invalidate(c);
      } else
        notice_ = "No more sheet edits";
    } else if (e == Event::CtrlR || e == Event::CtrlL)
      recall(c, e == Event::CtrlL);
    else if (e == Event::Tab || e == Event::TabReverse) {
      rebuild();
      if (typing_) followCaret();
      typing_ = !typing_;
    } else if (e == Event::F6 || e == Event::F7) {
      rebuild();
      if (typing_) followCaret();
      if (e == Event::F6) typing_ = false;
      hear(c, e == Event::F7 ? Listen::Slot : Listen::Draft);
    } else if (e == Event::F4) {
      rebuild();
      if (!trial_) {
        notice_ = "Enter a chord to count its voices";
      } else {
        stop(c);
        auto p = polyphony(c.session, track_);
        if (fitVoices(c.session, track_, peak_))
          notice_ = "Raised track voices for the sheet · the track keeps this setting";
        else if (!p.current)
          notice_ = "Choose a melodic instrument to set track voices";
        else
          notice_ = p.current >= peak_ ? "Track has enough voices" : p.warning(peak_);
      }
    } else if (typing_) {
      // A pasted newline is a bar boundary. It can never accept a draft.
      auto keyEvent = e == Event::Return || e == Event::CtrlJ ? Event::Character(" | ") : e;
      editLine(c, keyEvent, edit_.chart.line, edit_.caret, kMaxChartBytes, "Sheet exceeds 32 KiB",
               [&] { checkpoint(c); });
    } else if (key(' '))
      hear(c, Listen::Draft);
    else if (key('o'))
      hear(c, Listen::Original);
    else if (key('z'))
      hear(c, Listen::Slot);
    else if (key('e'))
      hear(c, Listen::Added);
    else if (key('b')) {
      stop(c);
      backing_ = !backing_;
    } else if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::Home || e == Event::End) {
      select(c, e == Event::Home ? 0 : e == Event::End ? kMaxDraftSlots : focus_ + (e == Event::ArrowUp ? -1 : 1));
    } else if (e == Event::ArrowLeft || e == Event::ArrowRight || key('m')) {
      auto& spec = edit_.chart;
      auto it = std::find(kChartModes.begin(), kChartModes.end(), spec.mode);
      int index = static_cast<int>(it - kChartModes.begin());
      int limit = static_cast<int>(song_->harmony.draft.size());
      checkpoint(c);
      do {
        index = wrap(index + (e == Event::ArrowLeft ? -1 : 1), static_cast<int>(kChartModes.size()));
      } while (index == 2 && !limit);
      spec.mode = kChartModes[index];
      spec.at = index == 1 || index == 2 ? std::min(edit_.slot, limit - (index == 2)) : -1;
      if (spec.at >= 0) edit_.slot = spec.at;
    } else if (key('[') || key(']')) {
      auto& spec = edit_.chart;
      int size = static_cast<int>(song_->harmony.draft.size());
      if (size) {
        checkpoint(c);
        int limit = size + (spec.mode == "insert");
        edit_.slot = wrap(edit_.slot + (key('[') ? -1 : 1), limit);
        if (spec.at >= 0) spec.at = edit_.slot;
      }
    } else if (key('t') || key('T')) {
      checkpoint(c);
      auto& value = edit_.chart.color;
      auto pos = std::find(kChartColors.begin(), kChartColors.end(), value);
      value = kChartColors[wrap(static_cast<int>(pos - kChartColors.begin()) + (key('t') ? 1 : -1),
                                static_cast<int>(kChartColors.size()))];
    } else if (key('+') || key('=') || key('-') || key('0')) {
      auto& spec = edit_.chart;
      if (!key('0') && spec.line.find('|') != std::string::npos) {
        notice_ = "Barlines share each bar · use :rows for exact lengths";
        return Action::Stay;
      }
      checkpoint(c);
      int old = spec.rows ? spec.rows : song_->rowsPerBeat;
      spec.rows = key('0') ? 0 : std::clamp(old + (key('-') ? -1 : 1), 1, kMaxRows);
    } else if (key('i'))
      typing_ = true;
    else
      notice_ = "Tab types · Space listens · Enter keeps the draft";
  } catch (const std::exception& ex) {
    stop(c);
    notice_ = ex.what();
  }
  return Action::Stay;
}

Hints ChartPanel::hints() const {
  if (confirm_ != Action::Stay)
    return {{confirm_ == Action::Parts ? "Q" : "⏎", "Confirm replacement"}, {"Esc", "Go back"}};
  if (typing_)
    return {{"Tab", "Review"},
            {"F6", "Hear"},
            {"⏎", "Bar"},
            {"^R", "Read draft"},
            {"^U", "Clear"},
            {"Esc", "Back"},
            {"F7", "Hear chord at caret"},
            {"^L", "Reference selected slot"},
            {"← →", "Move caret"},
            {"↑ ↓", "Move by word"},
            {"^Z ^Y", "Undo or redo locally"},
            {"^W", "Delete previous word"},
            {"Home End", "Start or end"},
            {"F4", "Raise track voices now"},
            {"F8", "Stop"}};
  return {{"Spc", "Loop"},
          {"Tab", "Type"},
          {"t", "Color"},
          {"m", "Mode"},
          {"⏎", "Keep"},
          {"Q", "Keep + parts"},
          {"Esc", "Cancel"},
          {"↑ ↓", "Select slot"},
          {"z", "Hear slot"},
          {"e", "Hear only added slots"},
          {"o", "Original draft"},
          {"b", "Toggle backing"},
          {"[ ]", "Choose insert or replace position"},
          {"+ -", "Rows per chord"},
          {"0", "Reset to one beat"},
          {"^R", "Read draft"},
          {"^L", "Insert reference"},
          {"^Z ^Y", "Local undo or redo"},
          {"F4", "Raise track voices now"},
          {"F8", "Stop"}};
}
int ChartPanel::position(Context& c) const {
  if (!running_ || !active(c) || !trial_ || listening_ == Listen::Original) return -1;
  if (listening_ == Listen::Slot) return sounding_;
  auto row = c.module.transport().global.load() - origin_;
  if (listening_ == Listen::Added) row += starts_[trial_->start];
  auto it = std::upper_bound(starts_.begin(), starts_.end(), row);
  return std::clamp(static_cast<int>(it - starts_.begin()) - 1, 0, static_cast<int>(voices_.size()) - 1);
}
Element ChartPanel::rows(Context& c, int current, int height) {
  auto& spec = edit_.chart;
  if (!trial_) {
    const bool issue = !error_.empty();
    Elements examples;
    auto tip = [&](std::string left, std::string right) {
      int cells = c.width < 74 ? 18 : 25;
      examples.push_back(
          hbox({text(" " + fit(left, cells - 2)) | size(WIDTH, EQUAL, cells) | bold | color(palette::value),
                text(fit(right, c.width - cells - 4)) | color(palette::text)}));
    };
    if (issue) examples.push_back(text(" " + fit(error_, c.width - 4)) | color(palette::record));
    if (!issue || height >= 10)
      tip("1 … 7", "Scale degrees in " + pitchClass(song_->harmony.key) + " " + song_->harmony.scale);
    tip("1.9", "Degree 1 with a ninth");
    tip("D♭maj9(♯11)/A♭", "Named chord with slash bass");
    tip("| 1.9 |", "One project bar · share it with spaces");
    tip(":2b  :8", "Two beats or eight rows");
    tip("*2   -", "Repeat or extend the last slot");
    if (height >= 9) tip(":v90 :i1 :o-1", "Velocity, inversion, octave");
    if (height >= 10) tip("@0", "Keep the first slot exactly");
    if (height >= 11) tip("Ctrl+R", "Read all saved slots as text");
    if (height >= 13) tip("Tab   t", "Review and extend plain degrees");
    examples.push_back(filler());
    return pane(issue ? "Check input" : "Write a chord sheet", vbox(examples),
                issue ? palette::record : palette::border);
  }
  const auto& result = *trial_;
  int size = static_cast<int>(voices_.size());
  int rowsShown = std::max(1, height - 2);
  int start = std::clamp((current >= 0 ? current : focus_) - rowsShown / 2, 0, std::max(0, size - rowsShown));
  auto title =
      "Draft · " + std::to_string(size) + (size == 1 ? " slot" : " slots") + " · " + slotLength(starts_.back());
  if (result.removed) title += " · replace " + std::to_string(result.removed);
  if (c.width >= 87) title += " · " + std::to_string(peak_) + " voices";
  Elements list;
  for (int i = start; i < std::min(size, start + rowsShown); ++i) {
    const auto& voice = voices_[i];
    const auto& chord = result.harmony.draft[i];
    const bool added = i >= result.start && i < result.start + result.count;
    const bool focus = i == focus_, playing = i == current;
    auto ink = focus ? palette::bg : added ? palette::value : palette::text;
    auto pale = focus ? palette::bg : palette::dim;
    const int chordWidth = c.width < 77 ? 17 : c.width < 98 ? 21 : 26;
    auto cell = [&](std::string value, int width, Color style) {
      return text(fit(value, width - 1)) | ftxui::size(WIDTH, EQUAL, width) | color(style);
    };
    Elements line = {cell(playing ? " ▶"
                          : added ? " +"
                                  : "  ",
                          3,
                          focus     ? ink
                          : playing ? palette::green
                                    : palette::accent),
                     cell(padded(i + 1), 5, pale), cell(voice.name, chordWidth, ink) | bold};
    int used = 8 + chordWidth;
    if (c.width >= 74) {
      line.push_back(cell(voice.degree, 8, pale));
      used += 8;
    }
    if (c.width >= 96) {
      line.push_back(cell("r" + padded(starts_[i], 3), 9, pale));
      used += 9;
    }
    line.push_back(cell(std::to_string(chord.rows) + "r", 6, ink));
    used += 6;
    if (c.width >= 110) {
      line.push_back(cell("v" + std::to_string(chord.velocity), 6, pale));
      used += 6;
    }
    line.push_back(text(fit(keys(voice), std::max(4, c.width - used - 4))) | color(pale));
    line.push_back(filler());
    auto node = hbox(line) | bgcolor(focus     ? palette::accent
                                     : playing ? palette::raised
                                     : i % 2   ? palette::bg
                                               : palette::surface);
    list.push_back(c.item(
        node,
        [this, i](Context& ctx) {
          typing_ = false;
          select(ctx, i);
        },
        {}, Event::Character('z')));
  }
  list.push_back(filler());
  if (spec.mode == "insert" && result.start == 0) title += " · start";
  return pane(title, vbox(list), typing_ ? palette::border : palette::accent);
}
Element ChartPanel::render(Context& c) {
  rebuild();
  if (typing_) followCaret();
  int current = position(c);
  auto& spec = edit_.chart;
  bool bars = spec.line.find('|') != std::string::npos;
  auto state = typing_ ? "Tab Review" : "Tab Type";
  auto barSize = song_->rowsPerBeat * song_->beatsPerBar;
  std::string duration =
      bars ? std::to_string(barSize) + "r/bar" : std::to_string(spec.rows ? spec.rows : song_->rowsPerBeat) + "r";
  std::string mode = "m " + modeName(spec);
  auto selected = [this](Context&) { typing_ = false; };
  auto button = [&](std::string name, char key, Color color_, bool on = false) {
    return c.button(badge(name, color_, on), Event::Character(key), selected);
  };
  Elements tools = {c.button(badge(state, palette::value, typing_), Event::Tab),
                    text(" "),
                    button(mode, 'm', palette::lilac),
                    button("t " + std::to_string(spec.color), 't', palette::value),
                    text(" " + duration) | color(palette::text),
                    filler()};
  if (c.width >= 73) tools.push_back(button(backing_ ? "b Song" : "b Alone", 'b', palette::lilac, backing_));
  if (c.width >= 94)
    tools.push_back(button("o Original", 'o', palette::value, running_ && listening_ == Listen::Original));
  if (typing_ && c.width >= 85) tools.push_back(c.button(badge("F7 Slot", palette::value), Event::F7));
  if (typing_)
    tools.push_back(c.button(badge("F6 Hear", palette::green), Event::F6));
  else
    tools.push_back(c.button(badge(confirm_ == Action::Stay ? "⏎ Keep" : "Confirm",
                                   confirm_ == Action::Stay ? palette::accent : palette::record),
                             confirm_ == Action::Parts ? Event::Character('Q') : Event::Return));
  auto input = linePane(c, spec.line, edit_.caret, typing_,
                        typing_ ? "Type names or 1–7 · Enter adds a bar" : "Sheet · Tab to edit",
                        " Type a symbol or degree, or Ctrl+R to read the draft");
  Elements body = {studioBar(c, "CHORD SHEET"), hbox(tools), input};
  int height = c.height - 9 - (c.height >= 24) - (c.height >= 30);
  const bool keyboard = trial_ && height >= 12 && (height >= 19 || static_cast<int>(voices_.size()) <= height - 9);
  body.push_back(rows(c, current, height - (keyboard ? 7 : 0)) | flex);
  if (keyboard) {
    const int index = current >= 0 ? current : focus_;
    const auto& voice = voices_.at(index);
    std::span<const int> previous;
    if (index) previous = voices_.at(index - 1).pitches;
    auto name = padded(index + 1) + "   " + voice.name + " · " + voice.feel;
    if (c.width >= 83 && index > 0) name += "   /   from " + voices_[index - 1].name;
    if (c.width >= 100 && typing_) name += "   ·   F7 hears the chord at the caret";
    auto keyboardView = pitchView(voice.pitches, previous, std::min(160, c.width - 4));
    body.push_back(pane(fit(name, c.width - 7), keyboardView | hcenter, palette::lilac));
  }
  if (c.height >= 30) {
    Elements edit = {button("z Slot", 'z', palette::value),         button("e Added", 'e', palette::value),
                     button("Spc Loop", ' ', palette::green),       button("[", '[', palette::lilac),
                     button("] Position", ']', palette::lilac),     filler(),
                     button("Q Keep + Parts", 'Q', palette::accent)};
    body.push_back(hbox(edit));
  }
  if (c.height >= 24) {
    std::string status = pitchClass(song_->harmony.key) + " " + song_->harmony.scale + " · T" +
                         std::to_string(track_ + 1) + " " + trackLabel(c, track_);
    if (trial_) {
      status += " · " + std::to_string(trial_->count) + " new · " + slotLength(trial_->rows);
      if (trial_->bars) status += " · " + std::to_string(trial_->bars) + (trial_->bars == 1 ? " bar" : " bars");
    }
    if (!song_->harmony.draft.empty() && edit_.slot < static_cast<int>(song_->harmony.draft.size()))
      status += " · ^L @" + std::to_string(edit_.slot);
    body.push_back(text(" " + fit(status, c.width - 2)) | color(palette::dim));
  }
  auto line = notice_;
  if (confirm_ != Action::Stay)
    line = "Replace " + std::to_string(trial_->removed) + (trial_->removed == 1 ? " slot? " : " slots? ") +
           (confirm_ == Action::Parts ? "Q" : "Enter") + " confirms · Esc keeps the draft";
  else if (running_ && active(c)) {
    constexpr const char* labels[] = {"Sheet", "Original", "One chord", "Added"};
    line = std::string("Listening · ") + labels[static_cast<int>(listening_)] + (backing_ ? " + backing" : "") +
           (guest_ ? " · Felt Tines" : "") + " · F8 stops";
  } else if (line.empty() && trial_)
    line = polyphony(c.session, track_).warning(peak_);
  if (line.empty())
    line = typing_ ? "Tab reviews · Enter adds | · F6 loops · Esc cancels"
                   : "↑ ↓ Select · z Hear slot · o Original · Q Keep + Parts";
  body.push_back(text(" " + fit(line, c.width - 2)) |
                 color(confirm_ == Action::Stay ? palette::accent : palette::record));
  return vbox(body);
}
}  // namespace ion::ui
