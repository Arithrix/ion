#include "ui/chord_pad_panel.h"

#include <algorithm>
#include <numeric>
#include <string_view>

#include "studio/polyphony.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
constexpr std::string_view shortcuts = "12345678!@#$%^&*";
std::string name(PadSource s) {
  switch (s) {
    case PadSource::Personal:
      return "My pads";
    case PadSource::Draft:
      return "Draft";
    case PadSource::Favorites:
      return "Favorites";
    case PadSource::Degrees:
      return "Scale";
  }
  return {};
}
Event key(char c) {
  return Event::Character(c);
}
std::string pitchNames(std::span<const int> pitches) {
  std::string out;
  for (int p : pitches) out += (out.empty() ? "" : "  ") + noteName(p);
  return out;
}
bool assigned(const PadLayout& map) {
  return std::any_of(map.begin(), map.end(), [](const auto& p) { return p.chord.has_value() || !p.label.empty(); });
}
}  // namespace
void ChordPadPanel::open(Context& c, const Chord& shape, bool backing, bool live) {
  c.session.stopSongPreview();
  current_ = shape;
  backing_ = backing;
  learn_ = 0;
  source_ = PadSource::Personal;
  page_ = 0;
  live_ = live;
  resume(c);
}

void ChordPadPanel::suspend(Context& c) {
  if (token_) c.session.captureInput(false);
  token_ = 0;
  held_.reset();
  c.session.stopSongPreview();
}

void ChordPadPanel::resume(Context& c) {
  refresh(c, true);
  if (live_) setLive(c, true);
}

void ChordPadPanel::close(Context& c) {
  suspend(c);
  learn_ = 0;
  live_ = false;
}

void ChordPadPanel::refresh(Context& c, bool force) {
  const auto& s = c.session;
  if (version_.lock() == s.songVersion() && !force) return;
  const auto& h = s.song().harmony;
  version_ = s.songVersion();
  page_ = std::clamp(page_, 0, padPages(h, source_) - 1);
  layout_ = padPage(h, source_, page_, current_);
  previous_.clear();
  draft_ = voiceDraft(h);
  if (h.smooth && !draft_.empty()) previous_ = draft_.back().pitches;
  maxVoices_ = 0;
  for (int i = 0; i < kChordPadCount; ++i) {
    const auto& item = layout_[i];
    voices_[i] = item.chord ? voiceChord(h, *item.chord, previous_) : Voiced{};
    maxVoices_ = std::max(maxVoices_, static_cast<int>(voices_[i].pitches.size()));
  }
  bank_ = mappedPads(h, layout_, previous_);
  if (token_ && !learn_) c.session.setChordPads(token_, c.track, bank_);
}

void ChordPadPanel::setLive(Context& c, bool enabled) {
  suspend(c);
  live_ = enabled;
  track_ = c.track;
  channel_ = c.session.track(c.track).channel;
  if (!live_) return;
  ensureChordInstrument(c);
  refresh(c);
  token_ = c.session.captureInput(true, channel_);
  c.session.setChordPads(token_, c.track, bank_);
}

void ChordPadPanel::save(Context& c, PadLayout map, const std::string& label, bool show) {
  auto s = c.session.song();
  savePadPage(s.harmony, map);
  const bool edited = s.harmony.pads != c.session.song().harmony.pads;
  if (edited && !change(c, std::move(s), label)) return;
  if (show) {
    source_ = PadSource::Personal;
    page_ = 0;
  }
  refresh(c, true);
  c.flash = edited ? label + " · Ctrl+Z undoes" : "Chord pads unchanged";
}

void ChordPadPanel::startLearn(Context& c, bool many) {
  suspend(c);
  track_ = c.track;
  channel_ = c.session.track(c.track).channel;
  pending_ = padPage(c.session.song().harmony);
  learn_ = many ? 2 : 1;
  learned_ = 0;
  taken_.reset();
  if (many) selected_ = 0;
  token_ = c.session.captureInput(true, channel_);
  c.flash = "Press a controller key on channel " + std::to_string(channel_ + 1) + " · Esc cancels";
}

void ChordPadPanel::endLearn(Context& c, bool commit) {
  if (!learn_) return;
  suspend(c);
  learn_ = 0;
  if (commit && learned_)
    save(c, pending_, "Map chord triggers", false);
  else
    c.flash = "MIDI learn cancelled · trigger map unchanged";
  if (live_) setLive(c, true);
}

void ChordPadPanel::tick(Context& c) {
  if (learning() && version_.lock() != c.session.songVersion()) {
    endLearn(c, false);
    c.flash = "Harmony changed · learn cancelled";
  }
  refresh(c);
  if (!active()) return;
  if (track_ != c.track || channel_ != c.session.track(c.track).channel) {
    if (learn_)
      endLearn(c, false);
    else
      setLive(c, true);
    return;
  }
  while (auto input = c.module.popInput()) {
    if (input->token != token_ || input->stopping || input->msg.channel() != channel_) continue;
    const auto& m = input->msg;
    if (m.type() == 0x90 && m.data2) {
      const int note = m.data1;
      if (learn_) {
        if (taken_[note]) {
          c.flash = noteName(note) + " already learned · play a different key";
          continue;
        }
        taken_.set(note);
        assignTrigger(pending_, selected_ + 1, note);
        ++learned_;
        if (learn_ == 1 || learned_ == kChordPadCount) {
          endLearn(c, true);
          return;
        }
        ++selected_;
        c.flash =
            "Learned " + std::to_string(learned_) + " · next pad " + std::to_string(selected_ + 1) + " · Enter keeps";
        continue;
      }
      held_.set(note);
      int i = bank_.slot(note);
      if (i >= 0) selected_ = i;
    } else if (m.type() == 0x80 || (m.type() == 0x90 && !m.data2))
      held_.reset(m.data1);
    else if (m.type() == 0xb0 && (m.data1 == 120 || m.data1 == 123))
      held_.reset();
  }
}

void ChordPadPanel::hear(Context& c) {
  if (!layout_[selected_].chord) {
    c.flash = "Empty pad · r assigns your current shape · J types a symbol · Tab browses";
    return;
  }
  ensureChordInstrument(c);
  const auto& s = c.session.song();
  const auto demo = previewDraft(s, c.cursor.order, c.track, &choice());
  const int row = backing_ ? c.cursor.global(c.session) : 0;
  c.session.previewSong(demo, {row, LoopMode::Once}, backing_ ? c.track : -1);
  auto warning = polyphony(c.session, c.track).warning(static_cast<int>(voices_[selected_].pitches.size()));
  if (!warning.empty()) c.flash = warning;
}
void ChordPadPanel::append(Context& c) {
  if (!layout_[selected_].chord) {
    c.flash = "Empty pad · r assigns the current chord";
    return;
  }
  auto song = c.session.song();
  if (song.harmony.draft.size() >= kMaxDraftSlots) {
    c.flash = "Draft full · save a version before clearing it";
    return;
  }
  song.harmony.draft.push_back(choice());
  const auto title = voices_[selected_].name;
  if (change(c, std::move(song), "Add chord pad to draft")) {
    refresh(c);
    c.flash = title + " added · " + std::to_string(c.session.song().harmony.draft.size()) + " in draft · Ctrl+Z undoes";
  }
}
void ChordPadPanel::fill(Context& c) {
  auto result =
      source_ == PadSource::Personal ? padPage(c.session.song().harmony, PadSource::Degrees, 0, current_) : layout_;
  if (!assigned(result)) {
    c.flash = "No chords in this page";
    return;
  }
  auto own = padPage(c.session.song().harmony);
  if (own == result) {
    c.flash = "Already on My pads";
    return;
  }
  if (!assigned(own))
    save(c, std::move(result), "Fill chord pads");
  else
    prompt(c, "Replace My pads with this page? Type YES", "", [this, result](Context& ctx, const std::string& text) {
      if (text == "YES") save(ctx, result, "Replace chord pads");
    });
}
void ChordPadPanel::setPitch(Context& c) {
  promptNumber(
      c, "Trigger note · duplicates swap assignments", layout_[selected_].trigger, 0, 127,
      [this, index = selected_](Context& ctx, double n) {
        auto next = padPage(ctx.session.song().harmony);
        assignTrigger(next, index + 1, static_cast<int>(n));
        save(ctx, std::move(next), "Set chord trigger", false);
      },
      true);
}

void ChordPadPanel::changePage(Context& c, int direction, bool cycle) {
  c.session.stopSongPreview();
  if (cycle) {
    const auto next = (static_cast<int>(source_) + direction + 4) % 4;
    source_ = static_cast<PadSource>(next);
    page_ = 0;
  } else {
    const auto count = padPages(c.session.song().harmony, source_);
    page_ = (page_ + direction + count) % count;
    if (count == 1) c.flash = "Only one page · Tab switches source";
  }
  refresh(c, true);
}
void ChordPadPanel::movePad(Context& c, int direction) {
  if (source_ != PadSource::Personal) {
    c.flash = "Swap on My pads · c copies this chord";
    return;
  }
  const auto dest = selected_ + direction;
  if (dest < 0 || dest >= kChordPadCount) return;
  auto map = layout_;
  std::swap(map[dest].label, map[selected_].label);
  std::swap(map[dest].chord, map[selected_].chord);
  selected_ = dest;
  save(c, std::move(map), "Swap chord pads");
}

ChordPadPanel::Action ChordPadPanel::handle(Context& c, const Event& e) {
  if (learn_) {
    if (e == key('p') || e == key('?')) return Action::Pass;
    if (e == Event::Escape || e == Event::Return) endLearn(c, e == Event::Return);
    return Action::Handled;
  }
  refresh(c);
  try {
    if (e == Event::Escape || e == key('y')) return Action::Close;
    if (e == key('p')) {
      held_.reset();
      return Action::Pass;
    }
    if (e == Event::F9) {
      setLive(c, !live_);
      if (!live_)
        c.flash = "Pad mode off · controller plays ordinary keys";
      else if (c.flash.empty())
        c.flash = "Live pads · mapped keys play for as long as you hold them";
    } else if (e == Event::F3) {
      if (!maxVoices_) {
        c.flash = "Assign a chord before recording";
        return Action::Handled;
      }
      if (c.session.song().harmony.draft.size() >= kMaxDraftSlots) {
        c.flash = "Draft full · save a version and clear the draft first";
        return Action::Handled;
      }
      ensureChordInstrument(c);
      suspend(c);
      return Action::Record;
    } else if (e == Event::F4) {
      if (!maxVoices_) {
        c.flash = "Load a page of chords first";
        return Action::Handled;
      }
      ensureChordInstrument(c);
      if (fitVoices(c.session, c.track, maxVoices_))
        c.flash = "Voice count raised for this page · Ctrl+Z undoes";
      else {
        auto info = polyphony(c.session, c.track);
        c.flash = info.warning(maxVoices_);
        if (c.flash.empty())
          c.flash = info.current ? "The page fits this instrument" : "Check the external voice count";
      }
    } else if (e == Event::Tab || e == Event::TabReverse)
      changePage(c, e == Event::Tab ? 1 : -1, true);
    else if (e == key('[') || e == key(']'))
      changePage(c, e == key(']') ? 1 : -1, false);
    else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::ArrowDown || e == Event::ArrowUp) {
      const int delta = e == Event::ArrowLeft ? -1 : e == Event::ArrowRight ? 1 : e == Event::ArrowDown ? 4 : -4;
      selected_ = (selected_ + delta + kChordPadCount) % kChordPadCount;
    } else if (e == kShiftLeft || e == kShiftRight || e == kShiftDown || e == kShiftUp)
      movePad(c, e == kShiftLeft ? -1 : e == kShiftRight ? 1 : e == kShiftDown ? 4 : -4);
    else if (e == key('r')) {
      auto map = padPage(c.session.song().harmony);
      map[selected_].chord = current_;
      map[selected_].label.clear();
      save(c, std::move(map), "Assign current chord");
    } else if (e == key('J')) {
      prompt(c, "Pad chord · symbol or slash chord", "",
             [this, index = selected_](Context& ctx, const std::string& symbol) {
               if (symbol.empty()) return;
               try {
                 auto map = padPage(ctx.session.song().harmony);
                 auto ch = chordFromSymbol(ctx.session.song().harmony, symbol);
                 ch.rows = current_.rows;
                 ch.velocity = current_.velocity;
                 ch.gate = current_.gate;
                 ch.strum = current_.strum;
                 ch.play = current_.play;
                 map[index].chord = ch;
                 map[index].label.clear();
                 save(ctx, std::move(map), "Set chord symbol");
                 selected_ = index;
               } catch (const std::exception& ex) {
                 ctx.flash = ex.what();
               }
             });
    } else if (e == key('n') || e == key('x') || e == Event::Delete) {
      if (source_ != PadSource::Personal)
        c.flash = "Choose My pads first · Tab switches source";
      else if (e == key('n')) {
        prompt(c, "Pad label", layout_[selected_].label,
               [this, index = selected_](Context& ctx, const std::string& label) {
                 auto map = padPage(ctx.session.song().harmony);
                 map[index].label = label;
                 save(ctx, std::move(map), "Rename chord pad");
               });
      } else {
        auto map = layout_;
        map[selected_].label.clear();
        map[selected_].chord.reset();
        save(c, std::move(map), "Clear chord pad");
      }
    } else if (e == key('c')) {
      if (!layout_[selected_].chord)
        c.flash = "Select a chord first";
      else {
        clipboard_ = layout_[selected_];
        source_ = PadSource::Personal;
        refresh(c, true);
        c.flash = "Copied shape · choose a pad and press V";
      }
    } else if (e == key('V') || e == Event::CtrlV) {
      if (!clipboard_)
        c.flash = "c copies a chord to My pads";
      else {
        auto map = padPage(c.session.song().harmony);
        map[selected_].chord = clipboard_->chord;
        map[selected_].label = clipboard_->label;
        save(c, std::move(map), "Paste chord pad");
      }
    } else if (e == key('i'))
      fill(c);
    else if (e == key('l') || e == key('k'))
      startLearn(c, e == key('k'));
    else if (e == key('g'))
      setPitch(c);
    else if (e == key('j')) {
      promptNumber(
          c, "First MIDI trigger · 16 consecutive notes", std::min(112, layout_[0].trigger), 0, 112,
          [this](Context& ctx, double value) {
            auto map = padPage(ctx.session.song().harmony);
            for (int i = 0; i < kChordPadCount; ++i) map[i].trigger = static_cast<int>(value) + i;
            save(ctx, std::move(map), "Set trigger range", false);
          },
          true);
    } else if (e == key('t')) {
      auto s = c.session.song();
      const bool thru = s.harmony.padThru = !s.harmony.padThru;
      if (change(c, std::move(s), "Pad through keys")) {
        refresh(c);
        c.flash = thru ? "Single notes outside assigned chords · F9 to play" : "Only assigned keys trigger chords";
      }
    } else if (e == key('b')) {
      c.session.stopSongPreview();
      backing_ = !backing_;
    } else if (e == key('e')) {
      if (!layout_[selected_].chord)
        c.flash = "Select a chord first";
      else
        return Action::Select;
    } else if (e == Event::Return)
      append(c);
    else if (e == key(' ') || e == key('z'))
      hear(c);
    else if (e.is_character() && e.character().size() == 1 &&
             shortcuts.find(e.character()[0]) != std::string_view::npos) {
      selected_ = static_cast<int>(shortcuts.find(e.character()[0]));
      hear(c);
    } else
      return Action::Pass;
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return Action::Handled;
}
Hints ChordPadPanel::hints() const {
  if (learn_) return {{"Esc", "Cancel learning"}, {"⏎", "Keep map"}};
  return {{"Tab", "Source"},
          {"r", "Assign"},
          {"i", source_ == PadSource::Personal ? "Fill scale" : "Copy page"},
          {"F9", live_ ? "Live off" : "Live"},
          {"l", "Learn"},
          {"F3", "Take"},
          {"⏎", "Append"},
          {"J", "Symbol"},
          {"e", "Edit"},
          {"Esc", "Back"}};
}
Hints ChordPadPanel::guide() const {
  if (learn_) return hints();
  return {{"Tab", "My pads / Draft / Favorites / Scale"},
          {"[ ]", "Change page"},
          {"Arrows", "Select a pad"},
          {"1–8", "Play first two rows"},
          {"Shift 1–8", "Play last two rows"},
          {"Spc", "Hear selected pad"},
          {"b", "Toggle backing"},
          {"⏎", "Append to draft"},
          {"e", "Bring chord back to shape controls"},
          {"r", "Assign current shape on My pads"},
          {"J", "Assign by chord symbol"},
          {"i", "Copy page or fill scale"},
          {"n", "Label pad"},
          {"x", "Clear pad, keep trigger"},
          {"c", "Copy shape and go to My pads"},
          {"V", "Paste shape"},
          {"Shift arrows", "Swap shapes"},
          {"l", "Learn MIDI key"},
          {"k", "Learn several triggers from pad 1"},
          {"g", "Enter MIDI note"},
          {"j", "Map 16 consecutive notes"},
          {"t", "Allow single notes between triggers"},
          {"F9", "Play with your controller"},
          {"F3", "Record a take from this page"},
          {"F4", "Fit voices for the entire page"},
          {"Esc", "Return to Chords"}};
}

Element ChordPadPanel::tile(Context& c, int i, int width, int height) {
  const auto& data = layout_[i];
  const auto& v = voices_[i];
  const bool focus = i == selected_, used = bool(data.chord);
  const int trigger = learn_ ? pending_[i].trigger : data.trigger;
  const bool on = held_[trigger] || (learning() && taken_[trigger]);
  const auto edge = on      ? palette::green
                    : focus ? (learning() ? palette::record : palette::accent)
                    : used  ? palette::lilac
                            : palette::borderSubtle;
  const auto base = on ? palette::green : focus ? palette::accent : used ? palette::raised : palette::surface;
  const auto ink = focus || on ? palette::bg : used ? palette::text : palette::faint;
  const auto sub = focus || on ? palette::surface : used ? palette::value : palette::faint;
  const std::string shortcut(1, shortcuts[i]);
  const auto id = padded(i + 1);
  std::string note = noteName(trigger);
  if (width >= 16) note += " " + std::to_string(trigger);
  const std::string title = used ? v.name : focus && learning() ? "Play a key" : focus ? "r assign" : "·";
  Elements lines;
  if (height >= 5) lines.push_back(filler());
  lines.push_back(hbox({text(" " + id + " ") | bold | color(ink), text(shortcut) | bold | color(sub), filler(),
                        text(note + " ") | color(sub)}));
  lines.push_back(text(" " + fit(title, width - 3)) | color(ink) | bold);
  if (height >= 4) {
    std::string desc = data.label;
    if (desc.empty() && used) desc = width > 18 ? v.feel : v.degree;
    if (desc.empty() && focus) desc = "J symbol";
    lines.push_back(text(" " + fit(desc, width - 3)) | color(sub));
  }
  if (height >= 6 && used) lines.push_back(text(" " + fit(pitchNames(v.pitches), width - 3)) | color(ink));
  lines.push_back(filler());
  auto body = hbox({text("▏") | color(edge), vbox(std::move(lines)) | flex | bgcolor(base), text(" ")}) |
              size(WIDTH, EQUAL, width) | size(HEIGHT, EQUAL, height - 1);
  auto target = learn_ ? body : c.button(body, key(shortcuts[i]));
  return vbox({target, text("")}) | size(WIDTH, EQUAL, width) | size(HEIGHT, EQUAL, height);
}
Element ChordPadPanel::render(Context& c) {
  refresh(c);
  const auto& h = c.session.song().harmony;
  const auto& v = voices_[selected_];
  const auto& data = layout_[selected_];
  const bool side = c.width >= 116 && c.height >= 23;
  const int sideWidth = side ? std::clamp(c.width / 4, 30, 46) : 0;
  const int wide = std::max(40, c.width - sideWidth - 2);
  const bool keyboard = c.height >= 30;
  const int height = std::clamp((c.height - 8 - (keyboard ? 5 : 0)) / 4, 3, 7);
  const int totalPages = padPages(h, source_);
  const auto title =
      name(source_) + (totalPages > 1 ? " " + std::to_string(page_ + 1) + "/" + std::to_string(totalPages) : "");
  const auto channel = c.session.track(c.track).channel;
  Elements top = {
      c.button(badge(learn_  ? "LEARN"
                     : live_ ? "● LIVE"
                             : "F9 MIDI",
                     learn_  ? palette::record
                     : live_ ? palette::green
                             : palette::dim),
               Event::F9),
      text(" ch " + std::to_string(channel + 1) + " ") | color(palette::dim),
      c.button(badge(title, palette::lilac), Event::Tab),
      c.button(badge(h.padThru ? " + Keys" : "Pads only", h.padThru ? palette::green : palette::dim, false), key('t')),
      filler()};
  if (c.width >= 80) top.push_back(c.button(text(backing_ ? " +Song " : " Solo ") | color(palette::value), key('b')));
  top.push_back(
      text("T" + std::to_string(c.track + 1) + " " + fit(trackLabel(c, c.track), std::max(6, c.width / 7)) + " ") |
      color(palette::accent));
  Elements grid;
  for (int row = 0; row < 4; ++row) {
    Elements tiles;
    for (int x = 0; x < 4; ++x) tiles.push_back(tile(c, row * 4 + x, (x + 1) * wide / 4 - x * wide / 4, height));
    grid.push_back(hbox(std::move(tiles)));
  }
  grid.push_back(filler());
  Elements area = {text(" "), vbox(std::move(grid)) | flex, text(" ")};
  const auto now = voiceChord(h, current_, previous_);
  if (side) {
    Elements detail = {text(" From palette") | color(palette::dim),
                       text(" " + fit(now.name, sideWidth - 5)) | bold | color(palette::value),
                       c.button(text(" r  Assign to pad " + padded(selected_ + 1)) | color(palette::accent), key('r')),
                       separator(), text(" Draft · " + std::to_string(h.draft.size()) + "/128") | color(palette::dim)};
    const auto& voiced = draft_;
    int n = static_cast<int>(voiced.size());
    if (!n) {
      detail.push_back(text(" Enter adds a chord") | color(palette::dim));
      detail.push_back(text(" F3 records a take") | color(palette::dim));
    }
    for (int i = std::max(0, n - std::max(1, 4 * height - 12)); i < n; ++i) {
      detail.push_back(hbox({text(" " + padded(i + 1) + " ") | color(palette::dim),
                             text(fit(voiced[i].name, sideWidth - 14)) | color(palette::lilac), filler(),
                             text(std::to_string(h.draft[i].rows) + "r ") | color(palette::value)}));
    }
    detail.push_back(filler());
    detail.push_back(c.button(text(" k  Learn key order") | color(palette::value), key('k')));
    detail.push_back(c.button(text(" t  Allow single notes") | color(palette::value), key('t')));
    detail.push_back(c.button(text(" e  Edit this chord") | color(palette::value), key('e')));
    area.push_back(pane("Pad " + padded(selected_ + 1), vbox(std::move(detail)), false) |
                   size(WIDTH, EQUAL, sideWidth));
  }
  Elements frame = {studioBar(c, "CHORD PADS"), hbox(std::move(top)), hbox(std::move(area)) | flex};
  const int trigger = learn_ ? pending_[selected_].trigger : data.trigger;
  if (keyboard) {
    auto keyboardView = pitchView(data.chord ? v.pitches : now.pitches, previous_, std::min(160, c.width - 4));
    frame.push_back(keyboardView | hcenter);
  }
  std::string textLine =
      learn_       ? "Play the trigger for pad " + padded(selected_ + 1) + " on channel " + std::to_string(channel + 1)
      : data.chord ? v.name + "   " + pitchNames(v.pitches)
                   : "Empty · r assigns " + now.name + " · i fills seven scale pads";
  auto info = hbox({badge(padded(selected_ + 1) + " " + noteName(trigger), palette::accent),
                    text(" " + fit(textLine, std::max(6, c.width - 23))) | color(palette::value) | bold, filler(),
                    text(" Draft " + std::to_string(h.draft.size()) + " ") | color(palette::lilac)});
  frame.push_back(info | bgcolor(palette::surface));
  const auto warning = polyphony(c.session, c.track).warning(maxVoices_);
  std::string help = learn_             ? "Trigger notes swap on collision · Esc cancels"
                     : !warning.empty() ? warning
                     : !maxVoices_      ? "Tab browses drafts and favorites · J enters a chord · l learns a key"
                                   : "1–8 and Shift+1–8 play · Enter adds · k learns all keys · t toggles single notes";
  frame.push_back(text(" " + fit(help, c.width - 2)) | color(learn_            ? palette::record
                                                             : warning.empty() ? palette::dim
                                                                               : palette::accent));
  return vbox(std::move(frame));
}
}  // namespace ion::ui
