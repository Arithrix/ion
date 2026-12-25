#include "ui/chord_finder.h"

#include <algorithm>
#include <cmath>

#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "studio/tones.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
const char* groups[]{"Any", "Simple 2–3", "Color 4", "Rich 5+", "Airy", "Tense"};
constexpr int groupCount = static_cast<int>(ChordColor::Count);
static_assert(std::size(groups) == groupCount);
int wrap(int value, int count) {
  return (value % count + count) % count;
}
std::string note(int pc) {
  return pc < 0 ? "—" : pitchClass(pc);
}
int currentLimit(const Context& c) {
  if (c.session.track(c.track).engine == EngineType::None) return 8;
  return polyphony(c.session, c.track).current;
}
}  // namespace

void ChordFinder::open(Context& c, const Chord& start, int slot) {
  filter_ = {};
  fit_ = false;
  start_ = start;
  pitch_ = c.session.song().harmony.key;
  version_.reset();
  results_.clear();
  sync(c, slot);
}
void ChordFinder::leave(Context& c) {
  if (token_) c.session.captureInput(false);
  token_ = 0;
  mode_ = ListenTo::Off;
  version_.reset();
  results_.clear();
}
const Chord* ChordFinder::selected() const {
  return results_.empty() ? nullptr : &results_[index_].chord;
}
void ChordFinder::sync(Context& c, int slot) {
  const bool change = version_ != c.session.songVersion() || slot != slot_;
  if (change) {
    slot_ = slot;
    version_ = c.session.songVersion();
    auto& h = version_->harmony;
    anchor_.clear();
    const int position = slot < 0 ? static_cast<int>(h.draft.size()) : std::min(slot, static_cast<int>(h.draft.size()));
    if (h.smooth && position > 0) anchor_ = voiceDraft(h).at(position - 1).pitches;
  }
  if (change || (fit_ && currentLimit(c) != filter_.maxVoices)) refresh(c, true);
}
void ChordFinder::refresh(Context& c, bool preserve) {
  filter_.maxVoices = fit_ ? currentLimit(c) : 0;
  auto next = findChords(c.session.song().harmony, filter_, start_, anchor_);
  int chosen = 0;
  if (preserve && selected()) {
    const auto& prior = results_[index_];
    for (int i = 0; i < static_cast<int>(next.size()); ++i)
      if (next[i].root == prior.root && next[i].chord.quality == prior.chord.quality) {
        chosen = i;
        break;
      }
  }
  index_ = chosen;
  results_ = std::move(next);
}
void ChordFinder::keep(Context& c, std::span<const int> notes) {
  if (notes.empty()) {
    c.flash = "No pitched keys down at the start of this row";
    return;
  }
  filter_.keep.reset();
  for (int n : notes) {
    pitch_ = n % 12;
    filter_.keep.set(pitch_);
    filter_.avoid.reset(pitch_);
  }
  refresh(c);
}
void ChordFinder::setMode(Context& c, ListenTo next) {
  mode_ = next;
  held_.reset();
  group_.reset();
  channel_ = c.session.track(c.track).channel;
  token_ = c.session.captureInput(next != ListenTo::Off);
  c.flash = next == ListenTo::Off ? "MIDI filter off · notes kept"
                                  : "Listening on channel " + std::to_string(channel_ + 1) + " · g changes mode";
}
void ChordFinder::tick(Context& c) {
  if (!listening()) return;
  if (c.session.track(c.track).channel != channel_) setMode(c, mode_);
  bool changed = false;
  while (auto echo = c.module.popInput()) {
    if (echo->token != token_ || echo->msg.channel() != channel_) continue;
    const auto m = echo->msg;
    if (m.type() == 0x90 && m.data2) {
      if (held_.none()) group_.reset();
      held_.set(m.data1);
      group_.set(m.data1);
      changed = true;
    } else if (m.type() == 0x80 || (m.type() == 0x90 && !m.data2))
      held_.reset(m.data1);
    else if (m.type() == 0xb0 && (m.data1 == 120 || m.data1 == 123))
      held_.reset();
  }
  if (!changed) return;
  std::vector<int> notes;
  for (int i = 0; i < 128; ++i)
    if (group_[i]) notes.push_back(i);
  if (mode_ == ListenTo::Keep)
    keep(c, notes);
  else {
    if (mode_ == ListenTo::High) {
      filter_.top = -1;
      filter_.topMidi = notes.back();
      pitch_ = notes.back() % 12;
    } else {
      filter_.bass = notes.front() % 12;
      pitch_ = filter_.bass;
    }
    filter_.avoid.reset(pitch_);
    refresh(c, true);
  }
}

ChordFinder::Action ChordFinder::handle(Context& c, const Event& e) {
  auto key = [&](char k) { return e == Event::Character(k); };
  const int count = static_cast<int>(results_.size());
  auto selectedAction = [&](Action a) {
    if (!selected()) {
      c.flash = "No matches · k widens the search · c resets";
      return Action::Handled;
    }
    return a;
  };
  if (e == Event::Escape) return Action::Cancel;
  if (e == Event::Return) return selectedAction(Action::Accept);
  if (e == Event::F4) return selectedAction(Action::Fit);
  if (key('*')) return selectedAction(Action::Pin);
  if (key('z') || key(' ')) return selectedAction(Action::Preview);
  if (key('o')) return Action::Original;
  if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::PageUp || e == Event::PageDown || e == Event::Home ||
      e == Event::End) {
    const int move = e == Event::ArrowUp     ? -1
                     : e == Event::ArrowDown ? 1
                     : e == Event::PageUp    ? -8
                     : e == Event::PageDown  ? 8
                     : e == Event::Home      ? -count
                                             : count;
    index_ = std::clamp(index_ + move, 0, std::max(0, count - 1));
    return selectedAction(Action::Preview);
  }
  if (e == Event::ArrowLeft || e == Event::ArrowRight) {
    pitch_ = wrap(pitch_ + (e == Event::ArrowRight ? 1 : -1), 12);
    return Action::Handled;
  }
  if (key('g')) {
    setMode(c, static_cast<ListenTo>((static_cast<int>(mode_) + 1) % 4));
    return Action::Handled;
  }
  if (key('Y')) {
    c.cursor.sync(c.session);
    try {
      keep(c, trackerKeysAt(c.session, c.cursor.global(c.session)));
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
    return Action::Handled;
  }
  if (key('y')) {
    keep(c, voiceChord(c.session.song().harmony, start_, anchor_).pitches);
    return Action::Handled;
  }
  if (key('/') || key('n')) {
    prompt(c, "Search sounds or names · e.g. velvet or maj9 · ^U clears", filter_.text,
           [this](Context& ctx, const std::string& text) {
             if (text.size() > 128) {
               ctx.flash = "Search up to 128 bytes";
               return;
             }
             filter_.text = text;
             refresh(ctx);
           });
    return Action::Handled;
  }
  if (key('T')) {
    promptNumber(
        c, "Highest note · MIDI number · 60 = C3", filter_.topMidi < 0 ? 60 : filter_.topMidi, 0, 127,
        [this](Context& ctx, double v) {
          filter_.top = -1;
          filter_.topMidi = static_cast<int>(v);
          pitch_ = filter_.topMidi % 12;
          filter_.avoid.reset(pitch_);
          refresh(ctx, true);
        },
        true);
    return Action::Handled;
  }
  bool preserve = true;
  auto toggle = [&](int& pc) {
    pc = pc == pitch_ ? -1 : pitch_;
    if (pc >= 0) filter_.avoid.reset(pc);
  };
  if (key('c') || e == Event::Backspace) {
    filter_ = {};
    fit_ = false;
    preserve = false;
    pitch_ = c.session.song().harmony.key;
  } else if (key('k'))
    filter_.inKey = !filter_.inKey;
  else if (e == Event::Tab || e == Event::TabReverse) {
    filter_.color =
        static_cast<ChordColor>(wrap(static_cast<int>(filter_.color) + (e == Event::Tab ? 1 : -1), groupCount));
    preserve = false;
  } else if (key('t')) {
    if (filter_.topMidi >= 0) {
      filter_.top = filter_.topMidi % 12;
      filter_.topMidi = -1;
    }
    toggle(filter_.top);
  } else if (key('s'))
    toggle(filter_.bass);
  else if (key('r'))
    toggle(filter_.root);
  else if (key('0'))
    filter_.root = -1;
  else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '7') {
    const auto& h = c.session.song().harmony;
    pitch_ = (h.key + scaleFor(h.scale).steps[e.character()[0] - '1']) % 12;
    filter_.root = pitch_;
  } else if (key('x') || key('+') || key('-')) {
    auto& keep = filter_.keep;
    auto& avoid = filter_.avoid;
    bool wanted = key('+') ? !keep[pitch_] : key('x') && !keep[pitch_] && !avoid[pitch_];
    bool excluded = key('-') ? !avoid[pitch_] : key('x') && keep[pitch_];
    keep.set(pitch_, wanted);
    avoid.set(pitch_, excluded);
    if (excluded) {
      if (filter_.top == pitch_) filter_.top = -1;
      if (filter_.topMidi >= 0 && filter_.topMidi % 12 == pitch_) filter_.topMidi = -1;
      if (filter_.bass == pitch_) filter_.bass = -1;
    }
  } else if (key('l')) {
    fit_ = !fit_;
    if (fit_ && !currentLimit(c)) {
      fit_ = false;
      c.flash = "Select a pitched instrument for voice limits";
    }
  } else if (key('v') || key('[') || key(']')) {
    const auto list = voicings();
    int id = 0;
    for (std::size_t i = 0; i < list.size(); ++i)
      if (list[i] == filter_.spacing) id = static_cast<int>(i) + 1;
    id = wrap(id + (key('[') ? -1 : 1), static_cast<int>(list.size()) + 1);
    filter_.spacing = id ? list[id - 1] : "auto";
  } else if (key('?') || key('q') || key('p') || key('b') ||
             (e.is_character() && e.character().size() == 1 &&
              std::string("SACDUEBIONMRLF").find(e.character()[0]) != std::string::npos)) {
    if (key('p')) held_.reset();
    return Action::Pass;
  } else
    return Action::Handled;
  refresh(c, preserve);
  return Action::Handled;
}
Hints ChordFinder::hints() const {
  return {{"↑↓", "Hear"},
          {"Tab", "Color"},
          {"Spc", "Replay"},
          {"⏎", "Choose"},
          {"g", "MIDI"},
          {"Esc", "Cancel"},
          {"←→", "Note"},
          {"x", "Keep / avoid / clear"},
          {"t", "Highest note"},
          {"s", "Bass note"},
          {"r", "Root note"},
          {"1–7", "Root degree"},
          {"0", "Any root"},
          {"T", "Exact highest MIDI note"},
          {"k", "In key or chromatic"},
          {"l", "Fit current voice limit"},
          {"v", "Spacing"},
          {"o", "Hear original"},
          {"/", "Search by sound or name"},
          {"Y", "Use held tracker notes"},
          {"y", "Use palette notes"},
          {"b", "Backing"},
          {"*", "Pin result"},
          {"F4", "Fit instrument voices"},
          {"c", "Clear filters"}};
}

Element ChordFinder::render(Context& c, Element backing) {
  const auto& h = c.session.song().harmony;
  const auto& f = filter_;
  const auto pcForTop = f.topMidi < 0 ? f.top : f.topMidi % 12;
  const bool compact = c.width < 80;
  const int w = std::clamp(c.width * 2 / 5, 22, 58);
  auto btn = [&](std::string str, char k, Color ink = palette::dim, bool on = false) {
    return c.button(badge(str, ink, on), Event::Character(k));
  };
  auto lead = hbox(
      {text(" " + scaleNote(h, 1) + " " + fit(std::string(scaleFor(h.scale).label), compact ? 10 : 16) + " ") | bold |
           color(palette::text),
       btn(f.inKey ? "k In key" : "k All 12", 'k', palette::lilac, f.inKey), filler(),
       btn("r Root " + note(f.root), 'r', palette::value), btn("s Bass " + note(f.bass), 's', palette::value),
       btn("t Top " + (f.topMidi < 0 ? note(f.top) : noteName(f.topMidi)), 't', palette::value), filler(), backing});
  Elements colors = {text(" Tab ") | color(palette::dim)};
  for (int i = 0; i < groupCount; ++i) {
    const bool selected = i == static_cast<int>(f.color);
    const std::string label = std::string(selected ? "● " : "") + groups[i];
    auto button = badge(label, selected ? palette::accent : palette::dim, selected);
    colors.push_back(c.button(std::move(button), Event::Tab, [this, i](Context&) {
      filter_.color = static_cast<ChordColor>(wrap(i - 1, groupCount));
    }));
  }
  colors.push_back(filler());
  if (!compact)
    colors.push_back(
        btn(fit_ ? "l ≤" + std::to_string(f.maxVoices) + " voices" : "l Any size", 'l', palette::accent, fit_));

  Elements pitches;
  const auto& scale = scaleFor(h.scale);
  for (int pc = 0; pc < 12; ++pc) {
    const int cell = ((pc + 1) * c.width) / 12 - (pc * c.width) / 12;
    const bool cursor = pc == pitch_;
    const bool active = f.keep[pc] || f.avoid[pc] || pc == pcForTop || pc == f.bass || pc == f.root;
    const bool inScale = std::find(scale.steps.begin(), scale.steps.end(), (pc - h.key + 12) % 12) != scale.steps.end();
    const Color ink = f.avoid[pc]  ? palette::record
                      : f.keep[pc] ? palette::green
                      : active     ? palette::lilac
                      : inScale    ? palette::text
                                   : palette::dim;
    std::string symbol = f.keep[pc] ? "+" : f.avoid[pc] ? "−" : "";
    if (pc == pcForTop) symbol += "↑";
    if (pc == f.bass) symbol += "↓";
    if (pc == f.root) symbol += "R";
    if (symbol.empty()) symbol = cursor ? "▲" : inScale ? "·" : " ";
    auto tile = vbox({hbox({filler(), text((cursor ? "›" : "") + pitchClass(pc)) | bold, filler()}),
                      hbox({filler(), text(symbol), filler()})}) |
                size(WIDTH, EQUAL, cell) | color(cursor ? palette::bg : ink) |
                bgcolor(cursor ? palette::accent : (inScale ? palette::raised : palette::surface));
    pitches.push_back(c.button(std::move(tile), Event::Character('x'), [this, pc](Context&) { pitch_ = pc; }));
  }
  auto legend = text(compact ? " ←→ Note  x Keep / avoid   t Top   s Bass   c Reset"
                             : " ←→ Note   x + Keep / − Avoid / Clear    t ↑ Top   s ↓ Bass   r Root   c Reset") |
                color(palette::dim);
  Elements hits;
  const int count = static_cast<int>(results_.size());
  const int rows = std::max(1, c.height - 13);
  const int top = std::clamp(index_ - rows / 2, 0, std::max(0, count - rows));
  for (int i = top; i < std::min(top + rows, count); ++i) {
    const bool current = index_ == i;
    const auto& v = results_[i].voice;
    Elements fields = {text(current ? " › " : "   "),
                       text(fit(v.name, compact ? w - 8 : std::min(18, w - 14))) | bold | flex};
    if (w >= 42) fields.push_back(text(fit(v.feel, w - 28)) | size(WIDTH, EQUAL, w - 27));
    if (w >= 29) fields.push_back(text(fit(v.degree, 5)) | size(WIDTH, EQUAL, 5));
    fields.push_back(text(std::to_string(v.pitches.size()) + " "));
    auto line =
        hbox(std::move(fields)) | color(current ? palette::bg : (results_[i].outside ? palette::lilac : palette::text));
    if (current) line = line | bgcolor(palette::accent);
    hits.push_back(c.button(std::move(line), Event::Character('z'), [this, i](Context&) { index_ = i; }));
  }
  if (!count) hits.push_back(text("  No matches") | color(palette::record));
  hits.push_back(filler());
  auto title = "Matches " + (count ? std::to_string(index_ + 1) + "/" : "") + std::to_string(count);
  auto list = pane(title, vbox(std::move(hits)), true) | size(WIDTH, EQUAL, w);
  Elements detail;
  const int width = c.width - w - 4;
  if (count) {
    const auto& hit = results_[index_];
    const auto& ch = hit.chord;
    const auto& v = hit.voice;
    auto original = voiceChord(h, start_, anchor_);
    std::string names;
    int shared = 0;
    for (int n : v.pitches) {
      if (!names.empty()) names += " ";
      names += noteName(n);
      shared += std::find(original.pitches.begin(), original.pitches.end(), n) != original.pitches.end();
    }
    detail.push_back(hbox({text(" " + v.name + "  ") | bold | color(palette::lilac),
                           text(fit(v.feel, std::max(5, width - 16))) | color(palette::text), filler()}));
    detail.push_back(text(" " + names) | color(palette::value));
    detail.push_back(text(" " + ch.voicing + "   inv " + std::to_string(ch.inversion) + "   " +
                          std::to_string(v.pitches.size()) + " voices") |
                     color(palette::dim));
    if (width >= 48 && rows >= 13) {
      detail.push_back(separator());
      detail.push_back(pitchView(v.pitches, original.pitches, width));
      if (rows >= 15 + static_cast<int>(v.pitches.size())) {
        // Label tones by their source interval even if an inversion or a
        // drop voicing has changed which octave they are actually in.
        detail.push_back(separator());
        auto intervals = chordIntervals(h, ch);
        for (int n : v.pitches) {
          auto it = std::find_if(intervals.begin(), intervals.end(),
                                 [&](int offset) { return tonePitch(h, ch, offset) == n % 12; });
          const bool slash = ch.bass >= 0 && n == v.pitches.front();
          const Tone label = slash || it == intervals.end() ? Tone{"Bass", "Separate low note"} : toneFor(*it);
          const bool inside =
              std::find(scale.steps.begin(), scale.steps.end(), (n - h.key + 12) % 12) != scale.steps.end();
          detail.push_back(
              hbox({text(" " + noteName(n)) | color(inside ? palette::value : palette::lilac) | size(WIDTH, EQUAL, 7),
                    text(std::string(label.label)) | bold | color(palette::accent) | size(WIDTH, EQUAL, 6),
                    text(fit(std::string(label.feel), width - 16)) | color(palette::text), filler(),
                    text(inside ? "  " : " •") | color(palette::lilac)}));
        }
      }
    } else {
      detail.push_back(text(" " + std::to_string(shared) + " shared with palette") | color(palette::dim));
      if (rows >= 10) {
        std::string added;
        for (int n : v.pitches)
          if (std::find(original.pitches.begin(), original.pitches.end(), n) == original.pitches.end())
            added += " " + noteName(n);
        if (!added.empty()) detail.push_back(text(" +" + fit(added, width - 3)) | color(palette::green));
      }
    }
    detail.push_back(filler());
    auto p = polyphony(c.session, c.track);
    const int need = playPolyphony(ch, static_cast<int>(v.pitches.size()));
    if (p.current && p.current < need)
      detail.push_back(c.button(text(" " + fit(p.warning(need), width)) | color(palette::record), Event::F4));
    else if (hit.outside)
      detail.push_back(text(" " + std::to_string(hit.outside) + " outside the scale") | color(palette::lilac));
    else
      detail.push_back(text(" All notes in key") | color(palette::green));
    if (rows >= 10) {
      detail.push_back(separator());
      detail.push_back(text(" Space  Hear   o  Compare") | color(palette::dim));
      detail.push_back(text(" Enter  Choose   *  Pin") | color(palette::value));
    }
  } else {
    std::string missing;
    for (int pc = 0; pc < 12; ++pc) {
      if (!f.keep[pc] && f.bass != pc && pcForTop != pc && f.root != pc) continue;
      const auto position = (pc - h.key + 12) % 12;
      if (std::find(scale.steps.begin(), scale.steps.end(), position) == scale.steps.end())
        missing += " " + pitchClass(pc);
    }
    detail.push_back(
        text(f.inKey && !missing.empty() ? fit(missing + " outside this scale", width) : " Try fewer filters") |
        color(palette::accent) | bold);
    detail.push_back(text(" k  Include all pitches") | color(palette::text));
    detail.push_back(text(" c  Clear filters") | color(palette::text));
    if (fit_) detail.push_back(text(" l  Lift voice limit") | color(palette::text));
    detail.push_back(filler());
    detail.push_back(text(" g  Use your MIDI keys") | color(palette::value));
  }
  detail.push_back(filler());
  auto right = pane("Hear on " + fit(trackLabel(c, c.track), width - 9), vbox(std::move(detail)), false) | flex;
  constexpr const char* modes[]{"Off", "Keep", "Top", "Bass"};
  std::string midi = "g MIDI " + std::string(modes[static_cast<int>(mode_)]);
  if (listening()) midi += " · ch " + std::to_string(channel_ + 1);
  auto leg = hbox({btn(midi, 'g', palette::accent, listening()), btn("Y Tracker", 'Y', palette::dim),
                   btn("v " + f.spacing, 'v', palette::lilac), filler(),
                   btn(f.text.empty() ? "/ Search" : "/ " + fit(f.text, std::max(7, c.width - 54)), '/', palette::value,
                       !f.text.empty())});
  return vbox({studioBar(c, "FIND CHORDS"), lead, hbox(std::move(colors)), hbox(std::move(pitches)), legend,
               hbox({list, right}) | flex, leg});
}
}  // namespace ion::ui
