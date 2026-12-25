#include "ui/parts_panel.h"

#include <algorithm>
#include <stdexcept>

#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "studio/setup.h"
#include "studio/sounds.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr std::array<std::string_view, 5> columns{"Voices", "Play", "Octave", "Accent", "Step"};
constexpr std::array<std::string_view, kPartLayouts.size()> details{
    "Original voicing on one track",
    "Low note and upper voices · keep draft timing",
    "Bass in C1–B1, inner notes and highest voice",
    "Original performance with a softer sustained layer",
    "Bass, upper voices and a rising arpeggio",
    "Bass and upper voices with an inside-out arpeggio",
    "Alternate odd and even voices between two tracks"};
int wrap(int x, int n) {
  return (x + n) % n;
}
std::string signedValue(int n) {
  return (n > 0 ? "+" : "") + std::to_string(n);
}
template <class T>
std::string nextValue(const T& list, const std::string& now, int delta) {
  int i = static_cast<int>(std::find(list.begin(), list.end(), now) - list.begin());
  return std::string(list[wrap(i + delta, static_cast<int>(list.size()))]);
}
std::string playName(const ChordPart& p) {
  return p.play == "draft" ? "Draft" : std::string(playLabel(p.play));
}
bool timed(const ChordPart& p) {
  return p.play != "draft" && p.play != "stack";
}
std::string voiceList(const ChordPart& p) {
  if (p.pick != "voices") return std::string(partLabel(p.pick));
  std::string out;
  for (int n : p.voices) out += (out.empty() ? "" : ",") + std::to_string(n);
  return out;
}
std::string registerName(const PartStats& stats) {
  auto low = noteName(stats.low);
  return stats.high == stats.low ? low : low + "–" + noteName(stats.high);
}
const SynthSound& suggestion(const ChordPart& part, const PartStats& stats) {
  if ((part.pick == "bass" || part.pick == "low") && stats.peak == 1) return *setupSound(0, 1);
  return *setupSound(0, 0);
}
bool playing(Context& c) {
  auto& tr = c.module.transport();
  return tr.playing.load() && tr.preview.load();
}
}  // namespace

int PartsPanel::end() const {
  return plan_.end == -1 ? static_cast<int>(voiced_.size()) : plan_.end;
}
bool PartsPanel::open(Context& c, int slot) {
  auto& s = c.session;
  if (s.take() || s.review()) {
    c.flash = "Finish recording before splitting chords";
    return false;
  }
  if (s.song().harmony.draft.empty()) {
    c.flash = "Keep a chord in the draft first · Enter adds a chord";
    return false;
  }
  c.cursor.sync(s);
  main_ = track_ = c.track;
  slot_ = std::max(0, slot);
  field_ = voice_ = 0;
  preset_ = 1;
  picking_ = confirm_ = guest_ = false;
  undo_.clear();
  redo_.clear();
  try {
    voiced_ = voiceDraft(s.song().harmony);
    try {
      plan_ = presetParts(s, main_, "split");
    } catch (const std::exception&) {
      preset_ = 0;
      plan_ = presetParts(s, main_, "single");
    }
    if (plan_.parts[main_].pick == "off") {
      for (int t = 0; t < c.session.trackCount(); ++t)
        if (plan_.parts[t].pick == "all" || plan_.parts[t].pick == "upper") {
          main_ = track_ = t;
          break;
        }
    }
    plan_.order = c.cursor.order;
    plan_.row = c.cursor.row;
    plan_.ripple = c.cursor.moveAutomation;
    rebuild(c);
    return true;
  } catch (const std::exception& e) {
    c.flash = e.what();
    return false;
  }
}
void PartsPanel::stop(Context& c) {
  c.session.stopSongPreview();
  if (guest_) c.session.auditionSound(nullptr);
  guest_ = false;
}
void PartsPanel::close(Context& c) {
  stop(c);
  score_.reset();
  write_.reset();
  undo_.clear();
  redo_.clear();
  voiced_.clear();
}
void PartsPanel::rebuild(Context& c) {
  stop(c);
  confirm_ = false;
  notice_.clear();
  problem_.clear();
  placement_.clear();
  score_.reset();
  write_.reset();
  slot_ = std::clamp(slot_, plan_.first, end() - 1);
  try {
    score_ = scoreParts(c.session.song(), plan_);
  } catch (const std::exception& e) {
    problem_ = e.what();
    return;
  }
  try {
    write_ = placeParts(c.session.song(), plan_, *score_);
  } catch (const std::exception& e) {
    placement_ = e.what();
  }
}
void PartsPanel::revise(Context& c, PartPlan plan, int preset) {
  if (plan == plan_ && preset == preset_) return;
  if (undo_.size() == 128) undo_.erase(undo_.begin());
  undo_.push_back({std::move(plan_), preset_});
  redo_.clear();
  plan_ = std::move(plan);
  preset_ = preset;
  rebuild(c);
}
void PartsPanel::usePreset(Context& c, int index) {
  auto next = plan_;
  next.parts = presetParts(c.session, main_, kPartLayouts.at(index)).parts;
  revise(c, std::move(next), index);
}
void PartsPanel::adjust(Context& c, int direction, bool coarse) {
  auto next = plan_;
  auto& p = next.parts[track_];
  if (p.pick == "off" && field_ != 0) p.pick = "all";
  if (field_ == 0) {
    p.pick = nextValue(kPartPicks, p.pick, direction);
    p.voices.clear();
    if (p.pick == "voices") p.voices = {1};
  } else if (field_ == 1)
    p.play = nextValue(kPartStyles, p.play, direction);
  else if (field_ == 2)
    p.octave = std::clamp(p.octave + direction, -3, 3);
  else if (field_ == 3)
    p.accent = std::clamp(p.accent + direction * (coarse ? 10 : 1), -126, 126);
  else if (field_ == 4) {
    if (!timed(p)) p.play = "pulse";
    p.step = std::clamp(p.step + direction * (coarse ? 4 : 1), 1, 32);
  }
  revise(c, std::move(next));
}
void PartsPanel::pick() {
  mask_.reset();
  const auto& part = plan_.parts[track_];
  for (auto n : part.voices) mask_.set(n - 1);
  if (mask_.none()) mask_.set(0);
  picking_ = true;
}
void PartsPanel::editPicks(Context& c, const Event& e) {
  if (e == Event::Escape || e == Event::Character('v')) {
    picking_ = false;
    return;
  }
  if (e == Event::Return) {
    if (mask_.none()) {
      notice_ = "Select one or more voices";
      return;
    }
    auto next = plan_;
    auto& p = next.parts[track_];
    p.pick = "voices";
    p.voices.clear();
    for (int i = 0; i < kMaxPlayVoices; ++i)
      if (mask_[i]) p.voices.push_back(i + 1);
    picking_ = false;
    revise(c, std::move(next));
    return;
  }
  if (e == Event::ArrowLeft || e == Event::ArrowRight)
    voice_ = wrap(voice_ + (e == Event::ArrowLeft ? -1 : 1), kMaxPlayVoices);
  else if (e == Event::Character(' '))
    mask_.flip(voice_);
  else if (e == Event::Character('0'))
    mask_.reset();
  else if (e.is_character() && e.character().size() == 1) {
    auto at = std::string_view("123456789abcd").find(e.character()[0]);
    if (at != std::string_view::npos) {
      voice_ = static_cast<int>(at);
      mask_.flip(at);
    }
  }
}
std::string PartsPanel::warning(Context& c) const {
  if (!score_) return {};
  auto vacant = setupOccupancy(c.session);
  int missing = 0;
  for (int t = 0; t < c.session.trackCount(); ++t)
    if (score_->active[t]) {
      const auto label = "T" + std::to_string(t + 1) + " ";
      if (vacant[t] == Occupied::Free) {
        ++missing;
        continue;
      }
      auto problem = auditionProblem(c, t);
      if (!problem.empty()) return label + problem;
      if (c.session.track(t).engine == EngineType::Drum) return label + "Drum track · choose a pitched part";
      auto message = polyphony(c.session, t).warning(score_->stats[t].peak);
      if (!message.empty()) return label + message;
      if (c.session.param({static_cast<uint16_t>(t), kMute}) > .5f) return label + "Track muted · check Mixer";
    }
  if (missing > 1) return std::to_string(missing) + " sounds missing · F4 loads them · s hears one part";
  if (missing) return "One temporary sound · Enter asks before loading · F4 loads it now";
  return {};
}
void PartsPanel::hear(Context& c, Listen which) {
  if (!score_) {
    notice_ = problem_;
    return;
  }
  stop(c);
  const auto& s = c.session.song();
  auto preview = plan_;
  if (which == Listen::Solo) {
    if (preview.parts[track_].pick == "off") {
      notice_ = "Choose voices for this track first";
      return;
    }
    for (int t = 0; t < c.session.trackCount(); ++t)
      if (t != track_) preview.parts[t] = {};
  } else if (which == Listen::Original) {
    preview.parts = {};
    preview.parts[main_].pick = "all";
  } else if (which == Listen::Slot) {
    preview.first = slot_;
    preview.end = slot_ + 1;
  }
  auto alternative = which == Listen::Parts || which == Listen::Backing
                         ? std::optional<PartScore>{}
                         : std::optional<PartScore>{scoreParts(s, preview)};
  const auto& score = alternative ? *alternative : *score_;
  int freeTrack = -1;
  auto state = setupOccupancy(c.session);
  for (int t = 0; t < c.session.trackCount(); ++t)
    if (score.active[t] && state[t] == Occupied::Free) {
      if (freeTrack != -1) {
        notice_ = "F4 adds missing instruments · s hears one part";
        return;
      }
      freeTrack = t;
    }
  std::unique_ptr<SoundPreview> sound;
  if (freeTrack >= 0) sound = prepareSound(suggestion(preview.parts[freeTrack], score.stats[freeTrack]), freeTrack);
  listening_ = which;
  start_ = 0;
  if (which == Listen::Backing) {
    // Place the proposed parts over the current grid on a private copy. The
    // original notes outside these tracks and the existing mix still play.
    preview.destination = PartDestination::Replace;
    preview.row = c.cursor.row;
    auto backed = placeParts(s, preview, score);
    start_ = backed.song.startRow(plan_.order, c.cursor.repeat) + preview.row;
    c.session.previewSong(backed.song, {start_, LoopMode::Range, start_, start_ + score.isolated.totalRows()});
  } else
    c.session.previewSong(score.isolated, {0, LoopMode::Song});
  if (sound) {
    c.session.auditionSound(std::move(sound));
    guest_ = true;
  }
}
void PartsPanel::fitTracks(Context& c) {
  if (!score_) return;
  stop(c);
  auto state = setupOccupancy(c.session);
  int n = 0;
  for (int t = 0; t < c.session.trackCount(); ++t)
    if (score_->active[t]) {
      if (state[t] == Occupied::Free) {
        c.session.applySound(t, suggestion(plan_.parts[t], score_->stats[t]));
        ++n;
      } else if (fitVoices(c.session, t, score_->stats[t].peak))
        ++n;
    }
  notice_ = n ? "Adjusted " + std::to_string(n) + (n == 1 ? " instrument" : " instruments") + " · undo from main screen"
              : "No available voice changes";
}
bool PartsPanel::commit(Context& c) {
  if (!score_ || !write_) return false;
  int missing = 0;
  auto state = setupOccupancy(c.session);
  for (int t = 0; t < c.session.trackCount(); ++t)
    if (score_->active[t] && state[t] == Occupied::Free) ++missing;
  if (!confirm_ && (missing || write_->uses > 1 || write_->replaced)) {
    confirm_ = true;
    return false;
  }
  stop(c);
  std::string error;
  if (!c.session.setSong(std::move(write_->song), "Chord parts → tracker", error)) {
    rebuild(c);
    notice_ = error;
    return false;
  }
  for (int t = 0; t < c.session.trackCount(); ++t)
    if (score_->active[t] && state[t] == Occupied::Free)
      c.session.applySound(t, suggestion(plan_.parts[t], score_->stats[t]));
  c.cursor.order = write_->order;
  if (write_->added) c.cursor.repeat = 0;
  c.cursor.row = write_->row;
  c.cursor.sync(c.session);
  if (score_->active[track_])
    c.track = track_;
  else
    for (int t = 0; t < c.session.trackCount(); ++t)
      if (score_->active[t]) {
        c.track = t;
        break;
      }
  c.flash = "Wrote " + std::to_string(score_->notes) + (score_->notes == 1 ? " note on " : " notes on ") +
            std::to_string(score_->active.count()) + (score_->active.count() == 1 ? " track" : " tracks") +
            " · Ctrl+Z restores";
  c.request = Context::Request::ShowTracker;
  return true;
}

PartsPanel::Action PartsPanel::handle(Context& c, const Event& e) {
  auto key = [&](char k) { return e == Event::Character(k); };
  if (key('?') || key('p')) return Action::Pass;
  try {
    notice_.clear();
    if (picking_) {
      editPicks(c, e);
      return Action::Stay;
    }
    if (e == Event::Return) return commit(c) ? Action::Close : Action::Stay;
    if (e == Event::Escape || key('Q')) {
      if (confirm_) {
        confirm_ = false;
        return Action::Stay;
      }
      return Action::Close;
    }
    confirm_ = false;
    if (e == Event::CtrlZ || e == Event::CtrlY) {
      auto& source = e == Event::CtrlZ ? undo_ : redo_;
      auto& target = e == Event::CtrlZ ? redo_ : undo_;
      if (!source.empty()) {
        target.push_back({std::move(plan_), preset_});
        plan_ = std::move(source.back().plan);
        preset_ = source.back().preset;
        source.pop_back();
        rebuild(c);
      } else
        notice_ = "No local changes · Esc returns to project history";
    } else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '7')
      usePreset(c, e.character()[0] - '1');
    else if (e == Event::ArrowUp || e == Event::ArrowDown)
      track_ = wrap(track_ + (e == Event::ArrowDown ? 1 : -1), c.session.trackCount());
    else if (e == Event::Tab || e == Event::TabReverse)
      field_ = wrap(field_ + (e == Event::Tab ? 1 : -1), static_cast<int>(columns.size()));
    else if (e == Event::ArrowLeft || e == Event::ArrowRight || key('+') || key('-'))
      adjust(c, e == Event::ArrowLeft || key('-') ? -1 : 1, false);
    else if (e == Event::PageUp || e == Event::PageDown)
      adjust(c, e == Event::PageUp ? 1 : -1, true);
    else if (key('v'))
      pick();
    else if (key('x')) {
      auto next = plan_;
      auto& p = next.parts[track_];
      if (p.pick == "off")
        p.pick = "all";
      else
        p = {};
      revise(c, std::move(next));
    } else if (key('[') || key(']')) {
      slot_ = plan_.first + wrap(slot_ - plan_.first + (key('[') ? -1 : 1), end() - plan_.first);
      if (playing(c) && listening_ == Listen::Slot) hear(c, Listen::Slot);
    } else if (key('f') || key('e') || key('a')) {
      auto next = plan_;
      if (key('f'))
        next.first = slot_;
      else if (key('e'))
        next.end = slot_ + 1;
      else {
        next.first = 0;
        next.end = -1;
      }
      revise(c, std::move(next), preset_);
    } else if (key('N') || key('i') || key('!') || key('X') || key('r')) {
      auto next = plan_;
      if (key('r'))
        next.ripple = !next.ripple;
      else
        next.destination = key('!')   ? PartDestination::Start
                           : key('N') ? PartDestination::Insert
                           : key('i') ? PartDestination::Cursor
                                      : PartDestination::Replace;
      revise(c, std::move(next), preset_);
    } else if (key(' ') || key('s') || key('o') || key('z') || key('b')) {
      auto mode = key('s')   ? Listen::Solo
                  : key('o') ? Listen::Original
                  : key('z') ? Listen::Slot
                  : key('b') ? Listen::Backing
                             : Listen::Parts;
      if (mode == listening_ && playing(c))
        stop(c);
      else
        hear(c, mode);
    } else if (e == Event::F4)
      fitTracks(c);
    else
      c.flash = "1–7 layouts · Space listens · Enter writes · Esc leaves";
  } catch (const std::exception& ex) {
    stop(c);
    notice_ = ex.what();
  }
  return Action::Stay;
}

Hints PartsPanel::hints() const {
  if (picking_)
    return {{"1…9 a…d", "Toggle 1–13"}, {"0", "Clear"}, {"Spc", "Toggle"}, {"⏎", "Keep"}, {"Esc", "Cancel"}};
  if (confirm_) return {{"⏎", "Confirm write"}, {"Esc", "Go back"}};
  return {{"Spc", "Parts"},
          {"s", "Solo"},
          {"o", "Original"},
          {"Tab", "Field"},
          {"← →", "Adjust"},
          {"⏎", "Write"},
          {"Esc", "Back"},
          {"1…7", "Single · Split · Trio · Layers · Roll · Weave · Divide"},
          {"↑ ↓", "Track"},
          {"v", "Pick numbered voices"},
          {"x", "All voices or off"},
          {"PgUp PgDn", "Large adjustment"},
          {"!", "First loop · fill the empty arrangement exactly"},
          {"N", "New patterns after this section"},
          {"i", "Write at cursor · empty only"},
          {"X", "Replace selected tracks in range"},
          {"r", "Move global automation and cues"},
          {"b", "Hear in the arrangement at the cursor"},
          {"z", "Hear one chord"},
          {"[ ]", "Select chord"},
          {"f e", "First or last slot to write"},
          {"a", "All slots"},
          {"F4", "Load missing sounds or fit voices now"},
          {"^Z ^Y", "Local undo or redo"},
          {"F8", "Stop"}};
}
int PartsPanel::displaySlot(Context& c) const {
  if (!score_ || !playing(c) || listening_ == Listen::Slot || picking_) return slot_;
  int row = c.module.transport().global.load() - start_;
  for (auto& slot : score_->slots)
    if (row >= slot.row && row < slot.row + slot.rows) return slot.index;
  return slot_;
}
Element PartsPanel::strip(Context& c, int t, int width) {
  const auto& part = plan_.parts[t];
  const bool live = part.pick != "off", selected = track_ == t;
  auto& s = c.session;
  const bool empty = s.track(t).engine == EngineType::None && !s.song().midiOut.tracks[t].channel;
  const auto ink = selected ? palette::text : live ? palette::value : palette::dim;
  const int label = width < 73 ? 8 : width < 100 ? 12 : 17;
  auto labelText = trackLabel(c, t);
  auto summary = score_ ? score_->stats[t] : PartStats{};
  if (live && score_ && empty && vacant_[t]) labelText = "+" + suggestion(part, summary).name;
  auto at = [this, t](Context&) {
    if (!picking_) track_ = t;
  };
  Elements cells = {
      c.button(text(" " + std::to_string(t + 1) + (live ? " ● " : " ○ ")) | color(live ? palette::green : palette::dim),
               Event::Character('x'), at),
      c.item(text(fit(labelText, label - 1)) | size(WIDTH, EQUAL, label) | color(ink) | bold, at, {},
             Event::Character('s'))};
  auto field = [&](int id, std::string value, int w) {
    auto focused = selected && field_ == id;
    auto node = text(" " + fit(value, w - 2)) | size(WIDTH, EQUAL, w) |
                color(focused           ? palette::bg
                      : live || id == 0 ? ink
                                        : palette::faint);
    if (focused) node = node | bgcolor(palette::accent) | bold;
    cells.push_back(c.value(
        node,
        [this, t, id](Context&) {
          if (picking_) return;
          track_ = t;
          field_ = id;
        },
        Event::ArrowRight));
  };
  field(0, voiceList(part), width < 73 ? 10 : 12);
  field(1, live ? playName(part) : "·", width < 73 ? 10 : 14);
  field(2, live ? signedValue(part.octave) : "·", 6);
  field(3, live ? signedValue(part.accent) : "·", 6);
  field(4, live && timed(part) ? std::to_string(part.step) : "·", 6);
  cells.push_back(filler());
  if (width >= 90) {
    auto span = live && summary.notes ? registerName(summary) : "";
    cells.push_back(text(fit(span, 11)) | size(WIDTH, EQUAL, 12) | color(ink));
  }
  if (width >= 105) {
    cells.push_back(text(live ? std::to_string(summary.notes) + (summary.notes == 1 ? " hit" : " hits") : "") |
                    size(WIDTH, EQUAL, 12) | color(palette::dim));
  }
  if (width >= 73) {
    auto available = polyphony(s, t).current;
    auto voices =
        live && summary.notes ? std::to_string(summary.peak) + (available ? "/" + std::to_string(available) : "") : "·";
    cells.push_back(text(voices) | size(WIDTH, EQUAL, 7) |
                    color(live && available && summary.peak > available ? palette::record : ink));
  }
  return hbox(cells) | bgcolor(selected ? palette::raised : t % 2 ? palette::surface : palette::bg);
}
Element PartsPanel::chord(Context& c, int index, int width) {
  const auto& v = voiced_[index];
  const auto& part = plan_.parts[track_];
  const auto key = Event::Character('v');
  auto prefix = padded(index + 1) + "/" + padded(static_cast<int>(voiced_.size())) + " " + v.name;
  int w = width < 78 ? 17 : width < 108 ? 24 : 30;
  Elements row = {c.button(text(" " + fit(prefix, w - 2)) | size(WIDTH, EQUAL, w) | color(palette::value) | bold,
                           Event::Character('z'))};
  int n = static_cast<int>(v.pitches.size());
  int cell = std::clamp((width - w) / n, 3, 9);
  const PartSlot* slot = score_ ? &score_->slots.at(index - plan_.first) : nullptr;
  for (int i = 0; i < n; ++i) {
    int pitch = v.pitches[i];
    int shifted = (part.pick == "bass" ? 36 + pitch % 12 : pitch) + part.octave * 12;
    auto& keys = slot ? slot->keys[track_] : v.pitches;
    bool on = slot && (part.pick != "bass" || !i) && std::find(keys.begin(), keys.end(), shifted) != keys.end();
    const auto label = cell >= 7 ? std::to_string(i + 1) + " " + noteName(pitch) : noteName(pitch);
    auto node = text(fit(label, cell - 1)) | size(WIDTH, EQUAL, cell) | color(on ? palette::bg : palette::dim);
    if (on) node = node | bgcolor(palette::value) | bold;
    row.push_back(c.button(node, key, [this, i](Context&) { voice_ = i; }));
  }
  return hbox(row);
}

Element PartsPanel::render(Context& c) {
  int width = c.width - 2;
  const auto occupancy = setupOccupancy(c.session);
  for (int t = 0; t < c.session.trackCount(); ++t) vacant_[t] = occupancy[t] == Occupied::Free;
  int slot = displaySlot(c);
  const auto& p = plan_.parts[track_];
  auto button = [&](char key, std::string label, Color ink, bool on = false) {
    return c.button(badge(label, ink, on), Event::Character(key));
  };
  Elements top;
  for (int i = 0; i < static_cast<int>(kPartLayouts.size()); ++i) {
    auto name = std::string(layoutLabel(kPartLayouts[i]));
    if (width < 65) {
      constexpr std::array<std::string_view, 7> shortNames{"One", "Split", "Trio", "Duo", "Roll", "Weave", "Pair"};
      name = shortNames[i];
    }
    top.push_back(button(static_cast<char>('1' + i), std::to_string(i + 1) + " " + name, palette::value, preset_ == i));
    if (width >= 94) top.push_back(text(" "));
  }
  top.push_back(filler());
  if (width >= 102) top.push_back(button('r', plan_.ripple ? "r Ripple" : "r Fixed", palette::lilac, plan_.ripple));
  auto cell = [](std::string title, int w) { return text(" " + title) | size(WIDTH, EQUAL, w) | color(palette::dim); };
  Elements labels = {cell("Trk", 5),
                     cell("Sound", width < 73    ? 8
                                   : width < 100 ? 12
                                                 : 17),
                     cell("Voices", width < 73 ? 10 : 12),
                     cell("Play", width < 73 ? 10 : 14),
                     cell("Oct", 6),
                     cell("Vel", 6),
                     cell("Rows", 6),
                     filler()};
  if (width >= 90) labels.push_back(cell("Range", 12));
  if (width >= 105) labels.push_back(cell("Notes", 12));
  if (width >= 73) labels.push_back(cell("Keys", 7));
  Elements tracks = {hbox(labels)};
  for (int i = 0; i < c.session.trackCount(); ++i) {
    tracks.push_back(strip(c, i, width));
    if (c.height >= 33 && i + 1 < c.session.trackCount()) tracks.push_back(filler());
  }
  tracks.push_back(filler());
  std::string title = "Slots " + std::to_string(plan_.first + 1) + "–" + std::to_string(end());
  if (score_)
    title +=
        " · " + std::to_string(score_->isolated.totalRows()) + " rows · " + std::to_string(score_->notes) + " notes";
  if (playing(c)) {
    constexpr const char* modes[] = {"Parts", "Solo", "Original", "Slot", "Backing"};
    title += " · " + std::string(modes[static_cast<int>(listening_)]);
  }
  Elements body = {studioBar(c, "CHORD PARTS")};
  if (!picking_)
    body.push_back(hbox(top));
  else
    body.push_back(text(" Voice numbers from lowest to highest · 0 clears") | color(palette::accent) | bold);
  if (c.height >= 25) {
    std::string explanation =
        preset_ >= 0 ? std::string(details[preset_]) : "Custom · use Tab to change fields on the selected track";
    body.push_back(text(" " + fit(explanation, width)) | color(palette::dim));
  }
  body.push_back(pane(title, vbox(tracks), playing(c) ? palette::green : palette::border) | flex);
  if (c.height >= 21) body.push_back(chord(c, slot, width));
  if (c.height >= 27 && !picking_) {
    auto info = " T" + std::to_string(track_ + 1) + " · " + trackLabel(c, track_) + " · " +
                std::string(columns[field_]) + " · " + voiceList(p);
    if (score_ && score_->active[track_]) {
      const auto& stats = score_->stats[track_];
      info += " · " + registerName(stats) + " · " + std::to_string(stats.notes) +
              (stats.notes == 1 ? " note · " : " notes · ") + std::to_string(stats.peak) +
              (stats.peak == 1 ? " voice" : " voices");
    }
    body.push_back(text(fit(info, width)) | color(palette::lilac));
  }
  if (picking_) {
    Elements keys;
    int w = std::clamp(width / kMaxPlayVoices, 3, 8);
    for (int i = 0; i < kMaxPlayVoices; ++i) {
      auto glyph = std::string(1, "123456789abcd"[i]);
      std::string label = w >= 6 ? glyph + " " + std::to_string(i + 1) : std::to_string(i + 1);
      auto node = text(" " + label) | size(WIDTH, EQUAL, w) | color(mask_[i] ? palette::bg : palette::text) |
                  bgcolor(mask_[i] ? palette::value : palette::raised);
      if (voice_ == i) node = node | underlined | bold;
      keys.push_back(c.button(node, Event::Character(glyph[0]), [this, i](Context&) { voice_ = i; }));
    }
    body.push_back(hbox(keys));
  } else {
    std::string place;
    if (write_) {
      if (plan_.destination == PartDestination::Start)
        place = "First loop · " + std::to_string(write_->song.totalRows()) + "r";
      else if (write_->added)
        place = "After " + padded(plan_.order + 1) + " · " + std::to_string(write_->added) + " new";
      else
        place = "Row " + padded(plan_.row, 3) + " · " + std::to_string(write_->uses) +
                (write_->uses == 1 ? " use" : " uses");
    }
    const auto dest = plan_.destination;
    Elements options = {
        button('N', "N New", palette::value, dest == PartDestination::Insert),
        button('i', "i Cursor", palette::value, dest == PartDestination::Cursor),
        button('X', "X Replace", palette::record, dest == PartDestination::Replace),
        filler(),
        text(place + " ") | color(palette::dim),
        c.button(badge(confirm_ ? "⏎ Yes" : "⏎ Write", confirm_ ? palette::record : palette::accent), Event::Return)};
    if (canStartParts(c.session.song()) || dest == PartDestination::Start) {
      options.insert(options.begin(),
                     button('!', width >= 74 ? "! First" : "!", palette::green, dest == PartDestination::Start));
    }
    body.push_back(hbox(options));
  }
  std::string message = notice_;
  if (confirm_ && write_ && score_) {
    int added = 0;
    auto state = setupOccupancy(c.session);
    for (int i = 0; i < c.session.trackCount(); ++i)
      if (score_->active[i] && state[i] == Occupied::Free) ++added;
    message = "Write?";
    if (write_->replaced) message += " Replace " + std::to_string(write_->replaced) + " notes";
    if (write_->uses > 1) message += " · " + std::to_string(write_->uses) + " uses";
    if (added) message += " · Add " + std::to_string(added) + (added == 1 ? " sound" : " sounds");
    message += " · Enter confirms";
  }
  if (message.empty() && picking_) message = "1–9 a–d toggle voices · Enter keeps · Esc returns";
  if (message.empty()) message = problem_.empty() ? placement_ : problem_;
  if (message.empty()) message = warning(c);
  if (message.empty() && write_ && write_->uses > 1)
    message = "Linked pattern · all " + std::to_string(write_->uses) + " uses change";
  if (message.empty()) message = "v Voices   [ ] Slot   z Hear slot   b With song   ? Help";
  body.push_back(text(" " + fit(message, width)) |
                 color(confirm_ || !problem_.empty() || !placement_.empty() ? palette::record : palette::accent));
  return vbox(body);
}
}  // namespace ion::ui
