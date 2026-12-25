#include "ui/setup_panel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

#include "studio/kits.h"
#include "studio/sounds.h"
#include "ui/instruments.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
using namespace std::chrono_literals;
int wrap(int x, int count) {
  return (x + count) % count;
}
int count() {
  return static_cast<int>(studioSetups().size());
}
std::string lockReason(Occupied why) {
  if (why == Occupied::Instrument) return "Instrument";
  if (why == Occupied::Output) return "MIDI out";
  if (why == Occupied::Audio) return "Audio";
  return {};
}
std::string sourceName(int index, int track) {
  if (auto* sound = setupSound(index, track)) return sound->name;
  return std::string(kDrumKits[setupKit(index)].name) + " kit";
}
std::string volume(float value) {
  return std::to_string(static_cast<int>(std::round(value))) + " dB";
}
}  // namespace

void SetupPanel::open(Context& c) {
  if (c.session.take() || c.session.review() || c.session.previewingMix()) {
    c.flash = "Finish recording or comparing mixes first";
    return;
  }
  try {
    choice_ = {};
    choice_.tracks.emplace();
    generation_ = c.session.projectGeneration();
    occupied_ = setupOccupancy(c.session);
    for (int t = 0; t < c.session.trackCount(); ++t) choice_.tracks->set(t, free(t));
    track_ = c.track;
    for (int t = 0; !free(track_) && t < c.session.trackCount(); ++t)
      if (free(t)) track_ = t;
    pad_ = chord_ = 0;
    chords_ = voiceDraft(c.session.song().harmony);
    example_ = chords_.empty();
    if (example_) {
      auto key = c.session.song().harmony;
      key.octave = 3;
      Chord ninth;
      ninth.quality = "ninth";
      chords_.push_back(voiceChord(key, ninth));
    }
    status_.clear();
    open_ = true;
  } catch (const std::exception& e) {
    c.flash = e.what();
  }
}
void SetupPanel::stop(Context& c) {
  if (listening_) {
    c.session.auditionSound(nullptr);
    c.session.stopMixPreview();
  }
  listening_ = waiting_ = false;
  status_.clear();
}
void SetupPanel::close(Context& c) {
  stop(c);
  open_ = false;
}
void SetupPanel::tick(Context& c) {
  if (active() && c.session.projectGeneration() != generation_) close(c);
  try {
    if (job_.valid() && job_.wait_for(0ms) == std::future_status::ready) {
      ready_.at(job_.get()) = true;
      if (active() && waiting_) audition(c, mode_);
    }
  } catch (const std::exception& e) {
    stop(c);
    status_ = e.what();
  }
}
void SetupPanel::prepare() {
  if (job_.valid()) return;
  const int kit = setupKit(choice_.source(kSetupDrums));
  job_ = std::async(std::launch::async, [kit] {
    for (int i = 0; i < DrumEngine::kPads; ++i) drumSample({kit, i});
    return kit;
  });
}
void SetupPanel::select(Context& c, int track) {
  if (track_ == track) return;
  track_ = track;
  changed(c);
}
void SetupPanel::choose(Context& c, int setup) {
  if (choice_.base == setup) return;
  choice_.base = setup;
  changed(c);
}
void SetupPanel::changed(Context& c) {
  status_.clear();
  if (!free(track_))
    stop(c);
  else if (listening_ || waiting_)
    audition(c, mode_);
}
void SetupPanel::audition(Context& c, Mode mode) {
  if (!free(track_)) {
    status_ = "Track in use · choose a vacant strip";
    return;
  }
  mode_ = mode;
  waiting_ = false;
  status_.clear();
  auto source = choice_.source(track_);
  std::unique_ptr<SoundPreview> sound;
  if (auto* entry = setupSound(source, track_)) {
    std::vector<int> notes;
    if (mode == Mode::Chord) {
      notes = chords_[chord_].pitches;
      if (static_cast<int>(notes.size()) > entry->voices()) {
        stop(c);
        status_ = "Chord needs " + std::to_string(notes.size()) + " voices · Space for one note";
        return;
      }
    } else if (mode == Mode::Key)
      notes = {setupRole(track_).auditionNote};
    sound = prepareSound(*entry, track_, notes, 91);
  } else {
    int kit = setupKit(source);
    if (!ready_.at(kit)) {
      stop(c);
      waiting_ = true;
      prepare();
      return;
    }
    sound = previewKit(planKit(c.session, track_, {kit}), mode == Mode::Controller ? -1 : pad_, 100);
  }
  c.session.previewSetupBalance(track_, choice_);
  c.session.auditionSound(std::move(sound));
  listening_ = true;
  if (c.session.param({static_cast<uint16_t>(track_), kMute}) > .5f) status_ = "Track muted · check Mixer";
}
void SetupPanel::commit(Context& c, bool chords) {
  if (!choice_.tracks->any()) {
    status_ = "No tracks selected · x includes a free track";
    return;
  }
  if (c.session.take() || c.session.review()) throw std::invalid_argument("Finish recording first");
  stop(c);
  auto selected = choice_;
  int first = -1;
  for (int t = 0; t < c.session.trackCount(); ++t) {
    if (!(*selected.tracks)[t])
      selected.variants[t].reset();
    else if (first < 0)
      first = t;
  }
  int loaded = c.session.applySetup(selected);
  c.track = (*selected.tracks)[track_] ? track_ : first;
  if (chords) {
    for (int t : {0, 3, 5, 6})
      if ((*selected.tracks)[t]) {
        c.track = t;
        break;
      }
    c.request = Context::Request::ShowChords;
  }
  open_ = false;
  c.flash = "Loaded " + std::string(studioSetups()[choice_.base].name) + " · " + std::to_string(loaded) +
            (loaded == 1 ? " instrument" : " instruments") + " · C w Chords · Ctrl+Z restores";
}
bool SetupPanel::handle(Context& c, const Event& e) {
  if (!active()) return false;
  auto key = [&](char k) { return e == Event::Character(k); };
  if (key('?') || key('p')) return false;
  if (c.session.projectGeneration() != generation_) {
    close(c);
    return true;
  }
  try {
    status_.clear();
    if (e == Event::Escape || key('i'))
      close(c);
    else if (key('e') || key('S') || key('D')) {
      stop(c);
      c.chooseEngine(track_, key('S') ? EngineType::Sampler : key('D') ? EngineType::Drum : EngineType::None);
    } else if (e == Event::Return || key('C'))
      commit(c, key('C'));
    else if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::Tab || e == Event::TabReverse)
      choose(c, wrap(choice_.base + (e == Event::ArrowLeft || e == Event::TabReverse ? -1 : 1), count()));
    else if (e == Event::ArrowUp || e == Event::ArrowDown)
      select(c, wrap(track_ + (e == Event::ArrowUp ? -1 : 1), c.session.trackCount()));
    else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' && e.character()[0] <= '8')
      select(c, e.character()[0] - '1');
    else if (key(' ') || key('c') || key('l'))
      audition(c, key('l') ? Mode::Controller : key('c') ? Mode::Chord : Mode::Key);
    else if (key('o'))
      stop(c);
    else if (key('[') || key(']')) {
      const int delta = key('[') ? -1 : 1;
      if (track_ == kSetupDrums)
        pad_ = wrap(pad_ + delta, DrumEngine::kPads);
      else
        chord_ = wrap(chord_ + delta, static_cast<int>(chords_.size()));
      audition(c, Mode::Chord);
    } else if (key('b')) {
      choice_.balance = !choice_.balance;
      changed(c);
    } else if (key('x')) {
      if (free(track_))
        choice_.tracks->flip(track_);
      else
        status_ = "Studio keeps tracks already in use";
    } else if (key('a')) {
      for (int t = 0; t < c.session.trackCount(); ++t) choice_.tracks->set(t, free(t));
    } else if (key('s')) {
      if (free(track_)) {
        choice_.tracks->reset();
        choice_.tracks->set(track_);
      } else
        status_ = "Select a free track first";
    } else if (key(',') || key('.') || key('0')) {
      if (!free(track_)) {
        status_ = "Track in use · choose a vacant strip";
        return true;
      }
      auto& variant = choice_.variants[track_];
      if (key('0'))
        variant.reset();
      else
        variant = wrap(choice_.source(track_) + (key(',') ? -1 : 1), count());
      changed(c);
    } else
      c.flash = "Enter loads selected tracks · Esc keeps the current project";
  } catch (const std::exception& ex) {
    stop(c);
    status_ = ex.what();
  }
  return true;
}
Hints SetupPanel::hints() const {
  return {{"Spc", "Hear"},
          {"c", "Chord"},
          {"↑ ↓", "Track"},
          {"← →", "Setup"},
          {"x", "Include"},
          {"⏎", "Load"},
          {"Esc", "Cancel"},
          {"e", "Choose one instrument on the highlighted track"},
          {"S", "Sampler · use this track only"},
          {"D", "Drum Sampler · use this track only"},
          {", .", "Swap one sound and pin it"},
          {"0", "Unpin sound"},
          {"s", "Only this track"},
          {"a", "All vacant tracks"},
          {"b", "Starting balance or original mixer"},
          {"1…8", "Select a track"},
          {"[ ]", "Hear previous or next draft chord or drum pad"},
          {"l", "Listen on this MIDI channel"},
          {"o", "Original"},
          {"C", "Load and open Chords"}};
}

Element SetupPanel::row(Context& c, int t, int w) {
  const auto& role = setupRole(t);
  const bool vacant = free(t), active = t == track_, use = (*choice_.tracks)[t],
             pinned = choice_.variants[t].has_value();
  int src = choice_.source(t);
  const auto* sound = setupSound(src, t);
  const auto engine = vacant ? (sound ? sound->engine : EngineType::Drum) : c.session.track(t).engine;
  // On smaller terminals use the sound column for the full instrument name.
  const bool showInstrument = w >= 54;
  std::string title = vacant ? sourceName(src, t) : lockReason(occupied_[t]);
  if (!vacant && engine != EngineType::None)
    title = showInstrument ? trackSoundName(c.session, t) : instrumentOption(engine).name;
  std::string label = c.session.song().names[t];
  if (label.empty()) label = vacant ? std::string(role.name) : "In use";
  auto ink = active ? palette::bg : use ? palette::text : palette::dim;
  auto secondary = active ? ink : use ? palette::value : palette::dim;
  auto type = active ? ink : use ? engineColor(engine) : palette::dim;
  auto labelCell = [](std::string text_, int cells, Color color_) {
    return text(fit(text_, cells)) | size(WIDTH, EQUAL, cells) | color(color_);
  };
  auto selectTrack = [this, t](Context& ctx) { select(ctx, t); };
  Elements main = {c.button(text(!vacant ? " ─ "
                                 : use   ? " ● "
                                         : " ○ ") |
                                color(active ? ink
                                      : use  ? palette::green
                                             : palette::dim),
                            Event::Character('x'), selectTrack),
                   labelCell(std::to_string(t + 1), 2, ink) | bold,
                   labelCell(label, 9, ink),
                   text(vacant && pinned ? "◆ " : "  ") | color(secondary),
                   labelCell(title, 16, secondary) | bold,
                   filler()};
  if (w >= 70) main.push_back(labelCell("ch " + std::to_string(c.session.track(t).channel + 1), 7, ink));
  if (showInstrument) main.push_back(labelCell(engine == EngineType::None ? "" : instrumentOption(engine).name, 14, type));
  if (w >= 40)
    main.push_back(labelCell(vacant ? (sound ? std::to_string(sound->voices()) + " v" : "16 pads") : "kept", 8, ink));
  if (w >= 62) {
    float fader = c.session.param({static_cast<uint16_t>(t), kFader});
    if (choice_.balance && use && fader == mixerParam(kFader).def) fader = role.level;
    main.push_back(labelCell(volume(fader), 8, ink));
  }
  if (w >= 92) main.push_back(labelCell(vacant ? std::string(studioSetups()[src].name) : "", 9, secondary));
  auto line = hbox(main) | bgcolor(active ? palette::accent : t % 2 ? palette::bg : palette::surface);
  return c.item(line, selectTrack, {}, Event::Character(' '));
}
Element SetupPanel::render(Context& c) {
  const auto& current = studioSetups()[choice_.base];
  const auto& role = setupRole(track_);
  const int src = choice_.source(track_);
  const auto& source = studioSetups()[src];
  const auto* sound = setupSound(src, track_);
  const auto selected = choice_.tracks->count();
  const int left = c.width >= 100 ? 22 : c.width >= 74 ? 17 : 14;
  const bool tall = c.height >= 30;
  const bool locked = !free(track_);
  auto button = [&](char key, std::string label, Color ink, bool active = false) {
    return c.button(badge(label, ink, active), Event::Character(key));
  };
  Elements names;
  for (int i = 0; i < count(); ++i) {
    bool selectedSetup = i == choice_.base;
    auto line = paramRow(padded(i + 1), std::string(studioSetups()[i].name), selectedSetup, 3);
    names.push_back(c.item(line, [this, i](Context& ctx) { choose(ctx, i); }, {}, Event::Character(' ')));
    if (tall && i + 1 < count()) names.push_back(text(" "));
  }
  names.push_back(filler());
  if (c.height >= 22) names.push_back(button('s', "s Only", palette::value));
  if (c.height >= 23) names.push_back(button('a', "a All free", palette::value));
  if (c.height >= 27) names.push_back(button('0', "0 Unpin", palette::lilac));
  Elements table;
  for (int i = 0; i < c.session.trackCount(); ++i) {
    table.push_back(row(c, i, c.width - left - 2));
    if (tall && i + 1 < c.session.trackCount()) table.push_back(filler());
  }
  table.push_back(filler());
  std::string label = " " + std::string(current.name) + " · " + std::string(current.description);
  Elements options = {button('b', choice_.balance ? "b Balance" : "b Keep mix", palette::lilac, choice_.balance),
                      text(" "),
                      button('x',
                             locked                      ? "In use"
                             : (*choice_.tracks)[track_] ? "x Skip"
                                                         : "x Include",
                             palette::green, (*choice_.tracks)[track_]),
                      filler()};
  if (c.width >= 76) options.push_back(button('C', "C Load + Chords", palette::value));
  options.push_back(
      c.button(badge("⏎ Load " + std::to_string(selected), selected ? palette::accent : palette::dim), Event::Return));
  std::string tone = waiting_ ? "Preparing" : listening_ ? "Listening" : "Instruments";
  Elements body = {studioBar(c, "STUDIO SETUPS"), hbox(options),
                   text(fit(label, c.width - 1)) | color(palette::text) | bold,
                   hbox({pane("← Setup →", vbox(names), true) | size(WIDTH, EQUAL, left),
                         pane(tone + " · " + std::to_string(selected) + " selected", vbox(table),
                              listening_ ? palette::green : palette::border) |
                             flex}) |
                       flex};
  body.push_back(hbox({text(" Track " + std::to_string(track_ + 1) + " only ") | color(palette::dim),
                       button('S', "S Sampler", palette::lilac),
                       button('D', "D Drum Sampler", palette::accent),
                       button('e', c.width >= 66 ? "e All instruments" : "e All", palette::value)}));
  std::string detail;
  if (locked) {
    detail = "Keeping track " + std::to_string(track_ + 1) + " · " + lockReason(occupied_[track_]);
  } else {
    auto key =
        sound ? std::string(example_ ? "Test " : "Draft ") + chords_[chord_].name : std::string(kDrumPieces[pad_].name);
    detail = sourceName(src, track_) + " · " + std::string(source.id) + " · MIDI " +
             std::to_string(c.session.track(track_).channel + 1) + " · " + key;
    if (c.width >= 92) detail += " · " + std::string(source.source[track_]);
  }
  if (c.height >= 21) body.push_back(text(" " + fit(detail, c.width - 2)) | color(palette::value) | bold);
  if (c.height >= 24) {
    auto description = locked  ? std::string("Occupied tracks, audio clips and MIDI outputs stay in place")
                       : sound ? sound->description
                               : std::string(kDrumKits[setupKit(src)].description);
    body.push_back(text(" " + fit(description, c.width - 2)) | color(palette::dim));
  }
  if (c.height >= 28) {
    std::string note = "Balance uses default controls only · Existing track names stay";
    if (!choice_.balance) note = "Keep current mixer settings on all strips";
    if (!locked && choice_.balance && (*choice_.tracks)[track_]) {
      auto gain = [&](MixerParam p, float proposed) {
        auto value = c.session.param({static_cast<uint16_t>(track_), p});
        return value == mixerParam(p).def ? proposed : value;
      };
      auto send = [](float db) { return db <= kFaderMinDb ? std::string("off") : volume(db); };
      note = "Fader " + volume(gain(kFader, role.level)) + "   Pan " + decimal(gain(kPan, role.pan)) + "   Delay " +
             send(gain(kSendA, role.delay)) + "   Reverb " + send(gain(kSendB, role.reverb));
    }
    body.push_back(text(" " + fit(note, c.width - 2)) | color(palette::lilac));
  }
  if (c.height >= 32) {
    body.push_back(hbox({button(',', ",", palette::value), button('.', ". Swap", palette::value),
                         button('l', "l Controller", palette::green, listening_ && mode_ == Mode::Controller),
                         button('o', "o Original", palette::dim), button('[', "[", palette::value),
                         button(']', sound ? "] Chord" : "] Pad", palette::value)}));
  }
  auto hint = !status_.empty() ? status_
              : selected == 0  ? "Choose a free track · x includes · Esc cancels"
              : locked         ? "Existing tracks stay · x includes free tracks"
              : sound          ? ", . Swap & pin   c Chord   l MIDI   b Mix   Esc Cancel"
                               : ", . Swap & pin   [ ] Pads   l MIDI   b Mix   Esc Cancel";
  body.push_back(text(" " + fit(hint, c.width - 2)) | color(status_.empty() ? palette::dim : palette::accent));
  return vbox(body);
}
}  // namespace ion::ui
