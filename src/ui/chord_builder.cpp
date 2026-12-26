#include "ui/chord_builder.h"

#include <algorithm>

#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
Element centered(std::string s, int w, Color color) {
  return hbox({filler(), text(fit(s, w)) | ftxui::color(color), filler()}) | size(WIDTH, EQUAL, w);
}
}  // namespace

void ChordBuilder::open(const Harmony& h, const Chord& start) {
  original_ = start;
  cursor_ = chordIntervals(h, start).back();
  history_.clear();
}

ChordBuilder::Action ChordBuilder::handle(Context& ctx, const Event& e, Chord& choice) {
  const auto& h = ctx.session.song().harmony;
  auto key = [&](char k) { return e == Event::Character(k); };
  if (e == Event::Escape) return Action::Cancel;
  if (e == Event::Return) return Action::Accept;
  if (key(' ') || key('z')) return Action::Preview;
  if (key('o')) return Action::Compare;
  if (key('p') || key('q') || key('w') || key('?') || key('b') || e == Event::F4 ||
      (e.is_character() && e.character().size() == 1 &&
       std::string("SACDUEBTIONMRLF").find(e.character()[0]) != std::string::npos))
    return Action::Pass;
  auto notes = chordIntervals(h, choice);
  if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::ArrowUp || e == Event::ArrowDown) {
    cursor_ = std::clamp(cursor_ + (e == Event::ArrowLeft    ? -1
                                    : e == Event::ArrowRight ? 1
                                    : e == Event::ArrowUp    ? -12
                                                             : 12),
                         0, 36);
    return Action::Handled;
  }
  if (e == Event::Home || e == Event::End) {
    cursor_ = e == Event::Home ? 0 : 36;
    return Action::Handled;
  }
  if (e == Event::Tab || e == Event::TabReverse) {
    if (e == Event::Tab) {
      auto it = std::upper_bound(notes.begin(), notes.end(), cursor_);
      cursor_ = it == notes.end() ? notes.front() : *it;
    } else {
      auto it = std::lower_bound(notes.begin(), notes.end(), cursor_);
      cursor_ = it == notes.begin() ? notes.back() : *std::prev(it);
    }
    return Action::Handled;
  }
  if (e == Event::Backspace) {
    if (history_.empty()) return Action::Handled;
    choice = std::move(history_.back().chord);
    cursor_ = history_.back().cursor;
    history_.pop_back();
    return Action::Preview;
  }
  auto candidate = choice;
  int next = cursor_;
  try {
    if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '7') {
      next = tonePads(h, choice)[e.character()[0] - '1'];
      candidate = editTone(h, choice, ToneAction::Toggle, next);
    } else if (key('a') || key('x') || e == Event::Delete || e == Event::Insert) {
      const auto action = e == Event::Insert ? ToneAction::Add : key('a') ? ToneAction::Toggle : ToneAction::Remove;
      candidate = editTone(h, choice, action, cursor_);
    } else if (e == kShiftLeft || e == kShiftRight || e == kShiftUp || e == kShiftDown) {
      next = cursor_ + (e == kShiftLeft ? -1 : e == kShiftRight ? 1 : e == kShiftUp ? -12 : 12);
      candidate = editTone(h, choice, ToneAction::Move, cursor_, next);
    } else if (key('+') || key('-')) {
      if (!std::binary_search(notes.begin(), notes.end(), cursor_))
        throw std::invalid_argument("Select a filled cell · Tab jumps to a tone");
      next = cursor_ + (key('+') ? 12 : -12);
      candidate = editTone(h, choice, ToneAction::Add, next);
    } else if (key('s')) {
      const auto bass = tonePitch(h, choice, cursor_);
      candidate.bass = candidate.bass == bass ? -1 : bass;
    } else if (key('i')) {
      int count = static_cast<int>(notes.size());
      if (candidate.voicing == "shell") count = std::min(3, count);
      if (candidate.voicing == "rootless" && count > 1 && notes.front() == 0) --count;
      candidate.inversion = (candidate.inversion + 1) % count;
    } else if (key('v')) {
      const auto all = voicings();
      auto index = std::find(all.begin(), all.end(), choice.voicing) - all.begin();
      candidate.voicing = all[(index + 1) % all.size()];
    } else if (key('r')) {
      candidate = original_;
      next = chordIntervals(h, original_).back();
    } else
      return Action::Handled;
    if (candidate.bass != choice.bass || candidate.inversion != choice.inversion || candidate.voicing != choice.voicing)
      if (!key('r')) candidate.octaves.clear();
    // Going back to the exact starting notes should also restore a relative
    // in-key stack instead of locking the palette to that one quality.
    if (chordIntervals(h, candidate) == chordIntervals(h, original_)) {
      candidate.quality = original_.quality;
      candidate.custom = original_.custom;
    }
    if (candidate != choice) {
      if (history_.size() == 96) history_.erase(history_.begin());
      history_.push_back({choice, cursor_});
      choice = std::move(candidate);
    }
    cursor_ = next;
    return Action::Preview;
  } catch (const std::exception& ex) {
    ctx.flash = ex.what();
    return Action::Handled;
  }
}

Hints ChordBuilder::hints() const {
  return {{"1–7", "Tones"},
          {"a", "Toggle"},
          {"Spc", "Hear"},
          {"o", "Original"},
          {"⏎", "Keep"},
          {"Esc", "Cancel"},
          {"↑↓ ←→", "Choose a cell"},
          {"Tab", "Next active tone"},
          {"Shift ← →", "Move a tone by semitone"},
          {"Shift ↑ ↓", "Move a tone one row of the grid"},
          {"x", "Remove tone"},
          {"+", "Double one octave above"},
          {"-", "Double one octave below"},
          {"v", "Cycle spacing"},
          {"i", "Next inversion"},
          {"s", "Toggle slash bass"},
          {"b", "Toggle song backing"},
          {"Backspace", "Undo builder change"},
          {"r", "Reset to original"},
          {"F4", "Fit voices on strip"}};
}

Element ChordBuilder::render(Context& c, const Chord& choice, const Voiced& sounded, const Voiced& original,
                             Element backing) {
  const auto& h = c.session.song().harmony;
  const auto notes = chordIntervals(h, choice);
  const auto pads = tonePads(h, choice);
  auto active = [&](int offset) { return std::binary_search(notes.begin(), notes.end(), offset); };
  const auto on = palette::accent;
  const int w = std::max(24, c.width);
  const bool compact = c.height < 22;
  const bool wide = w >= 93;
  const auto pc = toneName(h, choice, 0);
  auto toneNames = std::string{};
  for (int n : sounded.pitches) toneNames += (toneNames.empty() ? "" : " ") + noteName(n);
  const auto warning =
      polyphony(c.session, c.track).warning(playPolyphony(choice, static_cast<int>(sounded.pitches.size())));
  auto top =
      hbox({badge(fit(sounded.name, 18), palette::lilac), text(" " + fit(toneNames, w - 39)) | color(palette::value),
            filler(), c.button(badge("o Original", palette::dim, false), Event::Character('o')), text(" "),
            std::move(backing)});
  const int keyWidth = std::max(3, (w - 1) / 7 - 1);
  Elements cards;
  for (int i = 0; i < 7; ++i) {
    int offset = pads[i];
    auto label = i == 0 ? "Root" : std::to_string(i * 2 + 1) + (i == 1 ? "rd" : "th");
    const bool filled = active(offset);
    auto button = vbox({centered(std::to_string(i + 1) + " " + label, keyWidth, filled ? palette::bg : palette::dim),
                        centered(std::string(filled ? "● " : "+ ") + toneName(h, choice, offset), keyWidth,
                                 filled ? palette::bg : palette::value) |
                            bold}) |
                  bgcolor(filled ? palette::lilac : palette::raised);
    cards.push_back(c.button(button, Event::Character(static_cast<char>('1' + i))));
    cards.push_back(text(" "));
  }
  int gap = w >= 70 ? 1 : 0;
  int cell = std::max(1, (w - 6) / 13 - gap);
  Elements rows;
  for (int band = 0; band < 3; ++band) {
    int root = band * 12;
    Elements keys = {text(band == 0 ? "  0 " : band == 1 ? "+12 " : "+24 ") | color(palette::dim)};
    for (int offset = root; offset < root + 12 + (band == 2); ++offset) {
      const bool filled = active(offset), selected = offset == cursor_;
      auto label = toneName(h, choice, offset);
      auto ink = (filled || selected) ? palette::bg : toneInScale(h, choice, offset) ? palette::value : palette::dim;
      auto bg = selected ? on : filled ? palette::lilac : palette::raised;
      Elements key;
      if (!compact) key.push_back(centered(std::string(toneFor(offset).label), cell, ink));
      std::string tag = selected ? (filled ? "◆" : "◇") : filled ? "●" : " ";
      key.push_back(centered(tag + label, cell, ink) | bold);
      auto element = vbox(key) | bgcolor(bg);
      keys.push_back(c.button(element, Event::Character('a'), [this, offset](Context&) { cursor_ = offset; }));
      if (gap) keys.push_back(text(" "));
    }
    rows.push_back(hbox(keys));
    if (!compact && band != 2) rows.push_back(text(""));
  }
  auto tone = toneFor(cursor_);
  auto info = hbox({badge(std::string(active(cursor_) ? "◆ " : "◇ ") + toneName(h, choice, cursor_), on),
                    text(" " + std::string(tone.label) + "  ") | color(palette::lilac),
                    text(fit(std::string(tone.feel), w - 36)) | color(palette::text), filler(),
                    text(toneInScale(h, choice, cursor_) ? " in scale " : " outside scale ") |
                        color(toneInScale(h, choice, cursor_) ? palette::green : palette::dim)});
  const auto title = "Tones from " + pc + " · " + std::to_string(notes.size()) + "/12";
  auto legend = wide ? "  ◆ cursor   ● included   + click to toggle" : "   ● included";
  auto grid = pane(fit(title + legend, w - 5), vbox(rows), true);
  auto tool = [&](char k, std::string label) {
    return c.button(badge(std::string(1, k) + " " + label, palette::value, false), Event::Character(k));
  };
  Elements footer = {tool('i', "Inv " + std::to_string(choice.inversion)),
                     text(" "),
                     tool('v', choice.voicing),
                     text(" "),
                     tool('s', "Bass " + (choice.bass < 0 ? std::string("auto") : pitchClass(choice.bass))),
                     filler()};
  if (w >= 76) footer.push_back(tool('r', "Reset"));
  footer.push_back(c.button(badge("Enter Keep", palette::lilac, false), Event::Return));
  Elements body = {studioBar(c, "CHORD BUILDER"),
                   top,
                   text(" 1–7  Toggle tones from " + scaleNote(h, 1) + " " + std::string(scaleFor(h.scale).label)) |
                       color(palette::dim),
                   hbox(cards),
                   grid,
                   info};
  if (c.height >= 24 && c.width >= 70)
    body.push_back(text(" Tab  Next tone     Shift + arrows  Move tone     + / −  Double") | color(palette::dim));
  if (c.height >= 24) {
    std::string pitches;
    for (int n : original.pitches) pitches += " " + noteName(n);
    body.push_back(c.button(hbox({badge("o Original", palette::dim, false),
                                  text(" " + fit(original.name, 18) + " ") | color(palette::lilac),
                                  text(fit(pitches, w - 34)) | color(palette::text), filler()}),
                            Event::Character('o')));
  }
  if (c.height >= 31 && w >= 60)
    body.push_back(pane("Voicing", pitchView(sounded.pitches, original.pitches, w - 2), false));
  body.push_back(filler());
  if (!warning.empty())
    body.push_back(c.button(text(" " + warning) | color(palette::record), Event::F4));
  else if (c.height >= 22)
    body.push_back(text(" " + std::to_string(sounded.pitches.size()) + " sounding · " +
                        std::string(engineLabel(c.session.track(c.track).engine)) + "   Backspace undoes a change") |
                   color(palette::dim));
  body.push_back(hbox(footer));
  return vbox(body);
}
}  // namespace ion::ui
