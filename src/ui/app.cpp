// The app shell: header, screens, status line, hint bar, overlays, global keys
// (HANDOFF §8, DECISIONS D-06) and piano mode.

#include "ui/app.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <filesystem>
#include <future>
#include <thread>

#include <ftxui/component/component.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/terminal.hpp>
#include <ftxui/screen/string.hpp>

#include "audio/pipewire_out.h"
#include "core/version.h"
#include "engine/module.h"
#include "engine/drum/drum_engine.h"
#include "engine/sampler/sampler_engine.h"
#include "library/fm_library.h"
#include "midi/alsa_seq_in.h"
#include "project/session.h"
#include "ui/fm_browse.h"
#include "ui/freezer.h"
#include "ui/guide.h"
#include "ui/instruments.h"
#include "ui/key_state.h"
#include "ui/timing_panel.h"
#include "ui/midi_panel.h"
#include "ui/proposal_panel.h"
#include "ui/history_panel.h"
#include "ui/check_panel.h"
#include "ui/cue_panel.h"
#include "ui/pattern_panel.h"
#include "ui/sample_browse.h"
#include "ui/sample_panel.h"
#include "ui/piano.h"
#include "project/live.h"
#include <nlohmann/json.hpp>
#include "ui/studio.h"
#include "ui/theme.h"

namespace ion::ui {
namespace {

using namespace ftxui;
using Clock = std::chrono::steady_clock;

constexpr int kScreenCount = static_cast<int>(ScreenId::Count);
constexpr uint8_t kAuditionNote = 60;  // C3

const char* screenLabel(ScreenId id) {
  static constexpr const char* names[] = {"tracks", "instrument", "mixer", "effects", "record", "library", "settings", "modulation",
                                          "tracker", "arrange", "chords", "automation", "clips", "master", "export"};
  static_assert(std::size(names) == kScreenCount);
  return names[static_cast<int>(id)];
}

std::string describeMidi(const MidiMessage& m) {
  char buf[64];
  const int ch = m.channel() + 1;
  switch (m.type()) {
    case 0x90:
      if (m.data2 == 0) std::snprintf(buf, sizeof buf, "note off  ch%02d %s", ch, noteName(m.data1).c_str());
      else std::snprintf(buf, sizeof buf, "note on   ch%02d %s vel %d", ch, noteName(m.data1).c_str(), m.data2);
      return buf;
    case 0x80: std::snprintf(buf, sizeof buf, "note off  ch%02d %s", ch, noteName(m.data1).c_str()); return buf;
    case 0xB0: std::snprintf(buf, sizeof buf, "cc        ch%02d #%d = %d", ch, m.data1, m.data2); return buf;
    case 0xC0: std::snprintf(buf, sizeof buf, "program   ch%02d %d", ch, m.data1 + 1); return buf;
    case 0xE0: std::snprintf(buf, sizeof buf, "bend      ch%02d %+d", ch, ((m.data2 << 7) | m.data1) - 8192); return buf;
    case 0xD0: std::snprintf(buf, sizeof buf, "pressure  ch%02d %d", ch, m.data1); return buf;
    default: break;
  }
  switch (m.status) {
    case 0xF8: return "clock";
    case 0xFA: return "start";
    case 0xFB: return "continue";
    case 0xFC: return "stop";
    case 0xF2: std::snprintf(buf, sizeof buf, "song position %d", m.data1 | (m.data2 << 7)); return buf;
    default: break;
  }
  std::snprintf(buf, sizeof buf, "0x%02X", m.status);
  return buf;
}

class App {
  enum class Overlay { None, Help, Timing, Monitor, EnginePicker, Prompt, Quit, Recovery, External, Proposals, History, Check, Patterns, Samples, MidiOut, Cues };

 public:
  App(Session& session, Module& module, PipeWireOutput* audio, AlsaSeqInput* midi, AlsaSeqOutput* output=nullptr)
      : ctx_(session, module, audio, midi),
        piano_(session.config().lowerRow, session.config().upperRow, session.config().gateMs) {
    timing_.init(ctx_);
    ctx_.fm = &fm_;
    midiPort_=output;
    ctx_.samples = &samples_;
    screens_[static_cast<int>(ScreenId::Tracker)] = makeTrackerScreen();
    screens_[static_cast<int>(ScreenId::Arrange)] = makeArrangeScreen();
    screens_[static_cast<int>(ScreenId::Chords)] = makeChordsScreen();
    screens_[static_cast<int>(ScreenId::Automation)] = makeAutomationScreen();
    screens_[static_cast<int>(ScreenId::Clips)] = makeClipsScreen();
    screens_[static_cast<int>(ScreenId::Master)] = makeMasterScreen();
    screens_[static_cast<int>(ScreenId::Export)] = makeExportScreen();
    screens_[static_cast<int>(ScreenId::Tracks)] = makeTracksScreen();
    screens_[static_cast<int>(ScreenId::Instrument)] = makeInstrumentScreen();
    screens_[static_cast<int>(ScreenId::Mixer)] = makeMixerScreen();
    screens_[static_cast<int>(ScreenId::Fx)] = makeFxScreen();
    screens_[static_cast<int>(ScreenId::Rec)] = makeRecScreen();
    screens_[static_cast<int>(ScreenId::Library)] = makeLibraryScreen();
    screens_[static_cast<int>(ScreenId::Settings)] = makeSettingsScreen();
    screens_[static_cast<int>(ScreenId::Mod)] = makeModScreen();
  }

  // Let ion-song (and the agent using it) work on what's open here.
  void openLive() {
    live_ = std::make_unique<live::Host>(
        ctx_.session,
        [this](nlohmann::json& out) {
          const auto& tr = ctx_.module.transport();
          ctx_.cursor.sync(ctx_.session);
          out["screen"] = screenLabel(current_);
          out["track"] = ctx_.track + 1;
          out["row"] = ctx_.cursor.global(ctx_.session);
          out["pattern"] = pattern(ctx_).id;
          out["pattern_row"] = ctx_.cursor.row;
          out["playing"] = tr.playing.load();
          if (tr.playing.load()) out["playing_row"] = tr.global.load();
        },
        [this](const nlohmann::json& request) { liveControl(request); });
  }

  ~App() {
    timing_.save(ctx_);
    ctx_.module.spectrum().stop();
    ctx_.module.insertMonitor().clear();
    if (overlay_ == Overlay::Proposals || overlay_ == Overlay::History || overlay_ == Overlay::External) ctx_.module.monitor().comparison().stop();
    ctx_.session.stopMixPreview();
    if (import_.valid()) {
      importProgress_.cancel = true;
      import_.wait();
    }
  }

  void show(ScreenId id) {
    if (id == current_) return;
    releasePiano();
    leader_ = false;
    const auto channel = screen().focusedScope(ctx_);
    const auto slot = id == ScreenId::Fx ? screen().focusedInsert(ctx_) : std::nullopt;
    screen().leave(ctx_);
    current_ = id;
    if (channel) screen().focusChannel(ctx_, *channel);
    if (channel && slot) screen().focusInsert(ctx_, *channel, *slot);
    ctx_.cursor.sync(ctx_.session);
  }
  void selectTrack(int t) { ctx_.track = std::clamp(t, 0, ctx_.session.trackCount() - 1); }
  // Whether letters play notes on this page, rather than being its shortcuts.
  void setPiano(bool on) {
    if (!on) releasePiano();
    leader_ = false;
    letters_[static_cast<std::size_t>(current_)] = on ? 1 : 0;
  }
  // The program as it runs: letters play notes where there's something to
  // play, and last as long as their key is held.
  void openKeyboard() {
    const char* letters = std::getenv("ION_LETTERS");  // 0: letters are only shortcuts (the terminal tests)
    live = !letters || std::string_view(letters) != "0";
    keyState_ = KeyState::open();
    if (keyState_) piano_.watch([this](char key) { return keyState_->down(key); });
  }
  bool live = false;
  bool holding() const { return piano_.holding(); }
  // Let go of the notes whose keys are up.
  void pollKeys() {
    for (uint8_t n : piano_.expired(Clock::now())) keyUp(n);
  }
  void showHelp(bool search = false) {
    guide_.open(screen().guide(ctx_), commands(), search);
    overlay_ = Overlay::Help;
  }
  void offerRecovery() {
    const auto& s = ctx_.session;
    if (!readFile(s.paths().autosaveFile(s.name()), offeredRecovery_)) {
      flash("Could not read the autosave · file kept");
      return;
    }
    overlay_ = Overlay::Recovery;
  }
  void flash(const std::string& msg, int ms = 3000) {
    flash_ = msg;
    flashUntil_ = Clock::now() + std::chrono::milliseconds(ms);
  }
  bool quitRequested() const { return quit_; }
  void settleSamples() {
    if (overlay_ == Overlay::Samples) samplePanel_.settle(ctx_);
  }

  // Whether anything on screen is moving (D-62): sound, meters falling back,
  // the clock, a take, modulation, a message that will disappear, notes
  // waiting for their gate. When nothing is, the app redraws 4 times a second
  // instead of 30 (a full redraw is a full-screen write to the terminal).
  bool animating() const {
    if (overlay_ == Overlay::Samples && samplePanel_.active()) return true;
    if ((overlay_ == Overlay::History && versions_.busy()) || (overlay_ == Overlay::Proposals && proposals_.busy()) || (overlay_ == Overlay::External && externalPlayer_.busy())) return true;
    if (ctx_.module.transport().playing.load() || screens_[static_cast<int>(current_)]->active()) return true;
    const ModuleStatus& st = ctx_.module.status();
    auto loud = [](const MeterStatus& m) {
      return m.peakLeft.load(std::memory_order_relaxed) > 1e-5f || m.peakRight.load(std::memory_order_relaxed) > 1e-5f;
    };
    if (st.voices.load(std::memory_order_relaxed) > 0 || st.running.load(std::memory_order_relaxed) || loud(st.master)) return true;
    for (int t = 0; t < ctx_.session.trackCount(); ++t)
      if (loud(st.track[static_cast<std::size_t>(t)])) return true;
    for (const MeterStatus& m : st.returns)
      if (loud(m)) return true;
    // Modulation moves markers (and the Mod screen's sources) only for the
    // selected track, on the screens that draw them; elsewhere it's heard, not seen.
    if (current_ == ScreenId::Mod || current_ == ScreenId::Instrument || current_ == ScreenId::Tracks || current_ == ScreenId::Fx) {
      if (current_ == ScreenId::Mod) return true;  // the LFOs' live output
      for (const auto& r : st.modLive[static_cast<std::size_t>(ctx_.track)])
        if (r.load(std::memory_order_relaxed) >= 0) return true;
    }
    const Session& s = ctx_.session;
    return Clock::now() < flashUntil_ || s.take() || s.samplesLoading() > 0 || st.previewing.load(std::memory_order_relaxed) ||
           !auditionOffs_.empty() || piano_.holding() || import_.valid() || freezer_.busy() || overlay_ == Overlay::Monitor || s.learning().has_value();
  }

  // ---- frame ----

  Element render(int width, int height) {
    ctx_.width = width;
    ctx_.height = height;
    ctx_.piano = lettersPlay();
    ctx_.hits.clear();
    ctx_.cursor.sync(ctx_.session);
    if (overlay_ == Overlay::Help || overlay_ == Overlay::Proposals || overlay_ == Overlay::History ||
        overlay_ == Overlay::Check || overlay_ == Overlay::Patterns || overlay_ == Overlay::Samples || overlay_==Overlay::MidiOut ||
        overlay_ == Overlay::Cues) {
      auto top = header();
      overlayHits_ = 0;  // the pages in the header stay clickable
      auto controls = hintBar(currentHints(), width, [this](Element e, const Hint& h) { return hintButton(std::move(e), h); });
      auto page = overlay_ == Overlay::Help ? guide_.render(ctx_) :
                  overlay_ == Overlay::Check ? doctor_.render(ctx_) :
                  overlay_ == Overlay::Cues ? cues_.render(ctx_) :
                  overlay_ == Overlay::Samples ? samplePanel_.render(ctx_) :
                  overlay_ == Overlay::MidiOut ? midiPanel_.render(ctx_) :
                  overlay_ == Overlay::Patterns ? pool_.render(ctx_) :
                  overlay_ == Overlay::History ? versions_.render(ctx_) : proposals_.render(ctx_);
      return vbox({top, page | flex, statusLine(), controls}) | bgcolor(palette::bg) | color(palette::text);
    }
    Element body = screen().render(ctx_);
    Element hints = hintBar(currentHints(), width, [this](Element e, const Hint& h) { return hintButton(std::move(e), h); });
    Element frame = vbox({header(), body | flex, statusLine(), hints}) | bgcolor(palette::bg) | color(palette::text);
    overlayHits_ = ctx_.hits.size();
    if (overlay_ != Overlay::None) {
      // A one-cell margin keeps the overlay's border from fusing with the
      // pane borders underneath (FTXUI joins adjacent box-drawing characters).
      Element o = vbox({text(""), hbox({text(" "), overlay(), text(" ")}), text("")}) | clear_under;
      frame = dbox({frame, o | center});
    }
    return frame;
  }

  Element hintButton(Element e, const Hint& h) {
    const auto key = hintKey(h.key);
    return key ? ctx_.button(std::move(e), *key) : e;
  }

  // ---- input ----

  bool onEvent(const Event& e) {
    if (e == Event::Custom) {
      tick();
      return true;
    }
    if (!e.is_mouse()) {
      stroke_.reset();
      drag_.reset();
    }
    ctx_.cursor.sync(ctx_.session);
    const bool handled = handleEvent(e);
    // Whatever that key or click changed is one undo step (D-54).
    ctx_.session.commitEdit();
    return handled;
  }

  // Ctrl+Z / Ctrl+Y and the header's ↶ ↷.
  void undo() {
    const std::string what = ctx_.session.undo();
    flash(what.empty() ? "nothing to undo" : "undid " + what);
  }
  void redo() {
    const std::string what = ctx_.session.redo();
    flash(what.empty() ? "nothing to redo" : "redid " + what);
  }

 private:
  void liveControl(const nlohmann::json& request) {
    auto& s = ctx_.session;
    const auto command = request.at("cmd").get<std::string>();
    if (command == "adopted") {
      flash(request.at("label").get<std::string>() + " · Ctrl+Z undoes");
      return;
    }
    if (command == "stop") {
      s.stop();
      return;
    }
    const int rows = s.song().totalRows();
    if (command != "play" && command != "show") throw std::invalid_argument("Unknown request " + command);
    if (s.take() || s.review()) throw std::invalid_argument("A recording is in progress in the program");
    if (request.contains("track")) ctx_.track = std::clamp(request.at("track").get<int>(), 1, ctx_.session.trackCount()) - 1;
    if (request.contains("row")) {
      const auto at = locateCue(s.song(), std::clamp(request.at("row").get<int>(), 0, rows - 1));
      ctx_.cursor.order = at.order;
      ctx_.cursor.repeat = at.repeat;
      ctx_.cursor.row = at.local;
    }
    if (command == "show") return;
    PlayRequest play{ctx_.cursor.global(s), LoopMode::Once};
    if (request.value("loop", false)) play.mode = LoopMode::Song;
    if (request.contains("end")) {
      play.mode = LoopMode::Range;
      play.from = play.row;
      play.end = std::clamp(request.at("end").get<int>(), play.from + 1, rows);
    }
    screen().stopAudition(ctx_);
    s.play(play);
  }
  void quitWithRecovery() {
    if (ctx_.session.autosaveIfNeeded(&quitError_)) {
      quit_ = true;
      return;
    }
    // Keep the live session available for retry or Save As.
    overlay_ = Overlay::Quit;
  }

  // Where a key comes from. Keys pressed can be notes or typed text; a click, a
  // command from the guide and Alt+letter always mean the shortcut. `Global`
  // skips what the page would do with it.
  enum class From { Keyboard, Command, Global };

  // Alt+a arrives as Escape and a.
  static std::optional<Event> altKey(const Event& e) {
    const std::string& in = e.input();
    if (e.is_character() || in.size() != 2 || in[0] != '\x1B' || in[1] <= ' ' || in[1] > '~' || in[1] == '[' || in[1] == 'O')
      return e == kAltO ? std::optional(Event::Character('O')) : std::nullopt;
    return Event::Character(in[1]);
  }

  // Whether letters are notes right now. `writing` pages always take notes.
  bool lettersPlay() {
    return overlay_ == Overlay::None && !screen().reviewing() && !screen().capturesText(ctx_) &&
           (lettersOn() || screen().writing());
  }
  bool lettersOn() const {
    if (const int8_t set = letters_[static_cast<std::size_t>(current_)]; set >= 0) return set > 0;
    return live && ctx_.session.config().letterNotes && (current_ == ScreenId::Tracker || current_ == ScreenId::Instrument);
  }

  // A key while letters play notes. False: it isn't one for the keyboard.
  bool pianoEvent(const Event& e) {
    if (!e.is_character() || e.character().size() != 1) return false;
    const char k = e.character()[0];
    if (leader_) {
      leader_ = false;
      if (k == '`') {
        setPiano(false);
        flash("Letters are shortcuts on this page · ` plays notes again");
      } else {
        handleEvent(e, From::Command);
      }
      return true;
    }
    if (k == '`') {
      leader_ = true;
      return true;
    }
    if (screen().writing() && screen().typesValue(ctx_, e)) return true;
    if (current_ != ScreenId::Tracker) {
      int& octave = ctx_.octaveHere();
      if (k == '[' || k == ']') {
        octave = std::clamp(octave + (k == '[' ? -1 : 1), Piano::kLowestOctave, Piano::kHighestOctave);
        return true;
      }
      if (k == '\\') {
        piano_.cycleVelocity();
        return true;
      }
    }
    if (!piano_.isPianoKey(k)) return false;
    piano_.setOctave(ctx_.octaveHere());
    if (auto n = piano_.press(k, Clock::now(), screen().writing())) keyDown(n->note, n->velocity);
    return true;
  }

  void keyDown(uint8_t pitch, int velocity) {
    if (keys_[pitch].track >= 0) keyUp(pitch);
    const auto play = screen().keyPlay(ctx_);
    const int sounds = pitch + play.transpose;
    if (auto issue = auditionProblem(ctx_, ctx_.track); !issue.empty()) flash(issue);
    else if (sounds < 0 || sounds > 127) flash("Section transpose would silence this key");
    else {
      keys_[pitch] = {ctx_.track, static_cast<uint8_t>(sounds)};
      ctx_.session.trackMidi(ctx_.track, {0x90, keys_[pitch].note, static_cast<uint8_t>(play.velocity > 0 ? play.velocity : velocity)});
    }
    screen().key(ctx_, pitch, true);
    if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
  }
  void keyUp(uint8_t pitch) {
    if (auto& k = keys_[pitch]; k.track >= 0) {
      if (k.track < ctx_.session.trackCount()) ctx_.session.trackMidi(k.track, {0x80, k.note, 0});
      k.track = -1;
    }
    screen().key(ctx_, pitch, false);
  }

  bool handleEvent(const Event& e, From from = From::Keyboard) {
    if (const auto shortcut = altKey(e)) return handleEvent(*shortcut, From::Command);
    const bool global = from == From::Global;
    if (e == Event::CtrlC && screen().reviewing()) {
      flash("Finish the current review or press Esc to cancel");
      return true;
    }
    if (e == Event::CtrlC) {
      if (finishRecordingFirst()) return true;
      quitWithRecovery();
      return true;
    }
    if (e.is_mouse()) return mouseEvent(Event(e).mouse());
    if (e == Event::F8) {
      screen().stopAudition(ctx_);
      if (overlay_ == Overlay::Samples) return overlayEvent(e);
      if (overlay_ == Overlay::Patterns) pool_.handle(ctx_, e);
      if (overlay_ == Overlay::Proposals || overlay_ == Overlay::History || overlay_ == Overlay::External) overlayEvent(e);
      ctx_.session.stop();
      return true;
    }
    // Saving works everywhere but in the questions that are about saving.
    if (e == Event::CtrlS && overlay_ != Overlay::Quit && overlay_ != Overlay::Recovery && overlay_ != Overlay::External) {
      save();
      return true;
    }
    if (e == Event::CtrlK && overlay_ != Overlay::Help && pageOverlay() && closeOverlay()) {
      showHelp(true);
      return true;
    }
    if (e == Event::CtrlQ && (overlay_ == Overlay::None || (pageOverlay() && closeOverlay()))) {
      askQuit();
      return true;
    }
    if (overlay_ != Overlay::None) return overlayEvent(e);
    if (e == Event::F1 || e == Event::CtrlK) {
      showHelp(e == Event::CtrlK);
      return true;
    }
    if (e == kAltLeft || e == kAltRight) {
      turnPage(e == kAltLeft ? -1 : 1);
      return true;
    }
    if (screen().reviewing() && screen().beforeGlobal(ctx_, e)) { handleRequest(); return true; }
    if (e == Event::ArrowUpCtrl || e == Event::ArrowDownCtrl) {
      selectTrack(ctx_.track + (e == Event::ArrowUpCtrl ? -1 : 1));
      return true;
    }
    if (e == Event::CtrlZ) {
      undo();
      return true;
    }
    if (e == Event::CtrlY) {
      redo();
      return true;
    }

    Session& s = ctx_.session;
    if (s.learning() && e == Event::Escape) {
      s.cancelLearn();
      flash("learn cancelled");
      return true;
    }

    if (e == Event::F5 || e == Event::F6 || e == Event::F7 || e == Event::F10 || e == Event::CtrlR)
      screen().stopAudition(ctx_);
    if (e == Event::F5) { s.play(); return true; }
    if (e == Event::F6) { playCursor(ctx_); return true; }
    if (e == Event::F7) { playCursor(ctx_,LoopMode::Pattern); return true; }
    if(e==Event::F11 || e==Event::F12 || e==Event::ArrowLeftCtrl || e==Event::ArrowRightCtrl){
      const bool right=e==Event::F12 || e==Event::ArrowRightCtrl;
      const auto& tr=ctx_.module.transport();
      const bool running=tr.playing.load() && !tr.preview.load() && !s.followsClock() && !s.take();
      const auto& song=s.song();
      ctx_.cursor.sync(s);
      const int at=running?tr.global.load():ctx_.cursor.global(s);
      const Cue* chosen=nullptr;
      const Cue* wrap=nullptr;
      for(const auto& cue:song.cues) {
        if(cue.row<0)continue;
        if(!wrap || !right)wrap=&cue;
        if(right && cue.row>at){chosen=&cue;break;}
        if(!right && cue.row<at)chosen=&cue;
      }
      if(!chosen)chosen=wrap;
      if(!chosen){flash("Ctrl+N adds markers and tasks");return true;}
      auto target=locateCue(song,chosen->row);
      ctx_.cursor.order=target.order;
      ctx_.cursor.repeat=target.repeat;
      ctx_.cursor.row=target.local;
      if (running) {
        PlayRequest resume{chosen->row,LoopMode::Once};
        resume.countBars = 0;
        s.play(resume);
      }
      flash("Cue · "+chosen->title);
      return true;
    }
    if (e == Event::F10) {
      s.followClock(!s.followsClock());
      flash(s.followsClock() ? "MIDI sync armed · send Start or Continue · F10 exits"
                             : "Internal transport");
      return true;
    }
    if (e == Event::CtrlE) {
      if (ctx_.module.monitor().comparison().playing()) screen().stopAudition(ctx_);
      overlay_ = Overlay::Timing;
      return true;
    }
    if (e == Event::CtrlL) {
      timing_.toggle(ctx_);
      handleRequest();
      return true;
    }
    if (e == Event::CtrlW) {
      if (finishRecordingFirst()) return true;
      if (current_ != ScreenId::Tracker) show(ScreenId::Tracker);
      screen().beforeGlobal(ctx_, e);
      handleRequest();
      return true;
    }
    const bool samples=e==Event::CtrlB || (current_==ScreenId::Library && !lettersPlay() && !screen().capturesText(ctx_) && e==Event::Character('b'));
    if (samples || e == Event::CtrlT || e == Event::CtrlP || e == Event::CtrlD || e == Event::F2 || e==Event::CtrlO || e==Event::CtrlN) {
      if (finishRecordingFirst()) return true;
      releasePiano();
      screen().leave(ctx_);
      if(e==Event::CtrlN){
        cues_.open(ctx_);
        overlay_=Overlay::Cues;
      } else if(e==Event::CtrlO) {
        midiPanel_.open(ctx_,midiPort_);
        overlay_=Overlay::MidiOut;
      } else if (samples) {
        samplePanel_.open(ctx_,current_==ScreenId::Clips);
        overlay_=Overlay::Samples;
      } else if (e == Event::F2) {
        pool_.open(ctx_);
        overlay_ = Overlay::Patterns;
      } else if (e == Event::CtrlD) {
        doctor_.open(ctx_);
        overlay_ = Overlay::Check;
      } else if (e == Event::CtrlT) {
        versions_.open(ctx_);
        overlay_ = Overlay::History;
      } else {
        proposals_.open(ctx_);
        overlay_ = Overlay::Proposals;
      }
      return true;
    }
    if (e == Event::CtrlG) {
      if (!finishRecordingFirst()) openExternal();
      return true;
    }
    if (e == Event::CtrlR) {
      if (finishRecordingFirst()) return true;
      if (s.dirty()) { flash("Save your edits before reloading"); return true; }
      std::string error;
      if (s.changedOnDisk()) {
        external_ = s.reviewExternal();
        applyExternal();
      } else if (!s.load(s.name(),error)) flash(error);
      else {
        diskChanged_ = false;
        ctx_.cursor.sync(s);
        flash("Reloaded " + s.name());
      }
      return true;
    }
    if (from == From::Keyboard && lettersPlay() && pianoEvent(e)) return true;
    leader_ = false;

    if (!global && !screen().reviewing() && screen().beforeGlobal(ctx_,e)) { handleRequest(); return true; }
    // A screen taking typed text (the FM filter) gets letters before they're shortcuts.
    if (from == From::Keyboard && screen().capturesText(ctx_) && (e.is_character() || e == Event::Backspace)) return dispatchToScreen(e);

    if (e.is_character()) {
      const std::string& c = e.character();
      if (c.size() == 1) {
        switch (c[0]) {
          case 'S': show(ScreenId::Tracker); return true;
          case 'A': show(ScreenId::Arrange); return true;
          case 'C': show(ScreenId::Chords); return true;
          case 'D': showClips(); return true;
          case 'B': show(ScreenId::Master); return true;
          case 'E': show(ScreenId::Export); return true;
          case 'U':
            if (auto ref = screen().focusedParam(ctx_)) ctx_.cursor.automationKey = s.paramKey(*ref);
            show(ScreenId::Automation);
            return true;
          case 'T': show(ScreenId::Tracks); return true;
          case 'I': show(ScreenId::Instrument); return true;
          case 'O': show(ScreenId::Mod); return true;
          case 'M': show(ScreenId::Mixer); return true;
          case 'F': show(ScreenId::Fx); return true;
          case 'R': show(ScreenId::Rec); return true;
          case 'L': show(ScreenId::Library); return true;
          case ',': show(ScreenId::Settings); return true;
          case '?': showHelp(); return true;
          case '~': overlay_ = Overlay::Monitor; return true;
          case '`': setPiano(true); return true;
          case 'p':
            screen().stopAudition(ctx_);
            s.panic();
            flash("panic: all notes off");
            return true;
          case 'q': askQuit(); return true;
          case 'w': save(); return true;
          case 'W': startSaveAs(); return true;
          case 'l': startLearn(); return true;
          case 'v': startModulate(); return true;
          case 'm':
          case 's': {
            const int scope = screen().focusedScope(ctx_).value_or(ctx_.track);
            if (scope == kMasterScope) return true;                    // the master has neither
            if (c[0] == 's' && !canSolo(scope)) return true;      // returns are solo-safe
            s.nudgeParam({static_cast<uint16_t>(scope), c[0] == 'm' ? kMute : kSolo}, 1, false);
            return true;
          }
          case ' ':
            if (!screen().audition(ctx_)) audition();
            handleRequest();
            return true;
          default:
            if (const auto track = trackKey(ctx_, e)) {
              ctx_.track = *track;
              return true;
            }
            if (c[0] >= '1' && c[0] <= '8') return true;
        }
      }
    }
    if (dispatchToScreen(e)) return true;
    if (e == Event::Escape && current_ != ScreenId::Tracker) {
      show(ScreenId::Tracker);
      return true;
    }
    return false;
  }

  // Audio clips, with the kind of clip that starts at the tracker's cursor.
  void showClips() {
    if (current_ == ScreenId::Tracker) {
      const auto& local = pattern(ctx_);
      auto begins = [&](const std::vector<Clip>& clips, int at) {
        return std::any_of(clips.begin(), clips.end(), [&](const Clip& a) {
          return a.track == ctx_.track && static_cast<int>(a.row) == at;
        });
      };
      const bool whole = begins(ctx_.session.song().clips, ctx_.cursor.global(ctx_.session));
      if (whole != begins(local.clips, ctx_.cursor.row)) ctx_.cursor.songClips = whole;
    }
    show(ScreenId::Clips);
  }

  // ---- pages ----

  // The panels that fill the window are pages like the screens.
  bool pageOverlay() const {
    switch (overlay_) {
      case Overlay::Help: case Overlay::Proposals: case Overlay::History: case Overlay::Check: case Overlay::Patterns:
      case Overlay::Samples: case Overlay::MidiOut: case Overlay::Cues: return true;
      default: return false;
    }
  }
  // Backs out as Escape does, step by step. False if something needs an answer first.
  bool closeOverlay() {
    for (int i = 0; i < 6 && overlay_ != Overlay::None; ++i) overlayEvent(Event::Escape);
    return overlay_ == Overlay::None;
  }

  struct Page {
    int space;
    const char* name;
    const char* brief;
    const char* key;  // a letter of the name, or shown after it
    Event event;
    ScreenId screen;
    Overlay overlay;
    const char* about;
  };
  static constexpr std::array<const char*, 5> kSpaces = {"Song", "Edit", "Sound", "Mix", "Browse"};
  static const std::vector<Page>& pages() {
    static const std::vector<Page> all = {
        {0, "Arrange", "Arrange", "A", Event::Character('A'), ScreenId::Arrange, Overlay::None, "order of patterns, tempo, swing, MIDI import"},
        {0, "Chords", "Chords", "C", Event::Character('C'), ScreenId::Chords, Overlay::None, "scales, voicings and progressions"},
        {0, "Patterns", "Patterns", "F2", Event::F2, ScreenId::Count, Overlay::Patterns, "compare, combine and reuse patterns"},
        {0, "Cues", "Cues", "^N", Event::CtrlN, ScreenId::Count, Overlay::Cues, "markers, notes and tasks"},
        {1, "Sequence", "Seq", "S", Event::Character('S'), ScreenId::Tracker, Overlay::None, "tracker and note grid"},
        {1, "Audio", "Audio", "d", Event::Character('D'), ScreenId::Clips, Overlay::None, "place, trim and stretch audio clips"},
        {1, "Automation", "Auto", "u", Event::Character('U'), ScreenId::Automation, Overlay::None, "curves for the focused control"},
        {1, "Record", "Rec", "R", Event::Character('R'), ScreenId::Rec, Overlay::None, "capture audio and review takes"},
        {2, "Tracks", "Tracks", "T", Event::Character('T'), ScreenId::Tracks, Overlay::None, "add, copy, move and remove tracks; instruments and MIDI channels"},
        {2, "Instrument", "Instr", "I", Event::Character('I'), ScreenId::Instrument, Overlay::None, "edit the synth, drum kit or sample"},
        {2, "Modulation", "Mod", "o", Event::Character('O'), ScreenId::Mod, Overlay::None, "LFOs, envelopes and their routes"},
        {2, "Fx", "Fx", "F", Event::Character('F'), ScreenId::Fx, Overlay::None, "EQ and inserts"},
        {2, "MIDI", "MIDI", "^O", Event::CtrlO, ScreenId::Count, Overlay::MidiOut, "external synths, CC knobs and clock"},
        {3, "Mixer", "Mixer", "M", Event::Character('M'), ScreenId::Mixer, Overlay::None, "faders, sends, EQ, routing and spectrum"},
        {3, "Bus", "Bus", "B", Event::Character('B'), ScreenId::Master, Overlay::None, "mastering, loudness, width and reference"},
        {3, "Check", "Check", "^D", Event::CtrlD, ScreenId::Count, Overlay::Check, "project doctor: silence, voice limits, missing files, automation"},
        {3, "Export", "Export", "E", Event::Character('E'), ScreenId::Export, Overlay::None, "analyze; render WAV, stems or MIDI"},
        {4, "Library", "Library", "L", Event::Character('L'), ScreenId::Library, Overlay::None, "projects, sounds and FM banks"},
        {4, "Samples", "Samples", "^B", Event::CtrlB, ScreenId::Count, Overlay::Samples, "find samples; load them or place them as clips"},
        {4, "Versions", "Vers", "^T", Event::CtrlT, ScreenId::Count, Overlay::History, "checkpoints, earlier saves and recovery"},
        {4, "Proposals", "Inbox", "^P", Event::CtrlP, ScreenId::Count, Overlay::Proposals, "edits waiting for your answer"},
        {4, "Settings", "Set", ",", Event::Character(','), ScreenId::Settings, Overlay::None, "audio, MIDI, keyboard and sample folders"},
    };
    return all;
  }
  // The inbox has a tab while something waits in it.
  bool offered(std::size_t index) const {
    return pages()[index].overlay != Overlay::Proposals || proposals_.pending() || overlay_ == Overlay::Proposals;
  }
  std::size_t pageIndex() const {
    const auto& all = pages();
    const bool panel = overlay_ != Overlay::None && overlay_ != Overlay::Help && pageOverlay();
    for (std::size_t i = 0; i < all.size(); ++i)
      if (panel ? all[i].overlay == overlay_ : all[i].overlay == Overlay::None && all[i].screen == current_) return i;
    return 0;
  }
  // Opens a page whatever is going on, unless that needs an answer first.
  void go(std::size_t index) {
    const Page& page = pages()[index];
    if (!closeOverlay()) return;
    for (int i = 0; i < 6 && screen().reviewing(); ++i) {
      screen().beforeGlobal(ctx_, Event::Escape);
      handleRequest();
    }
    if (screen().reviewing()) {
      flash("Finish this first, or cancel it with Esc");
      return;
    }
    handleEvent(page.event, From::Global);
    if (page.overlay == Overlay::None && page.screen != current_) show(page.screen);
    lastPage_[static_cast<std::size_t>(page.space)] = index;
  }
  void goSpace(int space) {
    std::size_t to = lastPage_[static_cast<std::size_t>(space)];
    if (pages()[to].space != space)
      for (to = 0; pages()[to].space != space;) ++to;
    go(to);
  }
  void turnPage(int direction) {
    const auto& all = pages();
    const std::size_t at = pageIndex();
    std::vector<std::size_t> here;
    std::size_t place = 0;
    for (std::size_t i = 0; i < all.size(); ++i)
      if (all[i].space == all[at].space && offered(i)) {
        if (i == at) place = here.size();
        here.push_back(i);
      }
    go(here[(place + here.size() + static_cast<std::size_t>(direction + 1) - 1) % here.size()]);
  }

  // What the guide offers besides keys.
  std::vector<Guide::Command> commands() {
    std::vector<Guide::Command> out;
    for (std::size_t i = 0; i < pages().size(); ++i) {
      const Page& p = pages()[i];
      const std::string key = p.key[1] ? p.key : std::string(1, static_cast<char>(std::toupper(p.key[0])));
      out.push_back({Guide::Pages, {key, std::string(p.name) + " · " + p.about}, [this, i] { go(i); }});
    }
    const auto track = [&](std::string key, std::string label, TrackEdit what) {
      out.push_back({Guide::Tracks, {std::move(key), std::move(label)}, [this, what] {
                       editTrack(ctx_, what);
                       if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
                     }});
    };
    track("", "Add a track", TrackEdit::Add);
    track("", "Duplicate this track", TrackEdit::Duplicate);
    track("", "Remove this track", TrackEdit::Remove);
    track("", "Move this track up", TrackEdit::Up);
    track("", "Move this track down", TrackEdit::Down);
    for (int t = 0; t < ctx_.session.trackCount(); ++t)
      out.push_back({Guide::Tracks, {std::to_string(t + 1), "Go to track " + std::to_string(t + 1) + " · " + trackLabel(ctx_, t)},
                     [this, t] { selectTrack(t); }});
    return out;
  }

  void askQuit() {
    if (finishRecordingFirst()) return;
    quitError_.clear();
    if (ctx_.session.dirty()) overlay_ = Overlay::Quit;
    else quit_ = true;
  }

  bool finishRecordingFirst() {
    const auto& s = ctx_.session;
    if (!s.take() && !s.review()) return false;
    overlay_ = Overlay::None;
    show(ScreenId::Rec);
    flash(s.review() ? "Place the slices or press Esc to keep only the recording"
                     : "Finish the take with r or cancel with Esc before leaving the project");
    return true;
  }

  void openExternal() {
    externalPlayer_.reset(ctx_);
    external_ = ctx_.session.reviewExternal();
    reviewOffset_ = 0;
    if (!external_.error.empty() && external_.changes.empty()) {
      flash(external_.error);
      external_ = {};
      return;
    }
    overlay_ = Overlay::External;
  }

  void applyExternal() {
    externalPlayer_.leave(ctx_);
    auto& s = ctx_.session;
    std::string error;
    const auto cursor = ctx_.cursor;
    if (!s.acceptExternal(external_, error)) flash(error);
    else {
      diskChanged_ = false;
      ctx_.cursor = cursor;
      ctx_.cursor.generation = s.projectGeneration();
      ctx_.cursor.sync(s);
      flash(external_.merging ? "Merged external edits · Ctrl+S saves · Ctrl+Z undoes" : "Reloaded " + s.name());
    }
    external_ = {};
    overlay_ = Overlay::None;
  }

  void watchProject() {
    const auto& s = ctx_.session;
    const auto now = Clock::now();
    if (now < nextCheck_ && watchedGeneration_ == s.projectGeneration()) return;
    nextCheck_ = now + std::chrono::seconds(1);
    proposals_.poll(ctx_, watchedGeneration_ != s.projectGeneration() || watchedName_ != s.name());
    std::error_code ec;
    const auto file = s.paths().projectFile(s.name());
    const auto modified = std::filesystem::last_write_time(file, ec);
    if (watchedGeneration_ == s.projectGeneration() && watchedName_ == s.name() && modified == modified_) return;
    watchedGeneration_ = s.projectGeneration();
    watchedName_ = s.name();
    modified_ = modified;
    diskChanged_ = s.changedOnDisk();
    if (diskChanged_) flash(s.dirty() ? "Project changed on disk · Ctrl+G reviews · W saves a copy"
                                     : "Project changed on disk · Ctrl+G reviews · Ctrl+R reloads");
  }

  void tick() {
    Session& s = ctx_.session;
    s.tick();
    if (live_) live_->poll();
    freezer_.tick(ctx_);
    timing_.tick(ctx_);
    samplePanel_.tick(ctx_,overlay_==Overlay::Samples);
    if (overlay_ == Overlay::Proposals) proposals_.tick(ctx_);
    if (overlay_ == Overlay::History) versions_.tick(ctx_);
    if (overlay_ == Overlay::Check) doctor_.tick(ctx_);
    if (overlay_ == Overlay::External) externalPlayer_.tick(ctx_);
    watchProject();
    if (ctx_.audio && ctx_.audio->capturingInput() && (!s.take() || s.take()->source!=RecSource::Input))
      ctx_.audio->stopInput();
    ctx_.cursor.sync(s);
    if (overlay_ != Overlay::Proposals && overlay_ != Overlay::History && overlay_ != Overlay::Check &&
        overlay_ != Overlay::Patterns && overlay_ != Overlay::Samples && overlay_!=Overlay::MidiOut && overlay_!=Overlay::Cues)
      screen().tick(ctx_);
    handleRequest();
    if (std::string m = s.takeMessage(); !m.empty()) flash(m);
    const auto now = Clock::now();
    piano_.setGate(s.config().gateMs);
    pollKeys();
    std::erase_if(auditionOffs_, [&](const Audition& a) {
      if (a.off > now) return false;
      s.trackMidi(a.track,{0x80, a.note, 0});
      return true;
    });
    if (ctx_.midi) {
      while (auto m = ctx_.midi->monitor().pop()) {
        if (m->msg.status == 0xF8) {
          ++clockTicks_;
          continue;
        }
        if (!monitorStart_) monitorStart_ = m->timeNs;
        monitor_.push_back({static_cast<double>(m->timeNs - monitorStart_) / 1e9, ctx_.midi->clientName(m->client), m->msg});
        if (monitor_.size() > 20) monitor_.pop_front();
      }
    }
    if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
    pollImport();
  }

 private:
  // ---- mouse (D-55) ----

  // The smallest target under (x, y): a row wins over the pane it's in. With
  // an overlay up, only the overlay's own.
  const Hit* hitAt(int x, int y) const {
    const Hit* best = nullptr;
    long bestArea = 0;
    const std::size_t from = overlay_ != Overlay::None ? std::min(overlayHits_, ctx_.hits.size()) : 0;
    for (std::size_t i = from; i < ctx_.hits.size(); ++i) {
      const Hit& h = ctx_.hits[i];
      if (!h.box.Contain(x, y)) continue;
      const long area = static_cast<long>(h.box.x_max - h.box.x_min + 1) * (h.box.y_max - h.box.y_min + 1);
      if (!best || area <= bestArea) {
        best = &h;
        bestArea = area;
      }
    }
    return best;
  }

  bool mouseEvent(const Mouse& m) {
    // A 2-D gesture stays anchored to the surface on mouse down, even if a
    // redraw changes the geometry of the current frame.
    if (stroke_) {
      if (m.button == Mouse::Left && m.motion == Mouse::Moved) {
        const auto& box = stroke_->box;
        stroke_->stroke(ctx_, std::clamp(m.x,box.x_min,box.x_max)-box.x_min,
                        std::clamp(m.y,box.y_min,box.y_max)-box.y_min);
        handleRequest();
        return true;
      }
      stroke_.reset();
    }
    // A drag in progress follows the pointer wherever it goes.
    if (drag_) {
      if (m.button == Mouse::Left && m.motion == Mouse::Moved) {
        const int cells = drag_->vertical ? drag_->origin - m.y : m.x - drag_->origin;
        const Event more = drag_->vertical ? (m.shift ? kShiftUp : Event::ArrowUp) : (m.shift ? kShiftRight : Event::ArrowRight);
        const Event less = drag_->vertical ? (m.shift ? kShiftDown : Event::ArrowDown) : (m.shift ? kShiftLeft : Event::ArrowLeft);
        while (drag_->steps < cells) {
          ++drag_->steps;
          handleEvent(more);
        }
        while (drag_->steps > cells) {
          --drag_->steps;
          handleEvent(less);
        }
        return true;
      }
      if (m.motion == Mouse::Released) {
        drag_.reset();
        return true;
      }
    }
    if (m.motion == Mouse::Released || m.motion == Mouse::Moved) return false;

    const Hit* h = hitAt(m.x, m.y);
    if (!h) {
      // A click outside an overlay that's only showing something closes it.
      if (m.button == Mouse::Left && (overlay_ == Overlay::Help || overlay_ == Overlay::Monitor || overlay_ == Overlay::EnginePicker))
        overlay_ = Overlay::None;
      return false;
    }
    // Copy what's needed: handling an event can re-render nothing, but it can
    // change what the hit's functions point at.
    const Hit hit = *h;
    if (m.button == Mouse::WheelUp || m.button == Mouse::WheelDown) {
      const bool up = m.button == Mouse::WheelUp;
      if (hit.wheel == Hit::Wheel::Value) {
        if (hit.focus) hit.focus(ctx_);
        handleEvent(up ? Event::ArrowRight : Event::ArrowLeft);
      } else if (hit.wheel == Hit::Wheel::List) {
        if (hit.pane) hit.pane(ctx_);
        dispatchOrOverlay(up ? Event::ArrowUp : Event::ArrowDown);
      }
      return true;
    }
    if (m.button != Mouse::Left) return false;

    const auto now = Clock::now();
    const bool twice = now - lastClick_ < std::chrono::milliseconds(400) && lastClickBox_.x_min == hit.box.x_min &&
                       lastClickBox_.y_min == hit.box.y_min && lastClickBox_.x_max == hit.box.x_max &&
                       lastClickBox_.y_max == hit.box.y_max;
    lastClick_ = twice ? Clock::time_point{} : now;  // a third click starts again
    lastClickBox_ = hit.box;
    if (hit.focus) hit.focus(ctx_);
    if (hit.stroke) stroke_ = hit;
    if (hit.at) hit.at(ctx_, m.x - hit.box.x_min, m.y - hit.box.y_min);
    handleRequest();
    if (hit.click) handleEvent(*hit.click, From::Command);
    else if (twice && hit.open) handleEvent(*hit.open, From::Command);
    if (hit.drag != Hit::Drag::None) drag_ = Drag{hit.drag == Hit::Drag::Vertical, hit.drag == Hit::Drag::Vertical ? m.y : m.x, 0};
    return true;
  }

  // Arrow keys for a list: to the overlay if one is up, else the screen.
  void dispatchOrOverlay(const Event& e) {
    if (overlay_ != Overlay::None) overlayEvent(e);
    else dispatchToScreen(e);
  }

  struct Drag {
    bool vertical;
    int origin;
    int steps;
  };
  std::optional<Drag> drag_;
  std::optional<Hit> stroke_;
  Clock::time_point lastClick_{};
  Box lastClickBox_{};
  std::size_t overlayHits_ = 0;

  Screen& screen() { return *screens_[static_cast<int>(current_)]; }

  bool dispatchToScreen(const Event& e) {
    const bool handled = screen().onEvent(ctx_, e);
    handleRequest();
    return handled;
  }

  void handleRequest() {
    switch (std::exchange(ctx_.request, Context::Request::None)) {
      case Context::Request::None: break;
      case Context::Request::ChooseEngine: {
        const int track = std::exchange(ctx_.engineTrack, -1);
        pickerTrack_ = track < 0 ? ctx_.track : track;
        auto engine = std::exchange(ctx_.engineChoice, EngineType::None);
        if (engine == EngineType::None) engine = ctx_.session.track(pickerTrack_).engine;
        picker_ = engine == EngineType::None ? 0 : instrumentIndex(engine);
        replaceEngine_ = false;
        overlay_ = Overlay::EnginePicker;
        break;
      }
      // Everything a track can play, in one list.
      case Context::Request::ChooseSound:
        show(ScreenId::Instrument);
        if (!screen().reviewing()) screen().onEvent(ctx_, Event::Character('h'));
        break;
      case Context::Request::ShowHome:
      case Context::Request::ShowTracker: show(ScreenId::Tracker); break;
      case Context::Request::ShowArrange: show(ScreenId::Arrange); break;
      case Context::Request::ShowPunch:
        show(ScreenId::Rec);
        screen().beforeGlobal(ctx_, Event::Character('P'));
        ctx_.punchRows.reset();
        break;
      case Context::Request::ShowClips: {
        show(ScreenId::Clips);
        Finding location;
        location.at.songClip = ctx_.cursor.songClips;
        location.at.clip = std::exchange(ctx_.clipIndex, -1);
        screen().locate(ctx_, location);
        break;
      }
      case Context::Request::ShowChords: show(ScreenId::Chords); break;
      case Context::Request::ShowAutomation: show(ScreenId::Automation); break;
      case Context::Request::ShowMixer: show(ScreenId::Mixer); break;
      case Context::Request::ShowInstrument: show(ScreenId::Instrument); break;
      case Context::Request::ShowFx: show(ScreenId::Fx); break;
      case Context::Request::FreezeTrack: freezer_.toggle(ctx_, ctx_.track); break;
      case Context::Request::Audition: audition(); break;
      case Context::Request::Import: startImport(ctx_.importPath); break;
      case Context::Request::Prompt:
        promptTiming_ = overlay_ == Overlay::Timing;
        overlay_ = Overlay::Prompt;
        promptTitle_ = ctx_.promptTitle;
        promptText_ = ctx_.promptInitial;
        promptDone_ = std::move(ctx_.promptDone);
        promptPath_ = std::exchange(ctx_.promptPath, false);
        break;
    }
    if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
  }

  void save() {
    std::string error;
    if (ctx_.session.save(error)) {
      auto& s = ctx_.session;
      flash("saved " + s.name() + (s.historyWarning().empty() ? "" : " · " + s.historyWarning()));
    }
    else flash("not saved: " + error);
  }

  void startSaveAs() {
    overlay_ = Overlay::Prompt;
    promptTitle_ = "Save project as";
    promptText_ = ctx_.session.name();
    promptPath_ = false;
    promptDone_ = [this](Context& cx, const std::string& name) {
      std::string error;
      if (cx.session.saveAs(name, error)) flash("saved as " + name);
      else flash("not saved: " + error);
    };
  }

  void startLearn() {
    const auto p = screen().focusedParam(ctx_);
    if (!p) {
      flash("nothing to learn here: move to a value first");
      return;
    }
    ctx_.session.learn(*p);
  }

  // `v`: a route from LFO 1 onto the focused value (D-58).
  void startModulate() {
    Session& s = ctx_.session;
    const auto p = screen().focusedParam(ctx_);
    if (!p || !s.modulatable(*p)) {
      flash(p ? "that can't be modulated (switches, choices and other tracks' values can't)" : "nothing to modulate here: move to a value first");
      return;
    }
    const int route = s.addModRoute(*p);
    if (route < 0) {
      flash("track " + std::to_string(p->scope + 1) + " has all 8 routes in use: O to change one");
      return;
    }
    const auto src = static_cast<int>(std::lround(s.param(routeRef(p->scope, route, kRouteSource))));
    char depth[16];
    std::snprintf(depth, sizeof depth, "%+.0f%%", static_cast<double>(s.param(routeRef(p->scope, route, kRouteDepth)) * 100));
    flash(std::string(modSourceName(src)) + " → " + s.paramLabel(*p) + " " + depth + " (route " + std::to_string(route + 1) + ") · O edits it");
  }

  // ---- path completion in prompts ----

  // Splits the prompt text into the folder to look in and the name typed so far.
  std::pair<std::filesystem::path, std::string> pathParts() const {
    std::string t = promptText_;
    std::string shownDir = t.substr(0, t.rfind('/') == std::string::npos ? 0 : t.rfind('/') + 1);
    std::string prefix = t.substr(shownDir.size());
    std::string dir = shownDir.empty() ? "." : shownDir;
    if (dir.rfind("~", 0) == 0) {
      const char* home = std::getenv("HOME");
      dir = std::string(home ? home : "") + dir.substr(1);
    }
    return {std::filesystem::path(dir), prefix};
  }

  // Folders and .syx/.snd files in the typed folder that start with what's typed.
  std::vector<std::string> pathMatches() const {
    const auto [dir, prefix] = pathParts();
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
      const std::string name = entry.path().filename().string();
      if (name.rfind(prefix, 0) != 0 || (prefix.empty() && name[0] == '.')) continue;
      std::string ext = entry.path().extension().string();
      for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (entry.is_directory(ec)) out.push_back(name + "/");
      else if (ext == ".syx" || ext == ".snd" || ext == ".mid" || ext == ".midi" || isAudioFile(entry.path())) out.push_back(name);
      if (out.size() > 200) break;
    }
    std::sort(out.begin(), out.end());
    return out;
  }

  void completePath() {
    const auto matches = pathMatches();
    if (matches.empty()) return;
    // The longest prefix all matches share.
    std::string common = matches.front();
    for (const std::string& m : matches) {
      std::size_t n = 0;
      while (n < common.size() && n < m.size() && common[n] == m[n]) ++n;
      while (n && n < common.size() && (static_cast<unsigned char>(common[n]) & 0xc0) == 0x80) --n;
      common.resize(n);
    }
    const std::string typedPrefix = pathParts().second;
    if (common.size() > typedPrefix.size()) promptText_ += common.substr(typedPrefix.size());
  }

  // ---- FM library import, on a worker thread so the UI (and audio) carry on ----

  void startImport(const std::string& path) {
    if (import_.valid()) return;
    Session& s = ctx_.session;
    if (!s.library()) {
      flash("the FM library isn't open");
      return;
    }
    s.config().importFolder = path;
    std::string error;
    s.config().save(s.paths().configFile, error);
    importProgress_.filesDone = 0;
    importProgress_.filesTotal = 0;
    importProgress_.cancel = false;
    const Paths paths = s.paths();
    import_ = std::async(std::launch::async, [this, paths, path] {
      auto report = FmLibrary::import(paths.libraryFile(), path, paths.importLog(), &importProgress_);
      // Then hear the new voices, leaving most of the processor to the music.
      if (report.added) FmLibrary::listen(paths.libraryFile(), std::max(1, static_cast<int>(std::thread::hardware_concurrency()) / 4), &importProgress_);
      return report;
    });
    ctx_.importTotal = 1;  // "running" until the worker has counted the files
    importing_ = path;
    flash("importing " + path + " …", 15000);
  }

  void pollImport() {
    if (!import_.valid()) return;
    ctx_.importDone = importProgress_.filesDone;
    ctx_.importTotal = std::max(1, importProgress_.filesTotal.load());
    if (import_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const ImportReport r = import_.get();
    ctx_.importTotal = ctx_.importDone = 0;
    Session& s = ctx_.session;
    std::string error;
    if (s.library()) s.library()->reload(error);
    // Results stay up for a while, and on the Library screen until the next import.
    std::string msg;
    if (!r.error.empty()) {
      msg = "import failed: " + r.error;
    } else if (r.files == 0) {
      msg = "no .syx or .snd files in " + importing_ + " or below it";
    } else {
      msg = "imported " + std::to_string(r.files) + " files · " + std::to_string(r.banks) + " banks · " + std::to_string(r.voices) +
            " voices · " + std::to_string(r.added) + " new";
      if (r.corrupt || r.unreadable) msg += " · " + std::to_string(r.corrupt + r.unreadable) + " skipped (see import log)";
    }
    ctx_.importMessage = msg;
    flash(msg, 15000);
  }

  void audition() {
    Session& s = ctx_.session;
    if(auto issue=auditionProblem(ctx_,ctx_.track);!issue.empty()){
      flash(issue);
      return;
    }
    // A drum track plays its selected pad, a sampler its root note; anything else plays C3.
    uint8_t note = kAuditionNote;
    if (s.track(ctx_.track).engine == EngineType::Drum) {
      const int pad = ctx_.pad[static_cast<std::size_t>(ctx_.track)];
      note = static_cast<uint8_t>(std::lround(s.param(engineParamRef(ctx_.track, DrumEngine::param(pad, DrumEngine::kNote)))));
    } else if (s.track(ctx_.track).engine == EngineType::Sampler) {
      note = static_cast<uint8_t>(std::lround(s.param(engineParamRef(ctx_.track, SamplerEngine::kRoot))));  // as recorded
    }
    std::erase_if(auditionOffs_,[&](const auto& a){return a.track==ctx_.track && a.note==note;});
    s.trackMidi(ctx_.track,{0x90, note, 100});
    auditionOffs_.push_back({Clock::now() + std::chrono::milliseconds(s.config().gateMs), ctx_.track, note});
  }

  void releasePiano() {
    for (uint8_t n : piano_.releaseAll()) keyUp(n);
  }

  // ---- overlays ----

  void locate(const Finding& issue) {
    const auto& at = issue.at;
    const bool unlinked = at.order < 0 && !at.pattern.empty();
    if (unlinked) {
      pool_.open(ctx_, at.pattern);
      overlay_ = Overlay::Patterns;
      flash("Pattern "+at.pattern+" is outside the arrangement");
      return;
    }
    const auto target = issue.page;
    ScreenId id = ScreenId::Tracker;
    switch (target) {
      case CheckPage::Tracker: id = ScreenId::Tracker; break;
      case CheckPage::Arrange: id = ScreenId::Arrange; break;
      case CheckPage::Chords: id = ScreenId::Chords; break;
      case CheckPage::Mixer: id = ScreenId::Mixer; break;
      case CheckPage::Instrument: id = ScreenId::Instrument; break;
      case CheckPage::Tracks: id = ScreenId::Tracks; break;
      case CheckPage::Clips: id = ScreenId::Clips; break;
      case CheckPage::Automation: id = ScreenId::Automation; break;
      case CheckPage::Library: id = ScreenId::Library; break;
    }
    show(id);
    if (at.track >= 0) {
      selectTrack(at.track);
      if (at.pad >= 0) ctx_.pad[at.track] = at.pad;
    }
    if (at.order >= 0) {
      auto& cur = ctx_.cursor;
      cur.order = at.order;
      cur.repeat = at.repeat;
      cur.row = static_cast<int>(std::max(0.,at.row));
      if (ctx_.module.transport().playing.load()) cur.follow = false;
      cur.sync(ctx_.session);
    }
    if (at.scope >= 0 && id == ScreenId::Mixer) screen().focusChannel(ctx_,at.scope);
    screen().locate(ctx_,issue);
    flash(issue.title);
  }

  bool overlayEvent(const Event& e) {
    Session& s = ctx_.session;
    switch (overlay_) {
      case Overlay::Timing:
        if (e==Event::CtrlW || e==Event::F5 || e==Event::F6 || e==Event::F7) {
          timing_.save(ctx_);
          overlay_=Overlay::None;
          return handleEvent(e);
        }
        if (!timing_.handle(ctx_, e)) overlay_ = Overlay::None;
        handleRequest();
        return true;
      case Overlay::Cues:
        if(!cues_.editing() && e==Event::CtrlZ)undo();
        else if(!cues_.editing() && e==Event::CtrlY)redo();
        else if(!cues_.editing() && e==Event::CtrlS)save();
        else if(!cues_.handle(ctx_,e)){
          overlay_=Overlay::None;
          if(cues_.destination)show(*cues_.destination);
        }
        if(!ctx_.flash.empty())flash(std::exchange(ctx_.flash,{}));
        return true;
      case Overlay::MidiOut:
        if (e==Event::CtrlZ)undo();
        else if(e==Event::CtrlY)redo();
        else if(e==Event::CtrlS)save();
        else if(!midiPanel_.handle(ctx_,e)){
          overlay_=Overlay::None;
          if(midiPanel_.jump)show(ScreenId::Automation);
        }
        return true;
      case Overlay::Samples:
        if (!samplePanel_.handle(ctx_,e)) {
          overlay_ = Overlay::None;
          if(samplePanel_.jump==SamplePanel::Jump::Instrument)show(ScreenId::Instrument);
          else if(samplePanel_.jump==SamplePanel::Jump::Reference){
            show(ScreenId::Master);
            screen().loadReference(ctx_, samplePanel_.referenceFile.string());
          }
          else if(samplePanel_.jump==SamplePanel::Jump::Clips){
            show(ScreenId::Clips);
            Finding location;
            location.at.songClip=ctx_.cursor.songClips;
            location.at.clip=static_cast<int>((ctx_.cursor.songClips?ctx_.session.song().clips:pattern(ctx_).clips).size())-1;
            screen().locate(ctx_,location);
          }
        }
        if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
        return true;
      case Overlay::Patterns:
        if (!pool_.handle(ctx_,e)) {
          overlay_ = Overlay::None;
          if (pool_.jump) show(ScreenId::Tracker);
        }
        if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
        return true;
      case Overlay::Check:
        if (!doctor_.handle(ctx_,e)) {
          overlay_ = Overlay::None;
          if (doctor_.destination) locate(*doctor_.destination);
          if (!doctor_.repairFile.empty()){
            samplePanel_.open(ctx_,current_==ScreenId::Clips,doctor_.repairFile);
            overlay_=Overlay::Samples;
          }
        }
        if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
        return true;
      case Overlay::History:
      case Overlay::Proposals:
        if (!(overlay_ == Overlay::Proposals ? proposals_.handle(ctx_, e) : versions_.handle(ctx_, e))) {
          overlay_ = Overlay::None;
          nextCheck_ = {};
          if (!ctx_.flash.empty()) flash(std::exchange(ctx_.flash, {}));
        }
        return true;
      case Overlay::Help: {
        const auto result = guide_.handle(e, ctx_.height);
        if (result.close) overlay_ = Overlay::None;
        if (result.run) result.run();
        else if (result.action) handleEvent(*result.action, result.global ? From::Global : From::Command);
        return true;
      }
      case Overlay::Monitor:
        if (e == Event::Escape || e == Event::Character('?') || e == Event::Character('~') || e == Event::Character('q'))
          overlay_ = Overlay::None;
        return true;
      case Overlay::EnginePicker: {
        constexpr int count = static_cast<int>(kInstruments.size());
        if (e != Event::Return) replaceEngine_ = false;
        if (e == Event::Escape)
          overlay_ = Overlay::None;
        else if (e == Event::ArrowUp || e == Event::ArrowDown)
          picker_ = (picker_ + count + (e == Event::ArrowUp ? -1 : 1)) % count;
        else if (e == Event::Return) {
          const auto& option = kInstruments[picker_];
          const auto from = s.track(pickerTrack_).engine;
          if (option.engine != from) {
            if (s.take() || s.review()) {
              flash("Finish recording before changing the instrument");
              return true;
            }
            if (from != EngineType::None && !replaceEngine_) {
              replaceEngine_ = true;
              return true;
            }
            s.setEngine(pickerTrack_, option.engine);
          }
          // Reopening an existing instrument must keep its settings and samples.
          overlay_ = Overlay::None;
          if (option.engine != EngineType::None) {
            if (current_ == ScreenId::Instrument) screen().leave(ctx_);
            show(ScreenId::Instrument);
          } else if (screen().reviewing()) {
            screen().leave(ctx_);
          }
          ctx_.track = pickerTrack_;
          flash("Track " + std::to_string(ctx_.track + 1) + " · " + option.name);
        } else {
          for (int i = 0; i < count; ++i)
            if (e == Event::Character(kInstruments[i].key)) picker_ = i;
        }
        return true;
      }
      case Overlay::Prompt:
        if (e == Event::Escape) overlay_ = std::exchange(promptTiming_,false) ? Overlay::Timing : Overlay::None;
        else if (e == Event::Return) {
          overlay_ = std::exchange(promptTiming_,false) ? Overlay::Timing : Overlay::None;
          if (promptDone_) promptDone_(ctx_, promptText_);
          handleRequest();
        } else if (e == Event::Tab && promptPath_) {
          completePath();
        } else if (e == Event::CtrlU) {
          promptText_.clear();
        } else if (e == Event::Backspace) {
          eraseGlyph(promptText_);
        } else if (e.is_character() && promptText_.size() + e.character().size() <= (promptPath_ ? 4096u : 128u)) {
          promptText_ += e.character();
        }
        return true;
      case Overlay::External:
        if (externalPlayer_.handle(ctx_,e,external_)) return true;
        if (e == Event::Escape || e == Event::Character('q')) {
          externalPlayer_.leave(ctx_);
          overlay_ = Overlay::None;
          external_ = {};
        } else if (e == Event::Character('W')) {
          externalPlayer_.leave(ctx_);
          external_ = {};
          startSaveAs();
        } else if (e == Event::CtrlG) {
          overlay_ = Overlay::None;
          openExternal();
        } else if (e == Event::ArrowDown) ++reviewOffset_;
        else if (e == Event::ArrowUp) --reviewOffset_;
        else if (e == Event::PageDown) reviewOffset_ += 8;
        else if (e == Event::PageUp) reviewOffset_ -= 8;
        else if (e == Event::Return && external_.ready()) applyExternal();
        return true;
      case Overlay::Quit:
        if (e == Event::Escape) {
          quitError_.clear();
          overlay_ = Overlay::None;
        }
        else if (e == Event::Character('W')) startSaveAs();
        else if (e == Event::Character('Q') && !quitError_.empty()) quit_ = true;
        else if (e == Event::Character('w')) {
          std::string error;
          if (s.save(error)) quit_ = true;
          else {
            overlay_ = Overlay::None;
            flash("not saved: " + error);
          }
        } else if (e == Event::Character('q')) {
          quitWithRecovery();
        }
        return true;
      case Overlay::Recovery:
        if (e == Event::Character('r') || e == Event::Character('y')) {
          std::string error;
          if (s.recover(s.name(), error, &offeredRecovery_)) flash("Recovered unsaved changes · Ctrl+S saves");
          else flash("can't recover: " + error);
          overlay_ = Overlay::None;
        } else if (e == Event::Character('d') || e == Event::Character('n')) {
          std::string error;
          if (s.discardRecovery(offeredRecovery_,error)) flash("autosave discarded");
          else flash(error);
          overlay_ = Overlay::None;
        } else if (e == Event::Escape) {
          overlay_ = Overlay::None;
        }
        if (overlay_ == Overlay::None) std::string{}.swap(offeredRecovery_);
        return true;
      case Overlay::None: break;
    }
    return false;
  }

  Element overlay() {
    switch (overlay_) {
      case Overlay::Timing: return timing_.render(ctx_);
      case Overlay::Help: return guide_.render(ctx_);
      case Overlay::Monitor: return monitorOverlay();
      case Overlay::EnginePicker: {
        const auto current = ctx_.session.track(pickerTrack_).engine;
        const int width = std::clamp(ctx_.width - 6, 25, 54);
        Elements rows;
        for (int i = 0; i < static_cast<int>(kInstruments.size()); ++i) {
          const auto& option = kInstruments[i];
          const bool selected = i == picker_;
          const auto ink = selected ? palette::bg : engineColor(option.engine);
          auto name = text(option.name) | size(WIDTH, EQUAL, 14) | color(ink) | bold;
          auto row = hbox({text(selected ? " › " : "   "), text(std::string(1, option.key) + "  ") | color(ink),
                           name, text(fit(option.description, width - 22)) | color(selected ? palette::bg : palette::dim),
                           filler(), text(option.engine == current ? "● " : "  ")});
          if (selected) row = row | color(palette::bg) | bgcolor(palette::accent);
          rows.push_back(ctx_.item(row, [this, i](Context&) {
            if (picker_ != i) replaceEngine_ = false;
            picker_ = i;
          }));
        }
        rows.push_back(separatorLight() | color(palette::borderSubtle));
        const std::string hint = replaceEngine_
            ? "Replace " + std::string(instrumentOption(current).name) + "? Enter confirms · Esc cancels"
            : "Letter or ↑↓ to select · Enter opens this track only";
        rows.push_back(text(" " + fit(hint, width - 1)) | color(replaceEngine_ ? palette::record : palette::dim));
        return pane("Instrument for track " + std::to_string(pickerTrack_ + 1), vbox(rows) | size(WIDTH, EQUAL, width), true);
      }
      case Overlay::Prompt: {
        const int room = std::max(10,ctx_.width-10);
        Elements rows = {hbox({text(fitTail(promptText_,room)) | color(palette::text), text(" ") | bgcolor(palette::accent)})};
        if (promptPath_) {
          // What Tab would complete to: the folders (and .syx files) here.
          const auto matches = pathMatches();
          for (std::size_t i = 0; i < std::min<std::size_t>(matches.size(), 8); ++i)
            rows.push_back(text("  " + fit(matches[i],room-1)) | color(palette::dim));
          if (matches.size() > 8) rows.push_back(text("  … " + std::to_string(matches.size() - 8) + " more") | color(palette::faint));
        }
        rows.push_back(text(promptPath_ ? "Tab completes · ⏎ ok · Esc cancel" : "⏎ ok · Esc cancel") | color(palette::faint));
        return pane(fit(promptTitle_,room-1), vbox(rows) | size(WIDTH, GREATER_THAN, std::min(room,40)), true);
      }
      case Overlay::History: return versions_.render(ctx_);
      case Overlay::Check: return doctor_.render(ctx_);
      case Overlay::Cues: return cues_.render(ctx_);
      case Overlay::Patterns: return pool_.render(ctx_);
      case Overlay::Samples: return samplePanel_.render(ctx_);
      case Overlay::MidiOut: return midiPanel_.render(ctx_);
      case Overlay::Proposals: return proposals_.render(ctx_);
      case Overlay::External: {
        const auto& view = external_;
        const int width = std::clamp(ctx_.width-10,20,86);
        const int height = std::clamp(ctx_.height-13-(view.ready()?externalPlayer_.height(width)+1:0),3,20);
        const int conflicts = static_cast<int>(view.conflicts.size());
        const int count = conflicts + static_cast<int>(view.changes.size());
        reviewOffset_ = std::clamp(reviewOffset_,0,std::max(0,count-height));
        Elements rows;
        const std::string state = !view.error.empty() ? view.error :
          conflicts ? "Overlapping edits · save a copy to keep both versions" :
          view.merging ? "Your local edits will be kept · save after merging" :
                         "Reload the saved version · Ctrl+Z reverses it";
        rows.push_back(text(fit(state,width)) | color(view.ready() ? palette::green : palette::record));
        rows.push_back(separator());
        if (!count) rows.push_back(text("Only saved metadata or formatting changed") | color(palette::dim));
        for (int i = reviewOffset_; i < std::min(count,reviewOffset_+height); ++i) {
          const bool clash = i < conflicts;
          std::string item = clash ? "! " + view.conflicts[i] : "  " + view.changes[i-conflicts];
          rows.push_back(text(fit(item,width)) | color(clash ? palette::record : palette::text));
        }
        if (count > height) {
          rows.push_back(text("↑↓  " + std::to_string(reviewOffset_+1) + "–" +
            std::to_string(std::min(count,reviewOffset_+height)) + " of " + std::to_string(count)) | color(palette::dim));
        }
        rows.push_back(separator());
        std::string action = !view.ready() ? "" : view.merging ? "Enter  Merge    " : "Enter  Reload    ";
        if (view.ready()) {
          rows.push_back(externalPlayer_.render(ctx_,width,false,"On disk") | size(WIDTH,EQUAL,width));
          rows.push_back(separator());
        }
        rows.push_back(text(action + "W  Save copy    Esc  Cancel") | color(palette::value));
        return pane("External edits · " + ctx_.session.name(), vbox(rows), true);
      }
      case Overlay::Quit:
        if (!quitError_.empty()) {
          return pane("Autosave failed",
                      vbox({text(fit(quitError_, std::max(8,ctx_.width-8))) | color(palette::record),
                            text("q  retry    W  save a copy    Esc  stay") | color(palette::value),
                            text("Q  force quit · unsaved changes may be lost") | color(palette::dim)}),
                      true);
        }
        return pane("Unsaved changes",
                    vbox({text(ctx_.session.name() + " has unsaved changes."),
                          text("w  save and quit") | color(palette::value),
                          text("q  keep an autosave and quit") | color(palette::dim),
                          text("Esc  stay") | color(palette::dim)}),
                    true);
      case Overlay::Recovery:
        return pane("Recover?",
                    vbox({text(fit(ctx_.session.name(),std::max(12,ctx_.width-10))) | bold,
                          text("A recovery file contains unsaved changes."),
                          text(""),
                          text("r  recover those changes") | color(palette::value),
                          text("d  discard them and keep the saved version") | color(palette::dim),
                          text("Esc  decide later (the autosave is kept)") | color(palette::dim)}),
                    true);
      case Overlay::None: break;
    }
    return text("");
  }

  Element monitorOverlay() {
    const ModuleStatus& st = ctx_.module.status();
    Elements rows;
    char clock[96];
    if (st.clockPresent.load())
      std::snprintf(clock, sizeof clock, "%s %.1f BPM · bar %d beat %d · %u ticks", st.running.load() ? "▶" : "■",
                    st.bpm.load(), st.bar.load() + 1, st.beat.load() + 1, clockTicks_);
    else
      std::snprintf(clock, sizeof clock, "no clock · %u ticks received", clockTicks_);
    rows.push_back(text(clock) | color(palette::value));
    rows.push_back(separatorLight() | color(palette::borderSubtle));
    rows.push_back(hbox({text("time     ") , text("source            "), text("message")}) | color(palette::dim));
    if (monitor_.empty()) rows.push_back(text(ctx_.midi ? "waiting for MIDI…" : "MIDI input is off") | color(palette::faint));
    for (const MonitorLine& m : monitor_) {
      char t[16];
      std::snprintf(t, sizeof t, "%8.3f ", m.seconds);
      rows.push_back(hbox({text(t) | color(palette::dim), text(fit(m.source.empty() ? "?" : m.source, 17)) | size(WIDTH, EQUAL, 18),
                           text(describeMidi(m.msg))}));
    }
    rows.push_back(text(""));
    rows.push_back(text("clock ticks are counted, not listed · piano notes don't appear here · Esc closes") | color(palette::faint));
    return pane("MIDI monitor", vbox(rows) | size(WIDTH, GREATER_THAN, 64), true);
  }

  // ---- chrome ----

  Element header() {
    const ModuleStatus& st = ctx_.module.status();
    const bool wide = ctx_.wide(), narrow = ctx_.narrow();
    // The workspaces, then the pages of the one that's open, each with its key.
    const auto& all = pages();
    const std::size_t at = pageIndex();
    const int here = all[at].space;
    lastPage_[static_cast<std::size_t>(here)] = at;
    Elements tabs;
    int tabWidth = 0;
    const auto add = [&](Element e, int columns) {
      tabs.push_back(std::move(e));
      tabWidth += columns;
    };
    if (ctx_.width < 76) {
      // No room for them all: the workspace's name leads to the next one.
      const std::string name = kSpaces[static_cast<std::size_t>(here)];
      add(ctx_.action(text(name + "›") | bold | color(palette::lilac),
                      [this, here](Context&) { goSpace((here + 1) % static_cast<int>(kSpaces.size())); }),
          string_width(name) + 1);
    } else {
      for (int i = 0; i < static_cast<int>(kSpaces.size()); ++i) {
        const std::string name = std::string(wide ? " " : i ? " " : "") + kSpaces[static_cast<std::size_t>(i)] + (wide ? " " : "");
        add(ctx_.action(text(name) | color(i == here ? palette::lilac : palette::dim) | (i == here ? bold : nothing),
                        [this, i](Context&) { goSpace(i); }),
            string_width(name));
      }
      add(text(wide ? " │ " : "│") | color(palette::borderSubtle), wide ? 3 : 1);
    }
    for (std::size_t i = 0; i < all.size(); ++i) {
      const Page& p = all[i];
      if (p.space != here || !offered(i)) continue;
      const bool on = i == at;
      std::string name = wide ? p.name : p.brief;
      if (ctx_.width < 76) name = name.substr(0, 5);
      const Color ink = on ? palette::bg : palette::text, keyInk = on ? palette::bg : palette::accent;
      const auto split = p.key[1] ? std::string::npos : name.find(p.key[0]);
      Elements label;
      int columns = string_width(name) + (wide ? 2 : 0);
      if (wide) label.push_back(text(" "));
      if (split == std::string::npos) {
        label.push_back(text(name) | color(ink));
        if (wide) {
          label.push_back(text(" " + std::string(p.key)) | color(keyInk));
          columns += 1 + string_width(p.key);
        }
      } else {
        label.push_back(text(name.substr(0, split)) | color(ink));
        label.push_back(text(name.substr(split, 1)) | bold | color(keyInk));
        label.push_back(text(name.substr(split + 1)) | color(ink));
      }
      if (wide) label.push_back(text(" "));
      if (!wide) add(text(" "), 1);
      add(ctx_.action(hbox(std::move(label)) | bgcolor(on ? palette::accent : palette::bg), [this, i](Context&) { go(i); }), columns);
    }
    add(text(" "), 1);
    // Undo and redo, for the mouse (Ctrl+Z, Ctrl+Y on the keyboard).
    const Session& ss = ctx_.session;
    Element undoButton = ctx_.button(text(wide ? "↶ undo" : "↶") | color(ss.canUndo() ? palette::text : palette::faint), Event::CtrlZ);
    Element redoButton = ctx_.button(text(wide ? "↷ redo" : "↷") | color(ss.canRedo() ? palette::text : palette::faint), Event::CtrlY);
    char clock[48];
    const auto& tr = ctx_.module.transport();
    if (tr.playing.load()) {
      const auto& guide = ctx_.module.beatGuide();
      const auto mode = ctx_.session.config().guide.mode;
      const auto frame = static_cast<int64_t>(st.framesRendered.load());
      const auto last = guide.lastFrame();
      if (mode != 1 && !tr.preview.load() && last >= 0 && guide.beat() > 0) {
        const bool flash = frame >= last && frame - last < kSampleRate / 8;
        std::snprintf(clock,sizeof clock,"%s%d %.1f",flash ? "●" : "○",guide.beat(),tr.bpm.load());
      } else std::snprintf(clock,sizeof clock,"▶ %.1f",tr.bpm.load());
    }
    else if (st.clockPresent.load()) std::snprintf(clock, sizeof clock, "%s %.1f%s", st.running.load() ? "▶" : "■", st.bpm.load(), wide ? " ext clock" : "");
    else std::snprintf(clock, sizeof clock, "%s", narrow ? "" : "no clock");
    char cpu[24];
    std::snprintf(cpu, sizeof cpu, "%s%d%%", narrow ? "" : "cpu ", static_cast<int>(std::lround(st.dspLoad.load() * 100)));
    std::string audio = "no audio";
    if (ctx_.audio) {
      audio = (wide ? "48k · " : "") + std::to_string(st.callbackFrames.load()) + (wide ? " · pipewire" : "");
      if (!ctx_.audio->realtime()) audio += narrow ? " !RT" : " · no RT";
      if (const uint32_t d = ctx_.audio->dropouts()) audio += " · " + std::to_string(d) + " drop";
    }
    const Session& s = ctx_.session;
    // A take armed or running shows on every screen.
    std::string rec;
    if (const Take* take = s.take()) {
      const Session::RecState rs = s.recState();
      if (rs == Session::RecState::Armed) rec = narrow ? "◌" : "◌ ARMED";
      else if (rs == Session::RecState::Recording) {
        rec = "● REC";
        if (take->synced && !narrow) {
          const int bar = std::max(0, take->tickCount.load() - 1) / take->ticksPerBar() + 1;
          rec += " " + std::to_string(std::min(bar, take->targetBars.load()));
          if (take->bars > 0) rec += "/" + std::to_string(take->targetBars.load());
        }
      }
      if (!rec.empty()) rec += narrow ? " " : "   ";
    }
    const int space = ctx_.width - tabWidth - 5 - (wide ? 13 : 3) - 3;
    const auto status = std::string(clock);
    if (ctx_.width < 155 || space < 14 + string_width(rec) + string_width(status) + string_width(cpu) + string_width(audio)) {
      Elements line = {text(" ion ") | color(palette::accent) | bold,hbox(tabs),undoButton,text(" "),redoButton,filler()};
      const bool showClock=tr.playing.load() || st.clockPresent.load();
      int right=space - (ctx_.audio ? 0 : 10);
      if (right < string_width(rec) + string_width(status) + 1 && !rec.empty()) {
        const bool armed=rec.find("ARMED")!=std::string::npos || rec.starts_with("◌");
        if (!armed && rec.starts_with("● REC")) {
          rec=rec.substr(std::string("● ").size());
          while (rec.ends_with("  ")) rec.pop_back();
        } else rec=armed ? "ARM " : "REC ";
        if (right < string_width(rec) + (showClock ? 8 : 0)) rec=armed ? "ARM " : "REC ";
        if (right < string_width(rec)) rec=armed ? "A " : "R ";
      }
      right -= string_width(rec);
      std::string tail = showClock ? status + " " : ctx_.width >= 95 ? cpu : "";
      if (right < string_width(tail) && showClock && status.size()>10) {
        const auto pos = status.find(" ext clock");
        if (pos != std::string::npos) tail=status.substr(0,pos)+" ";
      }
      if (right < string_width(tail)) tail = showClock && right>=2 ? (st.running.load() || tr.playing.load() ? "▶ " : "■ ") : "";
      right -= string_width(tail);
      if (ctx_.width >= 126 && right>=5) line.push_back(text(" "+fit(s.name(), std::min(12,right-1))) | color(palette::dim));
      line.push_back(text(s.dirty() ? " ● " : "   ") | color(palette::accent));
      if (!rec.empty()) line.push_back(text(rec) | color(palette::record));
      if (!tail.empty()) line.push_back(text(tail) | color(showClock?palette::green:palette::dim));
      if (!ctx_.audio) line.push_back(text(" no audio ") | color(palette::record));
      return hbox(line);
    }
    auto project = fit(s.name(),std::min(24,space - 11 - string_width(rec) - string_width(status) - string_width(cpu) - string_width(audio)));
    return hbox({text(" ion") | bold | color(palette::accent), text(narrow ? " " : "  "), hbox(tabs), text(narrow ? "" : " "), undoButton,
                 text(" "), redoButton, filler(),
                 text(project) | color(palette::dim), text(s.dirty() && wide ? " ● " : (wide ? "   " : "")) | color(palette::accent),
                 text(rec) | bold | color(palette::record),
                 text(clock) | color(st.clockPresent.load() ? palette::text : palette::faint), text(narrow ? " " : "   "),
                 text(cpu) | color(palette::text), text(narrow ? " " : "   "),
                 text(audio + " ") | color(ctx_.audio && !ctx_.audio->realtime() ? palette::record : palette::dim)});
  }

  Element statusLine() {
    if (ctx_.module.transport().countLeft.load()>0) return TimingPanel::countdown(ctx_);
    Session& s = ctx_.session;
    const ModuleStatus& st = ctx_.module.status();
    if (s.learning())
      return hbox({text(" ● learn ") | bold | color(palette::record),
                   text("move a control on the OXI for " + s.paramLabel(*s.learning())) | color(palette::text), filler(),
                   text("Esc cancels ") | color(palette::faint)});
    if (leader_)
      return hbox({text(" ` ") | bold | color(palette::bg) | bgcolor(palette::accent),
                   text(" then a letter for its shortcut · ` again makes letters shortcuts on this page") | color(palette::text), filler()});
    Element keys;
    if (lettersPlay()) {
      const bool writes = screen().writing();
      const auto play = screen().keyPlay(ctx_);
      std::string label = writes ? " ♪ WRITE" : " ♪ PLAY";
      label += " · T" + std::to_string(ctx_.track + 1) + " · oct " + std::to_string(ctx_.octaveHere()) + " · vel " +
              std::to_string(play.velocity > 0 ? play.velocity : piano_.velocity());
      if (!piano_.sustains() && !ctx_.narrow()) label += " · gate " + std::to_string(piano_.gateMs()) + " ms";
      keys = text(label + "  ") | bold | color(writes ? palette::record : palette::value);
    }
    if (Clock::now() < flashUntil_) return hbox({keys ? keys : text(""), text(" " + flash_) | color(palette::accent), filler()});
    if (diskChanged_) {
      auto tip = s.dirty() ? "Ctrl+G reviews edits · W saves a copy" : "New version · Ctrl+G reviews · Ctrl+R reloads";
      return hbox({text(" " + s.name() + "   ") | bold | color(palette::text),
                   text(tip) | color(palette::accent), filler()});
    }
    std::string midi = "MIDI off";
    if (ctx_.midi) {
      const auto names = ctx_.midi->connected();
      midi = names.empty() ? (ctx_.narrow() ? "no OXI found" : "no OXI found — plug it in, it connects automatically")
                           : names.front() + (names.size() > 1 ? " +" + std::to_string(names.size() - 1) : "");
    }
    const uint32_t last = st.lastMidi.load();
    const std::string lastText =
        last ? describeMidi({static_cast<uint8_t>(last & 0xFF), static_cast<uint8_t>((last >> 8) & 0xFF), static_cast<uint8_t>(last >> 16)})
             : "nothing yet";
    Elements line;
    if (proposals_.pending() && overlay_ == Overlay::None)
      line.push_back(ctx_.button(badge("^P " + std::to_string(proposals_.pending()) + " inbox", palette::lilac), Event::CtrlP));
    if (keys) line.push_back(keys);
    line.push_back(text(" midi ") | color(palette::dim));
    line.push_back(text(midi) | color(palette::text));
    line.push_back(text(ctx_.narrow() ? " · " : "  ·  last: ") | color(palette::dim));
    line.push_back(text(lastText) | color(palette::text));
    line.push_back(filler());
    return hbox(line);
  }

  Hints currentHints() {
    switch (overlay_) {
      case Overlay::Timing: return timing_.hints();
      case Overlay::History: return versions_.hints();
      case Overlay::Check: return doctor_.hints();
      case Overlay::Cues: return cues_.hints();
      case Overlay::Patterns: return pool_.hints();
      case Overlay::Samples: return samplePanel_.hints();
      case Overlay::MidiOut: return midiPanel_.hints();
      case Overlay::Proposals: return proposals_.hints();
      case Overlay::Help: return {{"F8","Stop"}, {"PgUp PgDn","Scroll"}, {"^U","Clear search"}, {"Esc","Close"}};
      case Overlay::Monitor: return {{"Esc", "Close"}};
      case Overlay::EnginePicker: return {{"↑↓", "Instrument"}, {"⏎", replaceEngine_ ? "Confirm" : "Open"}, {"Esc", "Cancel"}};
      case Overlay::Prompt:
        if (promptPath_) return {{"Tab", "Complete"}, {"⏎", "OK"}, {"Esc", "Cancel"}};
        return {{"⏎", "OK"}, {"Esc", "Cancel"}};
      case Overlay::External: return {{"↑↓", "Scroll"}, {"^G", "Refresh"}, {"W", "Save copy"}, {"Esc", "Close"}};
      case Overlay::Quit: return {{"w", "Save & quit"}, {"q", "Autosave & quit"}, {"W","Save copy"}, {"Esc", "Stay"}};
      case Overlay::Recovery: return {{"r", "Recover"}, {"d", "Discard"}, {"Esc", "Later"}};
      case Overlay::None: break;
    }
    auto hints=screen().hints(ctx_);
    std::erase_if(hints, [](const Hint& h) { return h.key == "?" || h.key == "q"; });
    if (lettersPlay()) {
      // Shortcuts on the letters that play notes need Alt: together, after the rest.
      const auto needsAlt = [&](const Hint& h) {
        return h.key.size() == 1 && (piano_.isPianoKey(h.key[0]) || (current_ != ScreenId::Tracker && std::strchr("[]\\", h.key[0])));
      };
      const auto split = std::stable_partition(hints.begin(), hints.end(), [&](const Hint& h) { return !needsAlt(h); });
      if (split != hints.end()) {
        const auto at = split - hints.begin();
        if (at > 5) std::rotate(hints.begin() + 5, split, hints.end());
        hints.insert(hints.begin() + std::min<std::ptrdiff_t>(at, 5), {"Alt+", ""});
      }
    }
    hints.insert(hints.begin(),{"^K","Find"});
    return hints;
  }

  struct Audition {
    Clock::time_point off;
    int track;
    uint8_t note;
  };
  struct MonitorLine {
    double seconds;
    std::string source;
    MidiMessage msg;
  };

  Context ctx_;
  std::unique_ptr<live::Host> live_;
  std::array<std::unique_ptr<Screen>, kScreenCount> screens_;
  ScreenId current_ = ScreenId::Tracks;
  Guide guide_;
  TimingPanel timing_;
  bool promptTiming_ = false;
  Overlay overlay_ = Overlay::None;
  bool quit_ = false;
  std::string quitError_, offeredRecovery_;
  std::array<int8_t, kScreenCount> letters_ = [] {  // whether letters play notes on a page; −1: as the settings say
    std::array<int8_t, kScreenCount> none{};
    none.fill(-1);
    return none;
  }();
  bool leader_ = false;                       // ` was pressed: the next letter is a shortcut
  Piano piano_;
  std::unique_ptr<KeyState> keyState_;
  struct Key {
    int track = -1;  // −1: not sounding
    uint8_t note = 0;
  };
  std::array<Key, 128> keys_{};  // by the pitch played
  std::array<std::size_t, kSpaces.size()> lastPage_{};
  std::vector<Audition> auditionOffs_;
  std::string flash_;
  Clock::time_point flashUntil_{}, nextCheck_{};
  std::filesystem::file_time_type modified_{};
  uint64_t watchedGeneration_ = 0;
  std::string watchedName_;
  bool diskChanged_ = false;
  Freezer freezer_;
  ProposalPanel proposals_;
  HistoryPanel versions_;
  CheckPanel doctor_;
  PatternPanel pool_;
  SamplePanel samplePanel_;
  AlsaSeqOutput* midiPort_=nullptr;
  MidiPanel midiPanel_;
  CuePanel cues_;
  ReviewPlayer externalPlayer_;
  Session::ExternalReview external_;
  int reviewOffset_ = 0;
  int picker_ = 0, pickerTrack_ = 0;
  bool replaceEngine_ = false;
  std::string promptTitle_, promptText_;
  std::function<void(Context&, const std::string&)> promptDone_;
  std::deque<MonitorLine> monitor_;
  FmBrowse fm_;
  SampleBrowse samples_;
  bool promptPath_ = false;
  std::string importing_;
  ImportProgress importProgress_;
  std::future<ImportReport> import_;
  int64_t monitorStart_ = 0;
  uint32_t clockTicks_ = 0;
};

}  // namespace

std::optional<Event> hintKey(const std::string& key) {
  if (key == "⏎") return Event::Return;
  if (key == "F2") return Event::F2;
  if (key == "F3") return Event::F3;
  if (key == "F4") return Event::F4;
  if (key == "F5") return Event::F5;
  if (key == "F6") return Event::F6;
  if (key == "F7") return Event::F7;
  if (key == "F8") return Event::F8;
  if (key == "F9") return Event::F9;
  if (key == "F10") return Event::F10;
  if (key == "F11") return Event::F11;
  if (key == "F12") return Event::F12;
  if (key == "Esc") return Event::Escape;
  if (key == "Tab") return Event::Tab;
  if (key == "Spc" || key == "Space") return Event::Character(' ');
  if (key == "^E") return Event::CtrlE;
  if (key == "^L") return Event::CtrlL;
  if (key == "^W") return Event::CtrlW;
  if (key == "^G") return Event::CtrlG;
  if (key == "^B") return Event::CtrlB;
  if (key == "^O") return Event::CtrlO;
  if (key == "^N") return Event::CtrlN;
  if (key == "^P") return Event::CtrlP;
  if (key == "^T") return Event::CtrlT;
  if (key == "^D") return Event::CtrlD;
  if (key == "^S") return Event::CtrlS;
  if (key == "^U") return Event::CtrlU;
  if (key == "^X") return Event::CtrlX;
  if (key == "^V") return Event::CtrlV;
  if (key == "Ins") return Event::Insert;
  if (key == "BS") return Event::Backspace;
  if (key == "Del") return Event::Delete;
  if (key == "^R") return Event::CtrlR;
  if (key == "^K") return Event::CtrlK;
  if (key == "^Q") return Event::CtrlQ;
  if (key == "^Z") return Event::CtrlZ;
  if (key == "^Y") return Event::CtrlY;
  // One character (or one UTF-8 character that's a printable key).
  if (key.size() == 1 && key[0] > ' ' && key[0] < 127) return Event::Character(key);
  return std::nullopt;
}

int run(Session& session, Module& module, const RunOptions& options) {
  auto screen = ScreenInteractive::Fullscreen();
  screen.ForceHandleCtrlC(false);
  screen.ForceHandleCtrlZ(false);  // Ctrl+Z is undo, not suspend
  App app(session, module, options.audio, options.midi,options.midiOut);
  app.show(options.start);
  app.openLive();
  app.openKeyboard();
  if (!options.notice.empty()) app.flash(options.notice);
  if (options.offerRecovery) app.offerRecovery();

  // FTXUI empties its queue before it draws or reads a key. A tick that takes
  // longer than the time between two would keep that queue full for good, so
  // the next one waits until the last has been drawn.
  std::atomic<bool> drawn{true};
  auto renderer = Renderer([&] {
    drawn = true;
    const auto size = Terminal::Size();
    return app.render(size.dimx, size.dimy);
  });
  auto root = CatchEvent(renderer, [&](Event e) {
    const bool handled = app.onEvent(e);
    if (app.quitRequested()) screen.Exit();
    return handled;
  });

  // ~30 fps while anything moves (meters, timers, the monitor), 4 fps when
  // nothing does (D-62); keys and clicks always redraw at once.
  std::atomic<bool> running{true};
  std::atomic<int> intervalMs{33};
  std::atomic<bool> held{false};
  std::atomic<bool> polled{true};
  auto root2 = CatchEvent(root, [&](Event e) {
    // A key or click may have started something: tick fast until the next tick says otherwise.
    intervalMs = e != Event::Custom || app.animating() ? 33 : 250;
    held = app.holding();
    return false;
  });
  std::thread ticker([&] {
    while (running) {
      // Sleep in short steps so a key that starts something moving speeds it up quickly.
      // While piano keys are down, look every few milliseconds whether they still are.
      for (int slept = 0; running && slept < intervalMs.load(); slept += held ? 8 : 33) {
        std::this_thread::sleep_for(std::chrono::milliseconds(held ? 8 : 33));
        if (held && polled.exchange(false))
          screen.Post([&] {
            app.pollKeys();
            polled = true;
          });
      }
      if (drawn.exchange(false)) screen.PostEvent(Event::Custom);
    }
  });
  screen.Loop(root2);
  running = false;
  ticker.join();
  return 0;
}

double frameMicros(Session& session, Module& module, ScreenId id, int width, int height, int track, int frames) {
  App app(session, module, nullptr, nullptr);
  app.selectTrack(track);
  app.show(id);
  auto screen = ftxui::Screen::Create(Dimension::Fixed(width), Dimension::Fixed(height));
  Render(screen, app.render(width, height));  // warm up (caches, lists)
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < frames; ++i) {
    app.onEvent(Event::Custom);  // the 30 fps tick: session.tick() and timers, as live
    screen.Clear();
    Render(screen, app.render(width, height));
  }
  const std::chrono::duration<double, std::micro> took = std::chrono::steady_clock::now() - start;
  if (std::getenv("ION_BENCH_TOSTRING")) {
    // What FTXUI then does to put it on the terminal: the whole screen as text and colour codes.
    const auto t0 = std::chrono::steady_clock::now();
    std::size_t bytes = 0;
    for (int i = 0; i < frames; ++i) bytes += screen.ToString().size();
    const std::chrono::duration<double, std::micro> ts = std::chrono::steady_clock::now() - t0;
    std::fprintf(stderr, "    (to text: %.0f µs, %zu bytes a frame)\n", ts.count() / frames, bytes / static_cast<std::size_t>(frames));
  }
  return took.count() / frames;
}

std::string snapshot(Session& session, Module& module, ScreenId id, int width, int height, bool piano, bool help, int track,
                     const std::vector<std::string>& keys) {
  App app(session, module, nullptr, nullptr);
  app.selectTrack(track);
  app.show(id);
  if (piano) app.setPiano(true);
  if (help) app.showHelp();
  static const std::map<std::string, Event> named = {
      {"^E", Event::CtrlE}, {"^L", Event::CtrlL}, {"^W", Event::CtrlW},
      {"^B", Event::CtrlB},{"^O",Event::CtrlO},{"^N",Event::CtrlN}, {"^D", Event::CtrlD}, {"^T", Event::CtrlT}, {"^P", Event::CtrlP}, {"^Z", Event::CtrlZ}, {"^Y", Event::CtrlY},
      {"Up", Event::ArrowUp},   {"Down", Event::ArrowDown}, {"Left", Event::ArrowLeft},       {"Right", Event::ArrowRight},
      {"Return", Event::Return}, {"Tab", Event::Tab},        {"TabReverse", Event::TabReverse}, {"Escape", Event::Escape},
      {"Backspace", Event::Backspace}, {"Delete",Event::Delete}, {"Insert",Event::Insert},
      {"PageUp",Event::PageUp},{"PageDown",Event::PageDown},{"Home",Event::Home},{"End",Event::End},
      {"^K",Event::CtrlK},{"^Q",Event::CtrlQ},{"AltLeft",kAltLeft},{"AltRight",kAltRight},{"CtrlUp",Event::ArrowUpCtrl},{"CtrlDown",Event::ArrowDownCtrl},{"F1",Event::F1},{"^S",Event::CtrlS},{"^G",Event::CtrlG},{"^U",Event::CtrlU},{"^R",Event::CtrlR},{"^V",Event::CtrlV},{"^X",Event::CtrlX},
      {"ShiftUp",kShiftUp},{"ShiftDown",kShiftDown},{"ShiftLeft",kShiftLeft},{"ShiftRight",kShiftRight},
      {"F2",Event::F2},{"F3",Event::F3},{"F4",Event::F4},{"F5",Event::F5},{"F6",Event::F6},{"F7",Event::F7},{"F8",Event::F8},{"F9",Event::F9},{"F10",Event::F10},{"F11",Event::F11},{"F12",Event::F12}};
  // Mouse, as "click:x,y", "dclick:x,y", "wheelup:x,y", "wheeldown:x,y", "drag:x,y,toX[,toY]".
  auto mouse = [](Mouse::Button button, Mouse::Motion motion, int x, int y) {
    Mouse m;
    m.button = button;
    m.motion = motion;
    m.x = x;
    m.y = y;
    return Event::Mouse("", m);
  };
  for (const std::string& k : keys) {
    // Screens size their lists from the last frame, and mouse targets are where it drew them.
    auto screen = ftxui::Screen::Create(Dimension::Fixed(width), Dimension::Fixed(height));
    Render(screen, app.render(width, height));
    if (const auto colon = k.find(':'); colon != std::string::npos && colon > 1) {
      const std::string what = k.substr(0, colon);
      int x = 0, y = 0, toX = 0, toY = 0;
      if (std::sscanf(k.c_str() + colon + 1, "%d,%d,%d,%d", &x, &y, &toX, &toY)<4) toY=y;
      if (what == "click" || what == "dclick") {
        for (int n = 0; n < (what == "dclick" ? 2 : 1); ++n) {
          app.onEvent(mouse(Mouse::Left, Mouse::Pressed, x, y));
          app.onEvent(mouse(Mouse::Left, Mouse::Released, x, y));
        }
      } else if (what == "wheelup" || what == "wheeldown") {
        app.onEvent(mouse(what == "wheelup" ? Mouse::WheelUp : Mouse::WheelDown, Mouse::Pressed, x, y));
      } else if (what == "drag") {
        app.onEvent(mouse(Mouse::Left, Mouse::Pressed, x, y));
        app.onEvent(mouse(Mouse::Left, Mouse::Moved, toX, toY));
        app.onEvent(mouse(Mouse::Left, Mouse::Released, toX, toY));
      }
      continue;
    }
    if (k == "^Z" || k == "^Y") {
      app.onEvent(k == "^Z" ? Event::CtrlZ : Event::CtrlY);
      continue;
    }
    if (k.starts_with("Alt+") && k.size() == 5) {
      app.onEvent(Event::Special("\x1B" + k.substr(4)));
      continue;
    }
    const auto it = named.find(k);
    app.onEvent(it != named.end() ? it->second : Event::Character(k));
    app.settleSamples();
  }
  if (!keys.empty()) session.waitForSamples(5000);
  auto screen = ftxui::Screen::Create(Dimension::Fixed(width), Dimension::Fixed(height));
  Render(screen, app.render(width, height));
  std::string out;
  for (int y = 0; y < height; ++y) {
    std::string line;
    for (int x = 0; x < width; ++x) {
      const std::string& c = screen.CellAt(x, y).character;
      line += c.empty() ? " " : c;
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    out += line + '\n';
  }
  return out;
}

}  // namespace ion::ui
