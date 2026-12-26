#include "ui/voice_panel.h"

#include <algorithm>
#include <cmath>
#include <ftxui/dom/canvas.hpp>
#include <stdexcept>

#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr const char* styles[] = {"Flow", "Compact", "Open"};
auto key(char k) {
  return Event::Character(k);
}
int travel(const RegisterPlan& plan, bool loop) {
  int total = 0;
  if (plan.size() > 1)
    for (std::size_t i = loop ? 0 : 1; i < plan.size(); ++i) {
      total += movement(plan[(i + plan.size() - 1) % plan.size()], plan[i]).travel;
    }
  return total;
}
int nearest(const Keys& keys, int target) {
  int at = 0;
  for (std::size_t i = 1; i < keys.size(); ++i)
    if (std::abs(keys[i] - target) < std::abs(keys[at] - target)) at = static_cast<int>(i);
  return at;
}
}  // namespace
bool VoicePanel::open(Context& c, int slot, bool backing) {
  const auto& h = c.session.song().harmony;
  if (h.draft.empty()) {
    c.flash = "Add a chord with Enter first · v adjusts its voices";
    return false;
  }
  original_ = {};
  recallIdea(original_, saveIdea(h, {}));
  stage_ = original_;
  baseline_ = soundingKeys(stage_);
  opts_ = {};
  if (h.draft.size() == 1) opts_.pins.clear();
  slot_ = slot < 0 ? std::min(1, static_cast<int>(h.draft.size()) - 1) : slot;
  voice_ = 0;
  backing_ = backing;
  undo_.clear();
  redo_.clear();
  playSlots_.clear();
  info_ = "g fits the draft · + − moves a voice by octave · ? all keys";
  update();
  return true;
}
void VoicePanel::close(Context& c) {
  c.session.stopSongPreview();
  undo_.clear();
  redo_.clear();
  playSlots_.clear();
}
bool VoicePanel::pinned(int i) const {
  return std::find(opts_.pins.begin(), opts_.pins.end(), i) != opts_.pins.end();
}
void VoicePanel::select(int slot, int voice) {
  slot_ = std::clamp(slot, 0, static_cast<int>(keys_.size()) - 1);
  voice_ = std::clamp(voice, 0, static_cast<int>(keys_[slot_].size()) - 1);
}
void VoicePanel::update() {
  voices_ = voiceDraft(stage_);
  keys_.clear();
  for (auto& v : voices_) keys_.push_back(v.pitches);
  select(slot_, voice_);
}
void VoicePanel::remember(std::vector<Step>& stack) {
  if (stack.size() == 48) stack.erase(stack.begin());
  stack.push_back({stage_.draft, slot_, voice_});
}
void VoicePanel::revert(Context& c, bool redo) {
  auto& stack = redo ? redo_ : undo_;
  if (stack.empty()) {
    c.flash = redo ? "No voicing to redo" : "No voicing to undo";
    return;
  }
  remember(redo ? undo_ : redo_);
  auto last = std::move(stack.back());
  stack.pop_back();
  stage_.draft = std::move(last.draft);
  slot_ = last.slot;
  voice_ = last.voice;
  update();
  info_ = redo ? "Restored voicing edit" : "Undid voicing edit";
  c.session.stopSongPreview();
}
void VoicePanel::commit(Context& c, Harmony next, std::string message, int focusKey) {
  if (stage_.draft == next.draft) {
    info_ = "Already at this voicing";
    return;
  }
  validateHarmony(next);
  remember(undo_);
  redo_.clear();
  stage_ = std::move(next);
  update();
  if (focusKey >= 0) voice_ = nearest(keys_[slot_], focusKey);
  info_ = std::move(message);
  c.session.stopSongPreview();
  if (autoHear_) hear(c, Preview::Chord);
}
void VoicePanel::fit(Context& c, bool all) {
  auto settings = opts_;
  if (!all) {
    settings.pins.clear();
    for (int i = 0; i < static_cast<int>(keys_.size()); ++i)
      if (i != slot_) settings.pins.push_back(i);
  }
  auto solution = leadVoices(stage_, settings);
  commit(c, withRegisters(stage_, solution),
         std::string(styles[static_cast<int>(settings.style)]) +
             (all ? " · fitted unpinned slots" : " · fitted one slot") + " · a hear change · A before");
}
void VoicePanel::move(Context& c, int direction, int kind) {
  auto plan = keys_;
  auto& notes = plan[slot_];
  int target = notes[voice_];
  if (kind == 0) {
    notes = liftKey(notes, voice_, direction);
    target += direction * 12;
  } else if (kind == 1) {
    for (auto& note : notes) note += direction * 12;
    target += direction * 12;
  } else {
    const int i = direction > 0 ? 0 : static_cast<int>(notes.size()) - 1;
    target = notes[i] + direction * 12;
    while (std::find(notes.begin(), notes.end(), target) != notes.end()) target += direction * 12;
    notes = liftKey(notes, i, (target - notes[i]) / 12);
  }
  const auto& original = keys_[slot_];
  if (opts_.keepTop && original.back() != notes.back()) throw std::invalid_argument("Top is locked · h releases it");
  if (opts_.keepBass && original.front() != notes.front())
    throw std::invalid_argument("Bass is locked · d releases it");
  if (notes.front() < opts_.low || notes.back() > opts_.high)
    throw std::invalid_argument("Outside the register · n and t adjust it");
  commit(c, withRegisters(stage_, plan), "Moved to " + noteName(target) + " · Ctrl+Z undoes", target);
}
void VoicePanel::hear(Context& c, Preview excerpt, bool original) {
  if (c.session.take() || c.session.followsClock()) {
    c.flash = "Finish recording and turn off F10 before previewing";
    return;
  }
  try {
    auto source = c.session.song();
    auto& h = source.harmony;
    const auto& listen = original ? original_ : stage_;
    h = withRegisters(listen, original ? baseline_ : keys_, true);
    auto all = std::move(h.draft);
    h.draft.clear();
    const auto count = static_cast<int>(all.size());
    playSlots_.clear();
    if (excerpt == Preview::Loop)
      for (int i = 0; i < count; ++i) playSlots_.push_back(i);
    else if (excerpt == Preview::Pair && count > 1) {
      if (slot_ == 0 && !opts_.loop)
        playSlots_ = {0, 1};
      else
        playSlots_ = {(slot_ + count - 1) % count, slot_};
    } else
      playSlots_ = {slot_};
    for (int i : playSlots_) h.draft.push_back(all[i]);
    if (excerpt == Preview::Note) {
      const int pitch = keys_[slot_][voice_];
      auto one = captureChord(h, std::span<const int>(&pitch, 1));
      one.rows = std::min(all[slot_].rows, source.rowsPerBeat);
      one.velocity = all[slot_].velocity;
      h.draft = {one};
    }
    int at = c.cursor.global(c.session);
    for (int i = 0; i < playSlots_.front(); ++i) at += all[i].rows;
    const bool playBacking = backing_ && excerpt != Preview::Note && at < c.session.song().totalRows();
    playStart_ = playBacking ? at : 0;
    hearingBase_ = original;
    auto temp = previewDraft(source, c.cursor.order, c.track);
    ensureChordInstrument(c);
    c.session.previewSong(temp, {playStart_, excerpt == Preview::Loop ? LoopMode::Song : LoopMode::Once},
                          playBacking ? c.track : -1);
    if (backing_ && !playBacking && excerpt != Preview::Note)
      c.flash = "Beyond arrangement · hearing only the instrument";
    if (excerpt != Preview::Note) {
      int need = 0;
      for (int i : playSlots_) need = std::max(need, playPolyphony(all[i], static_cast<int>(keys_[i].size())));
      const auto message = polyphony(c.session, c.track).warning(need);
      if (!message.empty()) c.flash = message;
    }
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}
VoicePanel::Action VoicePanel::handle(Context& c, const Event& e) {
  auto k = [&](char ch) { return e == key(ch); };
  auto toggle = [&](bool& value, std::string option) {
    value = !value;
    info_ = std::move(option) + (value ? " on" : " off");
  };
  try {
    if (e == Event::Escape) return Action::Cancel;
    if (e == Event::Return) {
      auto song = c.session.song();
      if (saveIdea(song.harmony, {}) != saveIdea(original_, {}))
        throw std::runtime_error("Draft changed · Esc and reopen to update");
      if (stage_.draft != original_.draft) {
        song.harmony.draft = stage_.draft;
        if (!change(c, std::move(song), "Chords · voice leading")) return Action::Stay;
        c.flash = "Updated draft · Ctrl+Z restores all voices";
      }
      return Action::Apply;
    }
    if (e == Event::CtrlZ || k('u') || e == Event::CtrlY)
      revert(c, e == Event::CtrlY);
    else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::Home || e == Event::End) {
      const auto here = keys_[slot_][voice_];
      const auto at = slot_;
      select(e == Event::Home  ? 0
             : e == Event::End ? kMaxDraftSlots
                               : slot_ + (e == Event::ArrowRight ? 1 : -1),
             voice_);
      if (at != slot_) voice_ = nearest(keys_[slot_], here);
    } else if (e == Event::ArrowUp || e == Event::ArrowDown)
      select(slot_, voice_ + (e == Event::ArrowUp ? 1 : -1));
    else if (k(' ') || k('a') || k('A') || k('z') || k('o') || k('O')) {
      hear(c,
           k(' ')             ? Preview::Chord
           : k('z')           ? Preview::Note
           : k('o') || k('O') ? Preview::Loop
                              : Preview::Pair,
           k('A') || k('O'));
    } else if (k('b')) {
      toggle(backing_, "Backing");
      c.session.stopSongPreview();
    } else if (k('g') || k('v'))
      fit(c, k('g'));
    else if (k('+') || k('=') || k('-') || e == kShiftUp || e == kShiftDown)
      move(c, k('-') || e == kShiftDown ? -1 : 1, 0);
    else if (e == Event::PageUp || e == Event::PageDown)
      move(c, e == Event::PageDown ? -1 : 1, 1);
    else if (k('[') || k(']'))
      move(c, k('[') ? -1 : 1, 2);
    else if (k('r') || k('R')) {
      if (k('R'))
        commit(c, original_, "Restored the original draft");
      else {
        auto plan = keys_;
        plan[slot_] = baseline_[slot_];
        auto copy = stage_;
        copy.draft[slot_] = original_.draft[slot_];
        commit(c, withRegisters(copy, plan), "Restored this slot");
      }
    } else if (k('f') || k('x') || k('X')) {
      auto copy = stage_;
      if (k('f'))
        copy.draft[slot_] = setRegisters(stage_, copy.draft[slot_], keys_[slot_]);
      else if (k('x'))
        copy.draft[slot_].octaves.clear();
      else
        for (auto& chord : copy.draft) chord.octaves.clear();
      commit(c, std::move(copy),
             k('f') ? "Fixed these octave positions" : "Released octave choices · Smooth may move following chords");
    } else if (e == Event::Tab || e == Event::TabReverse) {
      opts_.style = static_cast<LeadStyle>((static_cast<int>(opts_.style) + (e == Event::Tab ? 1 : 2)) % 3);
      info_ = opts_.style == LeadStyle::Open      ? "Open · leave room above the bass · g fits all"
              : opts_.style == LeadStyle::Compact ? "Compact · bring notes closer together · g fits all"
                                                  : "Flow · minimize jumps between chords · g fits all";
    } else if (k('l')) {
      if (pinned(slot_))
        std::erase(opts_.pins, slot_);
      else
        opts_.pins.push_back(slot_);
      info_ = pinned(slot_) ? "Pinned for whole-draft fits · manual moves still work" : "Unpinned for whole-draft fits";
    } else if (k('w'))
      toggle(opts_.loop, "Include last → first in fit");
    else if (k('h'))
      toggle(opts_.keepTop, "Keep top line");
    else if (k('d'))
      toggle(opts_.keepBass, "Keep bass line");
    else if (k('m'))
      toggle(autoHear_, "Hear on edit");
    else if (k('n') || k('t')) {
      bool low = k('n');
      promptNumber(
          c, low ? "Lowest MIDI key" : "Highest MIDI key", low ? opts_.low : opts_.high, low ? 0 : opts_.low,
          low ? opts_.high : 127,
          [this, low](Context&, double x) {
            (low ? opts_.low : opts_.high) = static_cast<int>(x);
            info_ = "New range · g fits the unpinned slots";
          },
          true);
    } else if (e == Event::F4) {
      int need = 0;
      for (std::size_t i = 0; i < keys_.size(); ++i)
        need = std::max(need, playPolyphony(stage_.draft[i], static_cast<int>(keys_[i].size())));
      ensureChordInstrument(c);
      fitVoices(c.session, c.track, need);
      c.flash = polyphony(c.session, c.track).warning(need);
      if (c.flash.empty()) c.flash = "Instrument fits the draft";
    } else if (k('?') || k('p'))
      return Action::Pass;
    else
      c.flash = "Enter to keep voicings · Esc to cancel";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return Action::Stay;
}
Hints VoicePanel::hints() const {
  return {{"Tab", "Style"},
          {"g", "Fit draft"},
          {"v", "Fit slot"},
          {"+ −", "Octave"},
          {"a A", "Pair / before"},
          {"⏎", "Apply"},
          {"Esc", "Cancel"},
          {"←→", "Chord"},
          {"↑↓", "Voice"},
          {"z", "Hear voice"},
          {"Spc", "Chord"},
          {"o O", "Loop / before"},
          {"b", "Backing"},
          {"F8", "Stop"},
          {"l", "Pin in draft fit"},
          {"h", "Keep top"},
          {"d", "Keep bass"},
          {"w", "Loop seam"},
          {"n t", "Low / high key"},
          {"[ ]", "Rotate"},
          {"PgUp PgDn", "Shift chord"},
          {"^Z ^Y", "Undo / redo"},
          {"r R", "Restore slot / all"},
          {"f", "Freeze slot"},
          {"x X", "Release slot / all"},
          {"m", "Hear edits"},
          {"F4", "Fit instrument"},
          {"?", "Guide"}};
}

Element VoicePanel::map(Context& c, int live) {
  const int slots = static_cast<int>(keys_.size());
  const int visible = std::min(slots, std::clamp((c.width - 2) / 13, 1, 14));
  const int first = std::clamp(slot_ - visible / 2, 0, slots - visible);
  const int column = std::clamp((c.width - 2) / visible, 8, 40);
  const int width = column * visible;
  const int rows = std::clamp(c.height - 13, 5, 48);
  const int height = rows * 4;
  int low = 127, high = 0;
  Elements titles;
  for (int i = first; i < first + visible; ++i) {
    const auto& notes = keys_[i];
    low = std::min(low, notes.front());
    high = std::max(high, notes.back());
    const bool current = i == slot_, pinnedSlot = pinned(i);
    const auto ink = i == live    ? palette::green
                     : current    ? palette::accent
                     : pinnedSlot ? palette::lilac
                                  : palette::text;
    auto label = std::string(i == live                         ? "▶"
                             : pinnedSlot                      ? "◆"
                             : stage_.draft[i].octaves.empty() ? " "
                                                               : "·") +
                 padded(i + 1) + " " + voices_[i].name;
    auto heading = hbox({filler(), text(ion::ui::fit(label, column - 1)) | bold, filler()}) |
                   size(WIDTH, EQUAL, column) | color(current ? palette::bg : ink) |
                   bgcolor(current ? ink : palette::raised);
    titles.push_back(c.item(std::move(heading), [this, i](Context&) { select(i, voice_); }, {}, key(' ')));
  }
  low -= 2;
  high += 2;
  auto x = [=](int i) { return column + 2 * column * (i - first); };
  auto y = [=](int pitch) {
    return std::clamp(1 + static_cast<int>(std::lround((height - 3.) * (high - pitch) / (high - low))), 0, height - 1);
  };
  Canvas chart(2 * width, height);
  for (int pitch = 0; pitch <= high; pitch += 12) {
    if (pitch < low) continue;
    for (int j = 0; j < 2 * width; j += 4) chart.DrawPoint(j, y(pitch), true, palette::borderSubtle);
  }
  for (int i = first; i < first + visible; ++i) {
    const auto guide = i == slot_ ? palette::border : palette::borderSubtle;
    for (int j = 0; j < height; j += 4) chart.DrawPoint(x(i), j, true, guide);
    if (i == first) continue;
    const auto& left = keys_[i - 1];
    const auto& right = keys_[i];
    for (const auto& path : movement(left, right).links) {
      if (path.from < 0 || path.to < 0) continue;
      const auto a = left[path.from], b = right[path.to];
      const bool focus = (i - 1 == slot_ && voice_ == path.from) || (i == slot_ && voice_ == path.to);
      const auto ink = focus                 ? palette::accent
                       : a == b              ? palette::green
                       : std::abs(a - b) > 5 ? palette::lilac
                                             : palette::value;
      chart.DrawPointLine(x(i - 1), y(a), x(i), y(b), ink);
    }
  }
  for (int i = first; i < first + visible; ++i) {
    std::array<int, 48> label{};
    label.fill(-1);
    for (int note : keys_[i]) {
      chart.DrawPointCircleFilled(x(i), y(note), 1, i == slot_ ? palette::accent : palette::text);
      auto& current = label[y(note) / 4];
      if (current < 0 || (i == slot_ && note == keys_[slot_][voice_])) current = note;
    }
    for (int note : label)
      if (note >= 0) {
        const bool focus = i == slot_ && note == keys_[slot_][voice_];
        auto word = noteName(note);
        if (focus) {
          chart.DrawText(x(i) - 2, y(note), " " + word + " ", [](auto& p) {
            p.background_color = palette::accent;
            p.foreground_color = palette::bg;
            p.bold = true;
          });
        } else if (column >= 11)
          chart.DrawText(x(i) + 2, y(note), word, i == slot_ ? palette::text : palette::dim);
      }
  }
  Hit hit;
  hit.at = [this, first, column, visible, y](Context&, int col, int row) {
    auto i = first + std::clamp(col / column, 0, visible - 1);
    int best = 0;
    int gap = 100000;
    for (int j = 0; j < static_cast<int>(keys_[i].size()); ++j) {
      int d = std::abs(y(keys_[i][j]) - 4 * row - 1);
      if (d < gap) {
        best = j;
        gap = d;
      }
    }
    select(i, best);
  };
  hit.open = key(' ');
  auto plot = c.hit(canvas(std::move(chart)), std::move(hit));
  return vbox({hbox(std::move(titles)), plot}) | hcenter;
}
Element VoicePanel::render(Context& c) {
  const auto& tr = c.module.transport();
  const auto count = static_cast<int>(keys_.size());
  const auto& here = keys_[slot_];
  const bool running = tr.playing.load() && tr.preview.load();
  int live = -1;
  if (running) {
    int position = tr.global.load() - playStart_;
    for (int i : playSlots_) {
      if (position >= 0 && position < stage_.draft[i].rows) {
        live = i;
        break;
      }
      position -= stage_.draft[i].rows;
    }
  }
  auto button = [&](char k, std::string label, Color ink, bool filled = false) {
    return c.button(badge(std::move(label), ink, filled), key(k));
  };
  auto option = [&](char k, std::string label, bool enabled) {
    return button(k, std::string(1, k) + " " + label, enabled ? palette::green : palette::dim, enabled);
  };
  int changed = 0;
  for (int i = 0; i < count; ++i) changed += stage_.draft[i] != original_.draft[i];
  const auto before = travel(baseline_, opts_.loop), after = travel(keys_, opts_.loop);
  const auto status = running   ? (hearingBase_ ? "▶ BEFORE" : "▶ EDIT")
                      : changed ? std::to_string(changed) + " edits"
                                : "Draft";
  Elements body{
      hbox({badge("VOICE LEADING", palette::lilac), badge(status, running ? palette::green : palette::value, false),
            filler(), text(" Travel ") | color(palette::dim),
            text(std::to_string(before) + " → " + std::to_string(after) + " st ") |
                color(after < before   ? palette::green
                      : after > before ? palette::lilac
                                       : palette::text),
            c.button(badge(std::string("Tab ") + styles[static_cast<int>(opts_.style)], palette::accent), Event::Tab),
            button('g', "g Fit draft", palette::green)}),
      hbox({option('l', "Pin", pinned(slot_)), option('h', "Top", opts_.keepTop), option('d', "Bass", opts_.keepBass),
            option('w', "Loop", opts_.loop), option('b', "Backing", backing_), filler(),
            button('n', "n " + noteName(opts_.low), palette::text),
            button('t', "t " + noteName(opts_.high), palette::text)}),
      map(c, live)};
  body.push_back(hbox({text("  ━ same key ") | color(palette::green), text(" ━ step ") | color(palette::value),
                       text(" ━ over 5 st ") | color(palette::lilac), text(" ━ selected ") | color(palette::accent),
                       filler(), text("◆ pinned   · fixed ") | color(palette::dim)}));
  body.push_back(separator() | color(palette::borderSubtle));
  auto label = std::to_string(slot_ + 1) + "/" + std::to_string(count) + "  " + voices_[slot_].name;
  const int show = std::clamp((c.width - 27) / 6, 1, static_cast<int>(here.size()));
  const int first = std::clamp(voice_ - show / 2, 0, static_cast<int>(here.size()) - show);
  Elements strip{badge(ion::ui::fit(label, 22), palette::value, false), filler()};
  if (first > 0) strip.push_back(text("‹"));
  for (int i = first; i < first + show; ++i)
    strip.push_back(c.item(
        badge(noteName(here[i]), i == voice_ ? palette::accent : palette::text, i == voice_),
        [this, i](Context&) { voice_ = i; }, {}, key('z')));
  if (first + show < static_cast<int>(here.size())) strip.push_back(text("›"));
  body.push_back(hbox(std::move(strip)));
  const int prior = slot_ > 0 ? slot_ - 1 : opts_.loop && count > 1 ? count - 1 : -1;
  if (prior >= 0) {
    const auto m = movement(keys_[prior], here);
    std::string incoming = "enters";
    for (auto pair : m.links)
      if (pair.to == voice_ && pair.from >= 0) {
        const int note = keys_[prior][pair.from];
        const int dist = here[voice_] - note;
        incoming = noteName(note) + " → " + noteName(here[voice_]) +
                   (dist == 0 ? " stays" : (dist > 0 ? " +" : " ") + std::to_string(dist) + " st");
      }
    body.push_back(hbox({text("  " + padded(prior + 1) + " → " + padded(slot_ + 1) + "  ") | color(palette::dim),
                         text(std::to_string(m.common) + " shared   ") | color(palette::green),
                         text("Largest " + std::to_string(m.largest) + " st   ") | color(palette::lilac),
                         text(incoming) | bold | color(palette::accent)}));
  } else
    body.push_back(
        text("  Voice " + std::to_string(voice_ + 1) + " · " + noteName(here[voice_]) + " · no previous chord") |
        color(palette::accent));
  body.push_back(filler());
  body.push_back(text(" " + ion::ui::fit(info_, c.width - 2)) | color(palette::dim));
  body.push_back(hbox({button('z', "z Voice", palette::accent), button(' ', "Space Chord", palette::value),
                       button('a', "a Pair", palette::value), button('o', "o Loop", palette::value), filler(),
                       c.button(badge("Enter Keep", palette::green, false), Event::Return),
                       c.button(badge("Esc Exit", palette::dim, false), Event::Escape)}));
  return vbox(std::move(body));
}
}  // namespace ion::ui
