#include <algorithm>
#include <bitset>
#include <cmath>
#include <sstream>

#include "studio/polyphony.h"
#include "ui/chart_panel.h"
#include "ui/chord_builder.h"
#include "ui/chord_finder.h"
#include "ui/chord_pad_panel.h"
#include "ui/chord_play_panel.h"
#include "ui/chord_read_panel.h"
#include "ui/chord_take_panel.h"
#include "ui/next_panel.h"
#include "ui/parts_panel.h"
#include "ui/studio.h"
#include "ui/voice_panel.h"

namespace ion::ui {
namespace {
using namespace ftxui;

constexpr std::string_view families[] = {"In key",  "Simple",    "Sevenths",    "Ninths",   "Elevenths", "Thirteenths",
                                         "Altered", "Suspended", "Added tones", "Textures", "Favorites"};
constexpr int kFavorites = static_cast<int>(std::size(families)) - 1;
constexpr const char* options[] = {"Key",    "Scale",    "Quality", "Inversion", "Spacing", "Bass",       "Register",
                                   "Length", "Velocity", "Gate",    "Strum",     "Smooth",  "Shift root", "Octave"};
constexpr int kFields = static_cast<int>(std::size(options));
int wrap(int n, int size) {
  return (n % size + size) % size;
}
int chordRows(const Harmony& h) {
  int rows = 0;
  for (const auto& slot : h.draft) rows += slot.rows;
  return rows;
}
std::string tones(const Voiced& v) {
  std::string out;
  for (int note : v.pitches) out += (out.empty() ? "" : "  ") + noteName(note);
  return out;
}
class Chords final : public Screen {
  Chord choice_;
  Chord selectedBase_;
  ChordBuilder builder_;
  ChordFinder finder_;
  ChordTakePanel take_;
  ChordPadPanel pads_;
  bool padPage_ = false;
  ChordReadPanel reader_;
  ChordPlayPanel playPanel_;
  VoicePanel voicePanel_;
  NextPanel next_;
  PartsPanel parts_;
  ChartPanel chart_;
  bool comparingPlay_ = false;
  bool reading_ = false;
  bool taking_ = false;
  int field_ = 2, slot_ = 0;
  bool draft_ = false, midi_ = false, preview_ = false, draftPlaying_ = false;
  bool backing_ = false;
  int previewStart_ = 0;
  ChordIdea cached_;
  std::vector<Voiced> voices_;
  uint32_t token_ = 0;
  uint64_t generation_ = 0;
  int midiChannel_ = -1;
  bool livePads_ = true;
  uint32_t installedToken_ = 0;
  ChordPads installedPads_{};
  int trigger_ = -1;
  enum class Browser { None, Shapes, Keys, Ideas, Builder, Finder, Play, Leading, Next, Parts, Chart };
  int hearing_ = -1;
  Browser browser_ = Browser::None;
  Chord previous_;
  int family_ = 0, browse_ = 0;
  bool learn_ = false;
  std::bitset<128> held_;
  std::vector<int> played_;
  std::vector<ChordMatch> matches_;
  std::vector<ScaleMatch> keys_;
  std::string feedback_;

  void sync(Context& c) {
    if (generation_ != c.session.projectGeneration()) {
      if (browser_ == Browser::Finder) finder_.leave(c);
      if (browser_ == Browser::Next) next_.close(c);
      if (browser_ == Browser::Parts) parts_.close(c);
      if (browser_ == Browser::Chart) chart_.close(c);
      generation_ = c.session.projectGeneration();
      taking_ = false;
      take_ = {};
      padPage_ = false;
      pads_ = {};
      reading_ = false;
      reader_ = {};
      choice_ = {};
      choice_.rows = c.session.song().rowsPerBeat;
      slot_ = trigger_ = -1;
      backing_ = false;
      previewStart_ = 0;
      draft_ = midi_ = preview_ = draftPlaying_ = learn_ = false;
      browser_ = Browser::None;
      held_.reset();
      played_.clear();
      matches_.clear();
      keys_.clear();
      feedback_.clear();
    }
    const auto& h = c.session.song().harmony;
    if (h.draft.empty()) draft_ = false;
    slot_ = std::clamp(slot_, 0, std::max(0, static_cast<int>(h.draft.size()) - 1));
    if (draft_ && browser_ == Browser::None && !taking_ && !reading_ && !padPage_ && selectedBase_ != h.draft[slot_])
      choice_ = selectedBase_ = h.draft[slot_];
    if (browser_ == Browser::Finder) finder_.sync(c, draft_ ? slot_ : -1);
  }
  const std::vector<Voiced>& voices(const Harmony& h) {
    if (h.smooth != cached_.smooth || h.key != cached_.key || h.octave != cached_.octave || h.scale != cached_.scale ||
        h.draft != cached_.draft) {
      cached_ = saveIdea(h, "");
      voices_ = voiceDraft(h);
    }
    return voices_;
  }
  bool live() const { return midi_ && livePads_ && !learn_; }
  void updatePads(Context& c) {
    if (!live()) return;
    const auto& h = c.session.song().harmony;
    std::span<const int> previous;
    if (h.smooth && !h.draft.empty() && (!draft_ || slot_ > 0))
      previous = voices(h)[draft_ ? static_cast<std::size_t>(slot_ - 1) : h.draft.size() - 1].pitches;
    auto assignments = makeChordPads(h, choice_, previous);
    if (installedToken_ == token_ && installedPads_ == assignments) return;
    c.session.setChordPads(token_, c.track, assignments);
    installedToken_ = token_;
    installedPads_ = assignments;
  }
  void setMidi(Context& c, bool enabled, bool learn = false) {
    if (trigger_ >= 0 && preview_ && !draftPlaying_) c.session.stopSongPreview();
    trigger_ = -1;
    midi_ = enabled;
    learn_ = enabled && learn;
    held_.reset();
    midiChannel_ = c.session.track(c.track).channel;
    token_ = c.session.captureInput(enabled, enabled && !learn_ ? midiChannel_ : -1);
    if (learn_) {
      ensureChordInstrument(c);
      c.flash = "Play a chord on MIDI ch " + std::to_string(midiChannel_ + 1) + " · Enter keeps it · K suggests keys";
    } else if (enabled) {
      if (live()) {
        c.session.stopSongPreview();
        ensureChordInstrument(c);
        updatePads(c);
      }
      c.flash = std::string(live() ? "Held" : "Timed") + " white key pads · ch " + std::to_string(midiChannel_ + 1) +
                " · H switches · F9 releases";
    } else
      c.flash = "MIDI chord mode off";
  }
  void listen(Context& c, const MidiMessage& m) {
    if (m.type() != 0x90 && m.type() != 0x80) return;
    if (m.type() == 0x80 || !m.data2) {
      held_.reset(m.data1);
      return;
    }
    if (held_.none()) played_.clear();
    held_.set(m.data1);
    if (std::find(played_.begin(), played_.end(), m.data1) == played_.end()) played_.push_back(m.data1);
    matches_ = identifyChord(played_);
    try {
      auto captured = captureChord(c.session.song().harmony, played_);
      captured.velocity = m.data2;
      captured.rows = choice_.rows;
      captured.gate = choice_.gate;
      captured.play = choice_.play;
      choice_ = std::move(captured);
      feedback_ = matches_.empty() ? "Your voicing" : matches_.front().name;
      if (matches_.size() > 1) feedback_ += "  or  " + matches_[1].name;
    } catch (const std::exception& ex) {
      feedback_ = ex.what();
      c.flash = feedback_;
    }
  }
  void selectSlot(Context& c, int i) {
    const auto& h = c.session.song().harmony;
    if (h.draft.empty()) {
      c.flash = "Choose a chord with 1–7, then press Enter";
      return;
    }
    draft_ = true;
    slot_ = std::clamp(i, 0, static_cast<int>(h.draft.size()) - 1);
    choice_ = selectedBase_ = h.draft[slot_];
  }
  void append(Context& c) {
    auto s = c.session.song();
    auto& list = s.harmony.draft;
    int i = draft_ ? slot_ + 1 : static_cast<int>(list.size());
    list.insert(list.begin() + i, choice_);
    if (change(c, std::move(s), "Chords · add")) {
      slot_ = i;
      c.flash = canStartParts(c.session.song())
                    ? "Added to draft · Space previews · ! starts the first loop"
                    : "Added to draft · Space previews · i writes notes · N writes a new pattern";
    }
  }
  void replace(Context& c) {
    auto s = c.session.song();
    if (s.harmony.draft.empty()) {
      append(c);
      return;
    }
    s.harmony.draft[slot_] = choice_;
    if (change(c, std::move(s), "Chords · replace")) c.flash = "Updated slot " + std::to_string(slot_ + 1);
  }
  void playPreview(Context& c, const Song& temp, bool loop, bool singleSlot = false) {
    ensureChordInstrument(c);
    int first = 0;
    if (backing_) {
      first = c.cursor.global(c.session);
      if (singleSlot) {
        const auto& slots = c.session.song().harmony.draft;
        for (int i = 0; i < slot_; ++i) first += slots[i].rows;
      }
    }
    const bool inSong = backing_ && first < c.session.song().totalRows();
    if (!inSong) first = 0;
    c.session.previewSong(temp, {first, loop ? LoopMode::Song : LoopMode::Once}, inSong ? c.track : -1);
    previewStart_ = first;
    if (backing_ && !inSong) c.flash = "Slot past end of arrangement · hearing chord alone";
  }
  void toggleBacking(Context& c) {
    backing_ = !backing_;
    c.session.stopSongPreview();
    hearing_ = -1;
    preview_ = draftPlaying_ = false;
    c.flash = backing_ ? "Backing on · hear the arrangement from the cursor · Space or 1–7"
                       : "Backing off · hear this instrument alone";
  }
  void fromTracker(Context& c) {
    try {
      const auto& p = pattern(c);
      const auto& s = c.session.song();
      std::vector<int> notes;
      int velocity = 1;
      for (const auto& n : p.notes) {
        if (n.track != c.track || n.row != c.cursor.row || n.note < 0) continue;
        notes.push_back(n.note + s.order[c.cursor.order].transpose);
        velocity = std::max(velocity, n.velocity);
      }
      if (notes.empty()) {
        c.flash = "No notes on this strip at the tracker cursor";
        return;
      }
      Chord captured = captureChord(s.harmony, notes);
      captured.velocity = velocity;
      captured.rows = choice_.rows;
      captured.gate = choice_.gate;
      captured.play = choice_.play;
      choice_ = std::move(captured);
      played_ = std::move(notes);
      matches_ = identifyChord(played_);
      feedback_ = matches_.empty() ? "Tracker voicing" : matches_.front().name;
      preview(c);
      c.flash = feedback_ + " · from tracker · Enter keeps these pitches · K finds keys";
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  }
  void preview(Context& c, bool whole = false, bool loop = false) {
    if (live()) {
      updatePads(c);
      const auto& tr = c.module.transport();
      if (!whole && (held_.any() || (tr.playing.load() && !tr.preview.load()) || c.session.followsClock())) {
        c.flash = "Pads updated · play a white key";
        return;
      }
    }
    try {
      auto temp = previewDraft(c.session.song(), c.cursor.order, c.track, whole ? nullptr : &choice_,
                               !whole && draft_ ? slot_ : -1);
      playPreview(c, temp, loop, !whole && draft_);
      preview_ = true;
      draftPlaying_ = whole;
      if (!whole) {
        auto warning = polyphony(c.session, c.track).warning(voicesNeeded(c));
        if (!warning.empty()) c.flash = std::move(warning);
      }
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  }
  void firstLoop(Context& c) {
    const auto& source = c.session.song();
    PartPlan plan;
    plan.parts[c.track].pick = "all";
    plan.destination = PartDestination::Start;
    try {
      auto placed = placeParts(source, plan, scoreParts(source, plan));
      const int rows = placed.song.totalRows();
      if (!change(c, std::move(placed.song), "First loop")) return;
      ensureChordInstrument(c);
      c.cursor.seek(c.session, 0);
      c.request = Context::Request::ShowTracker;
      c.flash = "First loop · " + std::to_string(rows) + " rows · Space plays · C returns to your draft";
    } catch (const std::exception& error) {
      c.flash = error.what();
    }
  }
  void write(Context& c, bool fresh, bool replaceExisting = false) {
    Song s = c.session.song();
    const int index = c.cursor.patternIndex(c.session);
    try {
      if (fresh)
        insertDraft(s, c.cursor.order, c.track);
      else
        writeDraft(s, index, c.track, c.cursor.row, replaceExisting, s.order[c.cursor.order].transpose);
    } catch (const std::exception& ex) {
      c.flash = std::string(ex.what()) + (fresh ? "" : " · N writes a new pattern");
      return;
    }
    const int added = static_cast<int>(s.order.size() - c.session.song().order.size());
    const SectionEdit edit = fresh ? SectionEdit{SectionEdit::Insert, c.cursor.order + 1, added} : SectionEdit{};
    if (!arrange(c, std::move(s), "Chords → tracker", edit)) return;
    ensureChordInstrument(c);
    if (fresh) c.cursor.moveOrder(c.session, 1);
    c.request = Context::Request::ShowTracker;
    c.flash = "Wrote editable chord notes · ^Z undoes · C returns to your draft";
  }
  void nudge(Context& c, int d, bool coarse) {
    auto s = c.session.song();
    auto& h = s.harmony;
    auto& ch = choice_;
    bool setting = false;
    if (field_ >= 2 && field_ <= 5) ch.octaves.clear();
    switch (field_) {
      case 0:
        h.key = wrap(h.key + d, 12);
        setting = true;
        break;
      case 1: {
        auto list = scales();
        int i = static_cast<int>(&scaleFor(h.scale) - list.data());
        h.scale = list[wrap(i + d, static_cast<int>(list.size()))].id;
        setting = true;
        break;
      }
      case 2: {
        auto list = qualities();
        int i = static_cast<int>(&qualityFor(ch.quality) - list.data());
        ch.quality = list[wrap(i + d * (coarse ? 5 : 1), static_cast<int>(list.size()))].id;
        if (ch.quality == "custom" && ch.custom.empty()) ch.custom = {0, 4, 7};
        ch.inversion = 0;
        break;
      }
      case 3: {
        const auto& q = qualityFor(ch.quality);
        int n = q.stack ? q.stack : static_cast<int>(ch.quality == "custom" ? ch.custom.size() : q.intervals.size());
        ch.inversion = wrap(ch.inversion + d, n);
        break;
      }
      case 4: {
        const auto spacings = voicings();
        int i = static_cast<int>(std::find(spacings.begin(), spacings.end(), ch.voicing) - spacings.begin());
        ch.voicing = spacings[wrap(i + d, static_cast<int>(spacings.size()))];
        break;
      }
      case 5:
        ch.bass = wrap(ch.bass + 1 + d, 13) - 1;
        break;
      case 6:
        h.octave = std::clamp(h.octave + d, 0, 6);
        setting = true;
        break;
      case 7:
        ch.rows = std::clamp(ch.rows + d * (coarse ? s.rowsPerBeat : 1), 1, 512);
        break;
      case 8:
        ch.velocity = std::clamp(ch.velocity + d * (coarse ? 10 : 1), 1, 127);
        break;
      case 9:
        ch.gate = std::clamp(ch.gate + d * (coarse ? .1 : .01), .05, 1.);
        break;
      case 10:
        ch.strum = std::clamp(ch.strum + d * (coarse ? .1 : .01), -.95, .95);
        break;
      case 11:
        h.smooth = !h.smooth;
        setting = true;
        break;
      case 12:
        ch.accidental = std::clamp(ch.accidental + d, -1, 1);
        break;
      case 13:
        ch.octave = std::clamp(ch.octave + d, -10, 10);
        break;
    }
    if (setting) change(c, std::move(s), "Chords · " + std::string(options[field_]));
    preview(c);
  }
  void custom(Context& c) {
    std::string intervals;
    for (int i : choice_.custom) intervals += (intervals.empty() ? "" : " ") + std::to_string(i);
    prompt(c, "Custom intervals · semitones above root, separated by spaces", intervals,
           [this](Context& ctx, const std::string& str) {
             std::istringstream in(str);
             std::vector<int> values;
             int v;
             while (in >> v) values.push_back(v);
             if (!in.eof() || values.empty() || values.size() > 12 ||
                 std::any_of(values.begin(), values.end(), [](int x) { return x < 0 || x > 36; })) {
               ctx.flash = "Use 1–12 intervals in the range 0…36";
               return;
             }
             std::sort(values.begin(), values.end());
             if (std::adjacent_find(values.begin(), values.end()) != values.end()) {
               ctx.flash = "Each custom interval must be distinct";
               return;
             }
             choice_.quality = "custom";
             choice_.custom = std::move(values);
             choice_.inversion = 0;
             choice_.octaves.clear();
             preview(ctx);
           });
  }
  void pin(Context& c) {
    auto song = c.session.song();
    auto& pins = song.harmony.favorites;
    auto it = std::find(pins.begin(), pins.end(), choice_);
    const bool adding = it == pins.end();
    if (adding)
      pins.push_back(choice_);
    else
      pins.erase(it);
    if (change(c, std::move(song), adding ? "Pin chord" : "Unpin chord"))
      c.flash = adding ? "Pinned in this project · P opens favorites" : "Unpinned";
  }
  std::vector<Chord> shapes(Context& c) const {
    if (family_ == kFavorites) return c.session.song().harmony.favorites;
    std::vector<Chord> result;
    for (const auto& q : qualities()) {
      if (qualityFamily(q) != families[family_]) continue;
      auto ch = choice_;
      ch.quality = q.id;
      ch.custom.clear();
      ch.octaves.clear();
      ch.inversion = 0;
      result.push_back(std::move(ch));
    }
    return result;
  }
  void pick(Context& c, int index, bool hear = true) {
    if (browser_ == Browser::Keys) {
      browse_ = std::clamp(index, 0, std::max(0, static_cast<int>(keys_.size()) - 1));
      return;
    }
    const auto list = shapes(c);
    browse_ = std::clamp(index, 0, std::max(0, static_cast<int>(list.size()) - 1));
    if (list.empty()) return;
    choice_ = list[browse_];
    if (hear) preview(c);
  }
  void openBrowser(Context& c, bool pins) {
    if (learn_) setMidi(c, false);
    browser_ = Browser::Shapes;
    previous_ = choice_;
    const auto group = qualityFamily(qualityFor(choice_.quality));
    family_ = 0;
    for (int i = 0; i < kFavorites; ++i)
      if (families[i] == group) family_ = i;
    if (pins) family_ = kFavorites;
    const auto list = shapes(c);
    browse_ = 0;
    for (std::size_t i = 0; i < list.size(); ++i)
      if (list[i].quality == choice_.quality) {
        browse_ = static_cast<int>(i);
        break;
      }
    pick(c, browse_, false);
  }
  void matchKeys(Context& c) {
    auto pitches = played_;
    if (pitches.empty()) {
      const auto& h = c.session.song().harmony;
      for (const auto& v : voiceDraft(h)) pitches.insert(pitches.end(), v.pitches.begin(), v.pitches.end());
      if (pitches.empty()) pitches = voiceChord(h, choice_).pitches;
    }
    if (learn_) setMidi(c, false);
    keys_ = identifyScales(pitches);
    previous_ = choice_;
    browser_ = Browser::Keys;
    browse_ = 0;
  }
  void symbol(Context& c) {
    prompt(c, "Chord symbol · root, quality and optional /bass", "", [this](Context& ctx, const std::string& text) {
      try {
        auto named = chordFromSymbol(ctx.session.song().harmony, text);
        named.rows = choice_.rows;
        named.velocity = choice_.velocity;
        named.strum = choice_.strum;
        named.gate = choice_.gate;
        named.play = choice_.play;
        choice_ = std::move(named);
        field_ = 2;
        preview(ctx);
        ctx.flash = draft_ ? "Enter updates the selected slot" : "Enter adds it to the draft";
      } catch (const std::exception& ex) {
        ctx.flash = ex.what();
      }
    });
  }

  void saveDraft(Context& c) {
    const auto& h = c.session.song().harmony;
    if (h.draft.empty()) {
      c.flash = "Add a slot with Enter before saving a draft";
      return;
    }
    if (h.ideas.size() >= kMaxChordIdeas) {
      c.flash = "All 16 draft slots are full · V manages them";
      return;
    }
    prompt(c, "Save current chord draft as", "", [this](Context& ctx, const std::string& name) {
      auto song = ctx.session.song();
      auto& harmony = song.harmony;
      harmony.ideas.push_back(saveIdea(harmony, name));
      if (change(ctx, std::move(song), "Chords · save draft")) {
        browse_ = static_cast<int>(ctx.session.song().harmony.ideas.size());
        ctx.flash = "Stored " + name + " · V compares saved drafts";
      }
    });
  }

  void showDrafts(Context& c) {
    if (midi_) setMidi(c, false);
    previous_ = choice_;
    browser_ = Browser::Ideas;
    browse_ = 0;
    hearing_ = -1;
    c.session.stopSongPreview();
  }

  void hearIdea(Context& c, bool loop) {
    const auto& play = c.module.transport();
    if (hearing_ == browse_ && play.preview.load() && play.playing.load() &&
        (play.mode.load() != LoopMode::Once) == loop) {
      c.session.stop();
      hearing_ = -1;
      return;
    }
    auto source = c.session.song();
    if (browse_ > 0) recallIdea(source.harmony, source.harmony.ideas[browse_ - 1]);
    try {
      auto temp = previewDraft(source, c.cursor.order, c.track);
      playPreview(c, temp, loop);
      hearing_ = browse_;
      preview_ = draftPlaying_ = true;
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  }

  bool ideaEvent(Context& c, const Event& e) {
    const auto& h = c.session.song().harmony;
    int count = static_cast<int>(h.ideas.size());
    browse_ = std::clamp(browse_, 0, count);
    auto key = [&](char k) { return e == Event::Character(k); };
    if (e == Event::ArrowDown || e == Event::ArrowUp || e == Event::Home || e == Event::End) {
      browse_ = e == Event::Home  ? 0
                : e == Event::End ? count
                                  : std::clamp(browse_ + (e == Event::ArrowUp ? -1 : 1), 0, count);
    } else if (key(' ') || key('o'))
      hearIdea(c, key('o'));
    else if (key('n'))
      saveDraft(c);
    else if (key('r') && browse_ > 0) {
      prompt(c, "Rename saved draft", h.ideas[browse_ - 1].name,
             [n = browse_ - 1](Context& ctx, const std::string& name) {
               auto song = ctx.session.song();
               if (n >= static_cast<int>(song.harmony.ideas.size())) return;
               song.harmony.ideas[n].name = name;
               change(ctx, std::move(song), "Chords · rename saved draft");
             });
    } else if ((key('x') || e == Event::Delete) && browse_ > 0) {
      auto song = c.session.song();
      song.harmony.ideas.erase(song.harmony.ideas.begin() + browse_ - 1);
      if (change(c, std::move(song), "Chords · remove saved draft")) {
        browse_ = std::min(browse_, count - 1);
        c.session.stopSongPreview();
        hearing_ = -1;
        c.flash = "Saved copy removed · Ctrl+Z undoes";
      }
    } else if (e == Event::Return || e == Event::Escape || key('V')) {
      if (e == Event::Return && browse_ > 0) {
        auto song = c.session.song();
        const auto& idea = h.ideas[browse_ - 1];
        recallIdea(song.harmony, idea);
        const auto name = idea.name;
        if (!change(c, std::move(song), "Chords · recall draft")) return true;
        choice_ = c.session.song().harmony.draft.front();
        slot_ = 0;
        draft_ = false;
        played_.clear();
        c.flash = "Recalled " + name + " · Ctrl+Z restores your draft";
      }
      c.session.stopSongPreview();
      hearing_ = -1;
      browser_ = Browser::None;
    } else if (key('?') || key('q') || key('p') ||
               (e.is_character() && e.character().size() == 1 &&
                std::string("SACDUEBTIONMRLF").find(e.character()[0]) != std::string::npos))
      return false;
    return true;
  }

  Element backingBadge(Context& c) {
    return c.button(badge(backing_ ? "b +Song" : "b Solo", backing_ ? palette::green : palette::dim, backing_),
                    Event::Character('b'));
  }
  Element renderIdeas(Context& c) {
    const auto& h = c.session.song().harmony;
    const auto& status = c.module.transport();
    const int count = static_cast<int>(h.ideas.size());
    browse_ = std::clamp(browse_, 0, count);
    const int height = std::max(1, c.height - 10);
    const int width = std::clamp(c.width * 2 / 5, 25, 46);
    const int first = std::clamp(browse_ - height / 2, 0, std::max(0, count + 1 - height));
    Elements items;
    for (int i = first; i < std::min(first + height, count + 1); ++i) {
      const auto name = i ? h.ideas[i - 1].name : "Working draft";
      const bool active = i == browse_;
      const bool audible = i == hearing_ && status.preview.load() && status.playing.load();
      auto line = hbox({text(audible  ? " ▶ "
                             : active ? " › "
                                      : "   ") |
                            color(audible ? palette::green : palette::accent),
                        text(fit(name, width - 11)) | color(i ? palette::text : palette::lilac), filler(),
                        text(padded(static_cast<int>(i ? h.ideas[i - 1].draft.size() : h.draft.size())) + " ") |
                            color(palette::dim)}) |
                  bgcolor(active ? palette::raised : palette::bg);
      items.push_back(c.item(line, [this, i](Context&) { browse_ = i; }, {}, Event::Character(' ')));
    }
    if (!count) {
      items.push_back(text(""));
      items.push_back(text(" n   Store current draft") | color(palette::value));
    }
    items.push_back(filler());
    items.push_back(text(" n Save  r Rename  x Delete") | color(palette::dim));
    Harmony selected;
    if (browse_)
      recallIdea(selected, h.ideas[browse_ - 1]);
    else
      recallIdea(selected, saveIdea(h, ""));
    const auto& voiced = voices(selected);
    std::string label = scaleNote(selected, 1) + " " + std::string(scaleFor(selected.scale).label);
    Elements lines;
    lines.push_back(hbox({badge(label, palette::lilac, false),
                          text(" " + std::to_string(chordRows(selected)) + " rows") | color(palette::dim),
                          text(selected.smooth ? " · smooth" : "") | color(palette::value)}));
    lines.push_back(separator());
    if (voiced.empty()) lines.push_back(text(" Enter returns to the chord pads") | color(palette::dim));
    const bool running = hearing_ == browse_ && status.preview.load() && status.playing.load();
    const int at = running ? status.global.load() - previewStart_ : -1;
    int live = -1, row = 0;
    for (int i = 0; i < static_cast<int>(voiced.size()); ++i) {
      if (at >= row && at < row + selected.draft[i].rows) live = i;
      row += selected.draft[i].rows;
    }
    const int start = std::max(0, live - height / 2);
    for (int i = start; i < std::min(start + height, static_cast<int>(voiced.size())); ++i) {
      const auto& chord = voiced[i];
      lines.push_back(hbox({text(i == live ? " ▶ " : "   ") | color(palette::green),
                            text(fit(chord.name, 16)) | bold | color(i == live ? palette::green : palette::lilac) |
                                size(WIDTH, EQUAL, 17),
                            text(fit(chord.degree, 6)) | color(palette::dim) | size(WIDTH, EQUAL, 7),
                            text(std::to_string(selected.draft[i].rows) + " r") | color(palette::value), filler()}));
    }
    lines.push_back(filler());
    lines.push_back(text(" Space Hear   o Loop   Enter Recall") | color(palette::value));
    return vbox(
        {studioBar(c, "SAVED DRAFTS"),
         hbox({backingBadge(c), text(" Listen before recalling · your tracker stays unchanged") | color(palette::dim)}),
         hbox({pane("Drafts · " + std::to_string(count) + " / 16", vbox(items), true) | size(WIDTH, EQUAL, width),
               pane("Preview", vbox(lines), false) | flex}) |
             flex});
  }

  Voiced currentVoice(Context& c, const Chord& shape) {
    const auto& h = c.session.song().harmony;
    std::span<const int> previous;
    if (h.smooth && !h.draft.empty() && (!draft_ || slot_ > 0))
      previous = voices(h)[draft_ ? static_cast<std::size_t>(slot_ - 1) : h.draft.size() - 1].pitches;
    return voiceChord(h, shape, previous);
  }
  int voicesNeeded(Context& c) {
    if (browser_ == Browser::Play && playPanel_.all()) {
      const auto& h = c.session.song().harmony;
      const auto& list = voices(h);
      int need = 0;
      for (std::size_t i = 0; i < list.size(); ++i) {
        auto ch = h.draft[i];
        ch.play = choice_.play;
        need = std::max(need, playPolyphony(ch, static_cast<int>(list[i].pitches.size())));
      }
      return need;
    }
    int count = static_cast<int>(currentVoice(c, choice_).pitches.size());
    return live() ? count : playPolyphony(choice_, count);
  }
  void voiceCount(Context& c) {
    int need = voicesNeeded(c);
    auto p = polyphony(c.session, c.track);
    if (fitVoices(c.session, c.track, need)) {
      preview(c);
      c.flash = "Polyphony raised for this chord · Ctrl+Z undoes";
    } else if (!p.current && c.session.song().midiOut.tracks[c.track].channel)
      c.flash = "External MIDI · set polyphony on the receiving instrument";
    else if (!p.current)
      c.flash = "Choose a pitched instrument first";
    else if (p.current >= need)
      c.flash = "Enough voices for this chord";
    else
      c.flash = p.warning(need);
  }
  void auditionPlay(Context& c, bool draft, bool original, bool loop) {
    comparingPlay_ = original;
    if (!draft) {
      if (original) std::swap(previous_, choice_);
      preview(c, false, loop);
      if (original) std::swap(previous_, choice_);
      if (original) c.flash = "Before · Space hears this edit";
      return;
    }
    try {
      auto song = c.session.song();
      auto& list = song.harmony.draft;
      if (playPanel_.all()) {
        if (!original)
          for (auto& item : list) item.play = choice_.play;
      } else if (draft_)
        list[slot_] = choice_;
      else
        list.push_back(choice_);
      auto temp = previewDraft(song, c.cursor.order, c.track);
      playPreview(c, temp, loop);
      preview_ = draftPlaying_ = true;
      c.flash = original ? "Original draft" : "Draft preview · Enter keeps the edit";
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  }
  bool playEvent(Context& c, const Event& e) {
    using A = ChordPlayPanel::Action;
    const auto action = playPanel_.handle(c, e, choice_, static_cast<int>(currentVoice(c, choice_).pitches.size()));
    const auto& tr = c.module.transport();
    const bool loop = tr.preview.load() && tr.playing.load() && tr.mode.load() != LoopMode::Once;
    switch (action) {
      case A::Pass:
        return false;
      case A::Handled:
        break;
      case A::Fit:
        comparingPlay_ = false;
        voiceCount(c);
        break;
      case A::Backing:
        toggleBacking(c);
        break;
      case A::Hear:
        auditionPlay(c, playPanel_.all(), false, loop);
        break;
      case A::Compare:
        auditionPlay(c, playPanel_.all(), true, loop);
        break;
      case A::Draft:
        auditionPlay(c, true, false, loop);
        break;
      case A::Loop:
        if (loop)
          c.session.stopSongPreview();
        else
          auditionPlay(c, playPanel_.all(), false, true);
        break;
      case A::Cancel:
      case A::Accept:
        if (action == A::Cancel) {
          choice_ = previous_;
          c.flash = "Play style discarded";
        } else if (playPanel_.all() || draft_) {
          auto song = c.session.song();
          if (playPanel_.all()) {
            for (auto& item : song.harmony.draft) item.play = choice_.play;
          } else
            song.harmony.draft[slot_] = choice_;
          if (!change(c, std::move(song), "Chords · play style")) return true;
          if (draft_)
            selectSlot(c, slot_);
          else
            choice_.rows = previous_.rows;
          c.flash = playPanel_.all() ? "Updated all rhythms · ^Z undoes" : "Updated slot · ^Z undoes";
        } else
          c.flash = "Style selected · Enter adds this shape to the draft";
        c.session.stopSongPreview();
        browser_ = Browser::None;
        preview_ = draftPlaying_ = false;
        break;
    }
    return true;
  }
  bool buildEvent(Context& c, const Event& e) {
    using A = ChordBuilder::Action;
    switch (builder_.handle(c, e, choice_)) {
      case A::Pass:
        return false;
      case A::Preview:
        preview(c);
        break;
      case A::Compare:
        std::swap(choice_, previous_);
        preview(c);
        std::swap(choice_, previous_);
        if (live()) updatePads(c);
        c.flash = "Original chord · Space hears your edit";
        break;
      case A::Cancel:
        choice_ = previous_;
        c.session.stopSongPreview();
        browser_ = Browser::None;
        if (live()) updatePads(c);
        break;
      case A::Accept:
        browser_ = Browser::None;
        field_ = 2;
        c.flash = draft_ ? "Enter replaces the selected slot" : "Enter adds this chord to the draft";
        break;
      case A::Handled:
        break;
    }
    return true;
  }
  bool findEvent(Context& c, const Event& e) {
    using A = ChordFinder::Action;
    const auto action = finder_.handle(c, e);
    if (action == A::Pass) return false;
    if (action == A::Handled) return true;
    if (action == A::Cancel || action == A::Original)
      choice_ = previous_;
    else if (const auto* selected = finder_.selected())
      choice_ = *selected;
    if (action == A::Cancel || action == A::Accept) {
      finder_.leave(c);
      browser_ = Browser::None;
      if (action == A::Cancel)
        c.session.stopSongPreview();
      else {
        field_ = 2;
        c.flash = draft_ ? "Enter replaces the selected slot" : "Enter adds this chord to the draft";
      }
    } else if (action == A::Fit)
      voiceCount(c);
    else if (action == A::Pin)
      pin(c);
    else {
      preview(c);
      if (action == A::Original) c.flash = "Palette chord · Space hears the match";
    }
    return true;
  }
  bool browseEvent(Context& c, const Event& e) {
    if (browser_ == Browser::Finder) return findEvent(c, e);
    if (browser_ == Browser::Builder) return buildEvent(c, e);
    if (browser_ == Browser::Ideas) return ideaEvent(c, e);
    const bool keys = browser_ == Browser::Keys;
    if (e == Event::Escape || e == Event::Character('f')) {
      choice_ = previous_;
      browser_ = Browser::None;
      c.session.stopSongPreview();
    } else if (e == Event::Return) {
      if (keys) {
        auto song = c.session.song();
        song.harmony.key = keys_.at(browse_).key;
        song.harmony.scale = keys_.at(browse_).scale;
        if (change(c, std::move(song), "Chords · change key and scale")) {
          if (!played_.empty()) {
            try {
              auto ch = captureChord(c.session.song().harmony, played_);
              ch.rows = choice_.rows;
              ch.velocity = choice_.velocity;
              ch.gate = choice_.gate;
              ch.play = choice_.play;
              choice_ = std::move(ch);
            } catch (const std::exception& ex) {
              c.flash = ex.what();
            }
          }
          c.flash = "New key applied to the draft · ^Z undoes";
        }
      } else if (shapes(c).empty()) {
        c.flash = "No favorites · * pins the current shape";
        return true;
      } else {
        field_ = 2;
        c.flash = draft_ ? "Enter updates this slot" : "Enter adds this chord to the draft";
      }
      browser_ = Browser::None;
    } else if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::PageDown || e == Event::PageUp ||
               e == Event::Home || e == Event::End) {
      const int index = e == Event::Home  ? 0
                        : e == Event::End ? 10000
                                          : browse_ + (e == Event::ArrowDown  ? 1
                                                       : e == Event::ArrowUp  ? -1
                                                       : e == Event::PageDown ? 8
                                                                              : -8);
      pick(c, index);
    } else if (!keys &&
               (e == Event::Tab || e == Event::TabReverse || e == Event::ArrowRight || e == Event::ArrowLeft)) {
      family_ = wrap(family_ + (e == Event::Tab || e == Event::ArrowRight ? 1 : -1), kFavorites + 1);
      pick(c, 0);
    } else if (!keys && e == Event::Character('*')) {
      pin(c);
      if (family_ == kFavorites) pick(c, browse_, false);
    } else if (!keys && (e == Event::Character(' ') || e == Event::Character('z'))) {
      preview(c);
    } else if (!keys && family_ != kFavorites && e.is_character() && e.character().size() == 1 &&
               e.character()[0] >= '1' && e.character()[0] <= '7') {
      choice_.degree = e.character()[0] - '0';
      preview(c);
    } else if (e == Event::Character('q') || e == Event::Character('?') || e == Event::Character('p') ||
               (e.is_character() && e.character().size() == 1 &&
                std::string("SACDUEBTIONMRLF").find(e.character()[0]) != std::string::npos))
      return false;
    return true;
  }
  Element renderBrowser(Context& c) {
    if (browser_ == Browser::Finder) return finder_.render(c, backingBadge(c));
    if (browser_ == Browser::Builder)
      return builder_.render(c, choice_, currentVoice(c, choice_), currentVoice(c, previous_), backingBadge(c));
    if (browser_ == Browser::Ideas) return renderIdeas(c);
    const auto& harmony = c.session.song().harmony;
    const int visible = std::max(1, c.height - 8);
    Elements rows;
    if (browser_ == Browser::Keys) {
      const int count = static_cast<int>(keys_.size());
      int start = std::clamp(browse_ - visible / 2, 0, std::max(0, count - visible));
      for (int i = start; i < std::min(start + visible, count); ++i) {
        const auto& match = keys_[i];
        const auto& scale = scaleFor(match.scale);
        Harmony test;
        test.scale = match.scale;
        test.key = match.key;
        std::string tonesInKey;
        for (int d = 1; d <= 7; ++d) tonesInKey += " " + scaleNote(test, d);
        auto score = match.outside ? std::to_string(match.outside) + " outside" : "all fit";
        Elements parts = {text(i == browse_ ? " › " : "   ") | color(palette::accent),
                          text(scaleNote(test, 1) + " " + std::string(scale.label)) | bold | color(palette::lilac) |
                              size(WIDTH, EQUAL, 24),
                          text(score) | color(match.outside ? palette::dim : palette::green) | size(WIDTH, EQUAL, 11),
                          text(tonesInKey) | color(palette::value) | size(WIDTH, EQUAL, 26)};
        if (c.width > 86) parts.push_back(text(std::string(scale.feel)) | color(palette::text));
        parts.push_back(filler());
        rows.push_back(c.item(hbox(parts) | bgcolor(i == browse_ ? palette::raised : palette::bg),
                              [this, i](Context&) { browse_ = i; }));
      }
      rows.push_back(filler());
      return vbox({studioBar(c, "MATCH KEYS"),
                   text(played_.empty() ? " Fits the pitch classes in your draft or selected chord"
                                        : " Fits the last chord played in Listen mode") |
                       color(palette::accent),
                   pane("↑↓ Explore scales · ranked by notes outside the scale", vbox(rows), true) | flex,
                   text(" Enter changes the draft's key and scale · Esc leaves it alone") | color(palette::value)});
    }
    const auto list = shapes(c);
    const auto& slots = voices(harmony);
    std::span<const int> prev;
    if (harmony.smooth && !slots.empty() && (!draft_ || slot_ > 0))
      prev = slots[draft_ ? slot_ - 1 : static_cast<int>(slots.size()) - 1].pitches;
    const int count = static_cast<int>(list.size());
    browse_ = std::clamp(browse_, 0, std::max(0, count - 1));
    Elements groups;
    int firstGroup = std::clamp(family_ - visible / 2, 0, std::max(0, kFavorites + 1 - visible));
    for (int i = firstGroup; i <= std::min(firstGroup + visible - 1, kFavorites); ++i) {
      auto item = text(" " + std::string(families[i]) + (i == kFavorites ? " ★" : "")) |
                  color(i == family_ ? palette::bg : palette::text) |
                  bgcolor(i == family_ ? palette::accent : palette::surface);
      groups.push_back(c.item(item, [this, i](Context& ctx) {
        family_ = i;
        pick(ctx, 0);
      }));
    }
    groups.push_back(filler());
    const auto& favorites = harmony.favorites;
    int first = std::clamp(browse_ - visible / 2, 0, std::max(0, count - visible));
    for (int i = first; i < std::min(first + visible, count); ++i) {
      const auto& ch = list[i];
      const auto voice = voiceChord(harmony, ch, prev);
      const bool pinned = std::find(favorites.begin(), favorites.end(), ch) != favorites.end();
      Elements parts = {text(pinned         ? " ★ "
                             : i == browse_ ? " › "
                                            : "   ") |
                            color(palette::accent),
                        text(fit(voice.name, 19)) | color(palette::lilac) | bold | size(WIDTH, EQUAL, 20),
                        text(fit(voice.feel, 21)) | color(palette::text) | size(WIDTH, EQUAL, 22)};
      if (c.width >= 83) parts.push_back(text(ch.quality) | color(palette::dim) | size(WIDTH, EQUAL, 15));
      if (c.width >= 102) parts.push_back(text(tones(voice)) | color(palette::value));
      parts.push_back(filler());
      rows.push_back(c.item(hbox(parts) | bgcolor(i == browse_ ? palette::raised : palette::bg),
                            [this, i](Context& ctx) { pick(ctx, i); }));
    }
    if (!count) rows.push_back(text(" Pin any shape with * to keep it here") | color(palette::dim));
    rows.push_back(filler());
    const auto v = voiceChord(harmony, choice_, prev);
    const auto label = "Shape · " + std::to_string(count ? browse_ + 1 : 0) + "/" + std::to_string(count);
    return vbox({studioBar(c, "EXPLORE"),
                 hbox({badge(v.name, palette::lilac), text("  " + tones(v)) | color(palette::value), filler()}),
                 hbox({pane("← Family →", vbox(groups), false) | size(WIDTH, EQUAL, 19),
                       pane(label, vbox(rows), true) | flex}) |
                     flex,
                 text(" 1–7 degree   ↑↓ hear   Enter choose   * pin   Esc cancel") | color(palette::accent)});
  }

 public:
  bool active() const override {
    return midi_ || taking_ || finder_.listening() || (padPage_ && pads_.active()) || next_.capturing();
  }
  void stopAudition(Context& c) override {
    if (browser_ == Browser::Parts) parts_.stop(c);
    if (browser_ == Browser::Chart) chart_.stop(c);
  }
  bool reviewing() const override {
    return browser_ == Browser::Chart || browser_ == Browser::Parts || taking_ || reading_ ||
           browser_ == Browser::Leading || browser_ == Browser::Play || browser_ == Browser::Next ||
           (padPage_ && pads_.learning());
  }
  bool audition(Context& c) override {
    if (c.module.transport().playing.load() && (!preview_ || draftPlaying_))
      c.session.stop();
    else
      preview(c, true);
    return true;
  }
  void leave(Context& c) override {
    if (browser_ == Browser::Chart) chart_.close(c);
    if (browser_ == Browser::Parts) parts_.close(c);
    if (browser_ == Browser::Leading) voicePanel_.close(c);
    if (browser_ == Browser::Next) next_.close(c);
    if (padPage_) pads_.close(c);
    padPage_ = false;
    if (reading_) reader_.close(c);
    reading_ = false;
    if (browser_ == Browser::Finder) finder_.leave(c);
    if (taking_) take_.cancel(c);
    taking_ = false;
    if (midi_) setMidi(c, false);
    if (browser_ != Browser::None) choice_ = previous_;
    browser_ = Browser::None;
    if (preview_) c.session.stopSongPreview();
    preview_ = draftPlaying_ = false;
  }
  void tick(Context& c) override {
    sync(c);
    if (browser_ == Browser::Finder) return finder_.tick(c);
    if (browser_ == Browser::Next) return next_.tick(c);
    if (taking_) return take_.tick(c);
    if (padPage_) return pads_.tick(c);
    if (!midi_) return;
    if (midiChannel_ != c.session.track(c.track).channel) setMidi(c, true, learn_);
    while (auto input = c.module.popInput()) {
      if (input->token != token_ || input->msg.channel() != midiChannel_) continue;
      auto m = input->msg;
      if (learn_) {
        listen(c, m);
        continue;
      }
      if (live()) {
        if (m.type() == 0x90 && m.data2 && padDegree(m.data1)) {
          held_.set(m.data1);
          choice_.degree = padDegree(m.data1);
          choice_.velocity = m.data2;
        } else if (m.type() == 0x80 || (m.type() == 0x90 && !m.data2))
          held_.reset(m.data1);
        else if (m.type() == 0xb0 && (m.data1 == 120 || m.data1 == 123))
          held_.reset();
        continue;
      }
      if (m.type() == 0x90 && m.data2 > 0 && padDegree(m.data1)) {
        trigger_ = m.data1;
        choice_.degree = padDegree(m.data1);
        choice_.velocity = m.data2;
        preview(c);
      } else if ((m.type() == 0x80 || (m.type() == 0x90 && !m.data2)) && m.data1 == trigger_) {
        if (preview_ && !draftPlaying_) c.session.stopSongPreview();
        trigger_ = -1;
      }
    }
    updatePads(c);
  }
  bool beforeGlobal(Context& c, const Event& e) override {
    sync(c);
    if (browser_ == Browser::Chart) {
      auto action = chart_.handle(c, e);
      if (action == ChartPanel::Action::Pass) return false;
      if (action != ChartPanel::Action::Stay) {
        browser_ = Browser::None;
        const int focus = chart_.selected();
        backing_ = chart_.backing();
        chart_.close(c);
        if (action == ChartPanel::Action::Close)
          choice_ = previous_;
        else {
          selectSlot(c, focus);
          if (action == ChartPanel::Action::Parts && parts_.open(c, slot_)) {
            previous_ = choice_;
            browser_ = Browser::Parts;
          }
        }
      }
      return true;
    }
    if (browser_ == Browser::Parts) {
      auto action = parts_.handle(c, e);
      if (action == PartsPanel::Action::Pass) return false;
      if (action == PartsPanel::Action::Close) {
        parts_.close(c);
        browser_ = Browser::None;
        choice_ = previous_;
      }
      return true;
    }
    if (browser_ == Browser::Next) {
      auto action = next_.handle(c, e);
      if (action == NextPanel::Action::Pass) return false;
      backing_ = next_.backing();
      if (action != NextPanel::Action::Stay) {
        browser_ = Browser::None;
        if (action == NextPanel::Action::Load) {
          if (next_.replacement() >= 0)
            selectSlot(c, next_.replacement());
          else
            draft_ = false;
          choice_ = next_.choice();
          c.flash = draft_ ? "Edit this choice · Enter replaces the slot" : "Edit this choice · Enter adds at the end";
        } else if (next_.kept() >= 0)
          selectSlot(c, next_.kept());
        else
          choice_ = previous_;
        next_.close(c);
      }
      return true;
    }
    if (browser_ == Browser::Leading) {
      auto action = voicePanel_.handle(c, e);
      if (action == VoicePanel::Action::Pass) return false;
      backing_ = voicePanel_.backing();
      if (action != VoicePanel::Action::Stay) {
        browser_ = Browser::None;
        voicePanel_.close(c);
        if (action == VoicePanel::Action::Apply)
          selectSlot(c, voicePanel_.selected());
        else
          choice_ = previous_;
      }
      return true;
    }
    if (browser_ == Browser::Play) return playEvent(c, e);
    if (reading_) {
      const auto result = reader_.handle(c, e);
      if (result == ChordReadPanel::Result::Pass) return false;
      if (result == ChordReadPanel::Result::Accept || result == ChordReadPanel::Result::Cancel) {
        if (result == ChordReadPanel::Result::Accept) selectSlot(c, reader_.newSlot());
        reader_.close(c);
        reading_ = false;
      }
      return true;
    }
    if (taking_) {
      const auto action = take_.handle(c, e);
      if (action == ChordTakePanel::Action::Pass) return false;
      if (action == ChordTakePanel::Action::Accept || action == ChordTakePanel::Action::Cancel) {
        take_.cancel(c);
        taking_ = false;
        if (action == ChordTakePanel::Action::Accept) {
          selectSlot(c, static_cast<int>(c.session.song().harmony.draft.size()) - 1);
        } else
          c.flash = "Chord take discarded";
        if (padPage_) pads_.resume(c);
      }
      return true;
    }
    if (padPage_) {
      auto action = pads_.handle(c, e);
      if (action == ChordPadPanel::Action::Pass) return false;
      backing_ = pads_.backing();
      if (action == ChordPadPanel::Action::Close || action == ChordPadPanel::Action::Select) {
        if (action == ChordPadPanel::Action::Select) {
          choice_ = pads_.choice();
          draft_ = false;
          c.flash = "Edit the shape here · y then r updates the pad";
        }
        pads_.close(c);
        padPage_ = false;
      } else if (action == ChordPadPanel::Action::Record) {
        take_.open(c, choice_, true, backing_, &pads_.layout());
        taking_ = true;
        c.flash = "Play the mapped keys · F3 pauses for review";
      }
      return true;
    }
    if ((e == Event::Character(':') || e == Event::Character(';')) && browser_ == Browser::None) {
      if (!chart_.open(c, draft_ ? slot_ : -1, backing_)) return true;
      if (midi_) setMidi(c, false);
      c.session.stopSongPreview();
      preview_ = draftPlaying_ = false;
      previous_ = choice_;
      browser_ = Browser::Chart;
      return true;
    }
    if (e == Event::Character('Q') && browser_ == Browser::None) {
      if (!parts_.open(c, draft_ ? slot_ : -1)) return true;
      if (midi_) setMidi(c, false);
      c.session.stopSongPreview();
      preview_ = draftPlaying_ = false;
      previous_ = choice_;
      browser_ = Browser::Parts;
      return true;
    }
    if (e == Event::Character('w') && browser_ == Browser::None) {
      if (midi_) setMidi(c, false);
      c.session.stopSongPreview();
      preview_ = draftPlaying_ = false;
      previous_ = choice_;
      next_.open(c, draft_ ? slot_ : -1, backing_);
      browser_ = Browser::Next;
      return true;
    }
    if (e == Event::Character('v') && browser_ == Browser::None) {
      if (!voicePanel_.open(c, draft_ ? slot_ : -1, backing_)) return true;
      if (midi_) setMidi(c, false);
      c.session.stopSongPreview();
      preview_ = draftPlaying_ = false;
      previous_ = choice_;
      browser_ = Browser::Leading;
      return true;
    }
    if (e == Event::Character('y') && browser_ == Browser::None) {
      const bool held = live();
      if (midi_) setMidi(c, false);
      preview_ = draftPlaying_ = false;
      pads_.open(c, choice_, backing_, held);
      padPage_ = true;
      return true;
    }
    if (e == Event::Character('Z') && browser_ == Browser::None) {
      if (midi_) setMidi(c, false);
      preview_ = draftPlaying_ = false;
      reader_.open(c);
      reading_ = true;
      c.flash = "From cursor · 0 all rows · ← → group rows · Enter keeps";
      return true;
    }
    if (e == Event::Character('G') && browser_ == Browser::None) {
      if (midi_) setMidi(c, false);
      c.session.stopSongPreview();
      preview_ = draftPlaying_ = comparingPlay_ = false;
      previous_ = choice_;
      playPanel_.open(choice_);
      browser_ = Browser::Play;
      c.flash = "1–9 styles · a edits voices · o loops · v with the draft";
      return true;
    }
    if (e == Event::F3 && browser_ == Browser::None) {
      if (c.session.song().harmony.draft.size() >= kMaxDraftSlots) {
        c.flash = "Draft full · save a named draft and clear it first";
        return true;
      }
      const bool fromPads = midi_ && !learn_;
      if (midi_) setMidi(c, false);
      ensureChordInstrument(c);
      preview_ = draftPlaying_ = false;
      take_.open(c, choice_, fromPads, backing_);
      taking_ = true;
      c.flash = "Play on the controller · Tab switches keys and pads · F3 to review";
      return true;
    }
    if (e == Event::Character('/') && browser_ == Browser::None) {
      if (midi_) setMidi(c, false);
      previous_ = choice_;
      finder_.open(c, choice_, draft_ ? slot_ : -1);
      browser_ = Browser::Finder;
      c.flash = "Tab for richer shapes · g for MIDI · Enter chooses";
      return true;
    }
    if (e == Event::F4 && browser_ != Browser::Ideas && browser_ != Browser::Keys && browser_ != Browser::Finder) {
      voiceCount(c);
      return true;
    }
    if (e == Event::Character('H') && browser_ == Browser::None) {
      livePads_ = !livePads_;
      if (midi_ && !learn_)
        setMidi(c, true);
      else
        c.flash =
            livePads_ ? "F9 · live pads follow physical key length" : "F9 · timed pads use programmed strum and gate";
      return true;
    }
    if (e == Event::Character('p')) held_.reset();
    if (e == Event::Character('b') && browser_ != Browser::Keys) {
      toggleBacking(c);
      return true;
    }
    if (browser_ != Browser::None) return browseEvent(c, e);
    if (!e.is_character() || e.character().size() != 1) return false;
    const auto k = e.character()[0];
    if (k == '8' || k == '9') {  // 1–7 are chords here, so no digit changes the track
      c.flash = "1–7 play the chords of the scale · T changes the track";
      return true;
    }
    if (k < '1' || k > '7') return false;
    choice_.degree = k - '0';
    preview(c);
    return true;
  }
  bool onEvent(Context& c, const Event& e) override {
    if (padPage_) return false;
    if (browser_ == Browser::Finder) return findEvent(c, e);
    auto key = [&](char k) { return e == Event::Character(k); };
    if (e == Event::Tab || e == Event::TabReverse) {
      if (draft_)
        draft_ = false;
      else
        selectSlot(c, slot_);
    } else if (e == Event::Return) {
      if (draft_)
        replace(c);
      else
        append(c);
    } else if (key('f') || key('P'))
      openBrowser(c, key('P'));
    else if (key('*'))
      pin(c);
    else if (key('K'))
      matchKeys(c);
    else if (key('J'))
      symbol(c);
    else if (key('Y'))
      fromTracker(c);
    else if (key('n'))
      saveDraft(c);
    else if (key('V'))
      showDrafts(c);
    else if (key('o')) {
      const auto& tr = c.module.transport();
      if (draftPlaying_ && tr.preview.load() && tr.playing.load() && tr.mode.load() != LoopMode::Once)
        c.session.stop();
      else
        preview(c, true, true);
    } else if (key('c')) {
      auto song = c.session.song();
      if (!song.harmony.draft.empty()) {
        song.harmony.draft.clear();
        if (change(c, std::move(song), "Chords · clear working draft")) {
          c.session.stopSongPreview();
          slot_ = 0;
          draft_ = false;
          c.flash = "Working draft cleared · Ctrl+Z restores it";
        }
      }
    } else if (key('g'))
      setMidi(c, !learn_, true);
    else if (key('a'))
      append(c);
    else if (key('r'))
      replace(c);
    else if (key('z'))
      preview(c);
    else if (key('i'))
      write(c, false);
    else if (key('!'))
      firstLoop(c);
    else if (key('N'))
      write(c, true);
    else if (key('X'))
      prompt(c, "Overwrite draft range on this track? Type YES", "", [this](Context& ctx, const std::string& str) {
        if (str == "YES") write(ctx, false, true);
      });
    else if (key('e'))
      c.request = Context::Request::ChooseSound;
    else if (key('[') || key(']')) {
      c.track = wrap(c.track + (key('[') ? -1 : 1), c.session.trackCount());
      if (midi_) setMidi(c, true, learn_);
    } else if (e == Event::F9)
      setMidi(c, !midi_ || learn_);
    else if (key('u')) {
      if (learn_) setMidi(c, false);
      previous_ = choice_;
      builder_.open(c.session.song().harmony, choice_);
      browser_ = Browser::Builder;
    } else if (key('k'))
      custom(c);
    else if (key('j'))
      prompt(c, "Quality ID · triad, m9, maj13#11, 7b9…", "", [this](Context& ctx, const std::string& name) {
        for (auto& q : qualities())
          if (q.id == name) {
            if (name == "custom") {
              custom(ctx);
              return;
            }
            choice_.quality = name;
            choice_.inversion = 0;
            choice_.octaves.clear();
            preview(ctx);
            return;
          }
        ctx.flash = "Unknown quality · cycle with ← →";
      });
    else if (key('h')) {
      field_ = 11;
      nudge(c, 1, false);
    } else if (key('t')) {
      auto q = qualityFor(choice_.quality).stack;
      choice_.quality = qualities()[q >= 3 && q < 7 ? q - 2 : 0].id;
      choice_.inversion = 0;
      choice_.octaves.clear();
      field_ = 2;
      preview(c);
    } else if (key('x') || e == Event::Delete || e == Event::Backspace) {
      auto s = c.session.song();
      if (s.harmony.draft.empty()) return true;
      s.harmony.draft.erase(s.harmony.draft.begin() + slot_);
      change(c, std::move(s), "Chords · remove");
      sync(c);
      if (draft_) selectSlot(c, slot_);
    } else if (key('d')) {
      if (c.session.song().harmony.draft.empty()) return true;
      selectSlot(c, slot_);
      append(c);
    } else if (e == kShiftUp || e == kShiftDown) {
      auto s = c.session.song();
      int to = slot_ + (e == kShiftUp ? -1 : 1);
      if (to >= 0 && to < static_cast<int>(s.harmony.draft.size())) {
        std::swap(s.harmony.draft[slot_], s.harmony.draft[to]);
        if (change(c, std::move(s), "Chords · move")) selectSlot(c, to);
      }
    } else if (e == Event::ArrowUp || e == Event::ArrowDown) {
      int d = e == Event::ArrowUp ? -1 : 1;
      if (draft_) {
        selectSlot(c, slot_ + d);
        preview(c);
      } else
        field_ = wrap(field_ + d, kFields);
    } else if (auto n = nudgeOf(e); n.direction)
      nudge(c, n.direction, n.coarse);
    else
      return false;
    return true;
  }
  Hints guide(Context& c) override {
    if (reading_) return reader_.hints();
    if (taking_) return take_.hints();
    if (padPage_) return pads_.guide();
    if (browser_ != Browser::None) return hints(c);
    return {{"1–7", "Audition scale degrees"},
            {"t", "Extend through 7ths, 9ths, 11ths and 13ths"},
            {"f", "Explore chord families"},
            {"w", "Find the next chord by ear · append, replace or insert"},
            {"/", "Find chords by notes, sound, bass or top voice"},
            {"u", "Build a chord one tone at a time"},
            {"y", "16 custom chord pads and MIDI learn"},
            {"G", "Play styles, arpeggios and custom rhythms"},
            {"v", "Voice leading · fit and move voices across the draft"},
            {"F4", "Fit available voices to the current chord"},
            {"J", "Type a chord symbol with optional slash bass"},
            {":", "Chord sheet · type or paste symbols and in-key degrees"},
            {"⏎", draft_ ? "Replace selected slot" : "Add to working draft"},
            {"Spc", "Listen to the draft"},
            {"o", "Loop the draft"},
            {"b", "Toggle backing from the tracker cursor"},
            {"n", "Save a named draft"},
            {"V", "Compare, hear and recall saved drafts"},
            {"i", "Write to tracker at cursor"},
            {"!", "First loop · fit the empty arrangement to the draft at row zero"},
            {"N", "Write to fresh patterns after this section"},
            {"Q", "Chord parts · split draft voices across several tracks"},
            {"X", "Replace tracker range after confirmation"},
            {"Tab", "Switch between shape and draft slots"},
            {"↑↓ ←→", "Select or adjust a control"},
            {"[ ]", "Previous or next strip"},
            {"e", "Choose an instrument engine"},
            {"h", "Toggle smooth voice leading"},
            {"z", "Hear current shape again"},
            {"a", "Add a slot"},
            {"r", "Replace selected slot"},
            {"x", "Remove selected slot"},
            {"d", "Duplicate selected slot"},
            {"Shift ↑ ↓", "Move a slot"},
            {"c", "Clear working draft"},
            {"F3", "Record a chord take from the controller"},
            {"F9", "Toggle white key pads on the controller"},
            {"H", "Switch held pads / timed previews"},
            {"g", "Recognize played MIDI chords"},
            {"Y", "Pick up chord at tracker cursor"},
            {"Z", "Read several chord stacks from the tracker"},
            {"K", "Find matching keys and scales"},
            {"*", "Pin or unpin a favorite shape"},
            {"P", "Browse favorite shapes"},
            {"j", "Enter a quality ID"},
            {"k", "Enter custom semitone intervals"}};
  }
  Hints hints(Context&) override {
    if (reading_) return reader_.hints();
    if (taking_) return take_.hints();
    if (padPage_) return pads_.hints();
    if (browser_ == Browser::Finder) return finder_.hints();
    if (browser_ == Browser::Chart) return chart_.hints();
    if (browser_ == Browser::Parts) return parts_.hints();
    if (browser_ == Browser::Next) return next_.hints();
    if (browser_ == Browser::Leading) return voicePanel_.hints();
    if (browser_ == Browser::Play) return playPanel_.hints();
    if (browser_ == Browser::Builder) return builder_.hints();
    if (browser_ == Browser::Ideas)
      return {{"↑↓", "Select"}, {"Spc", "Hear"}, {"o", "Loop"},   {"⏎", "Recall"}, {"b", "Backing"},
              {"n", "Save"},    {"r", "Rename"}, {"x", "Delete"}, {"Esc", "Close"}};
    if (browser_ == Browser::Keys) return {{"↑↓", "Select"}, {"⏎", "Apply key"}, {"Esc", "Cancel"}};
    if (browser_ == Browser::Shapes)
      return {{"←→", "Family"}, {"↑↓", "Audition"}, {"⏎", "Choose"}, {"*", "Pin"}, {"b", "Backing"}, {"Esc", "Cancel"}};
    return {{"1–7", "Hear"},
            {"⏎", draft_ ? "Replace" : "Add"},
            {"w", "Next"},
            {"t", "Extend"},
            {"/", "Find"},
            {"f", "Explore"},
            {"u", "Build"},
            {"y", "Pads"},
            {"G", "Play styles"},
            {"v", "Voice leading"},
            {"Spc", "Draft"},
            {"Tab", "Slots"},
            {"b", "Backing"},
            {"i", "Write"},
            {"!", "First loop"},
            {"N", "New grid"},
            {"Q", "Parts"},
            {":", "Chord sheet"},
            {"n V", "Save / compare drafts"},
            {"J", "Type chord symbol"},
            {"Y", "Pick up tracker chord"},
            {"Z", "Read tracker range"},
            {"e", "Choose instrument"},
            {"o c", "Loop / clear draft"},
            {"↑↓ ←→", "Select / change"},
            {"[ ]", "Strip"},
            {"h z", "Smooth / hear again"},
            {"a r", "Add / replace slot"},
            {"x d", "Remove / duplicate"},
            {"Shift ↑ ↓", "Move slot"},
            {"j k", "Quality ID / intervals"},
            {"X", "Replace range"},
            {"F3", "Record chord take"},
            {"F9", "White key pads"},
            {"H", "Held / timed pads"},
            {"g K", "Listen / find keys"},
            {"* P", "Pin / favorites"},
            {"?", "Guide"}};
  }
  // Every way to work on the draft, in one row. A click leaves the open tool
  // as Escape would and opens the other.
  struct Tool {
    const char* name;
    Event key;
    const char* shown;
  };
  static const std::vector<Tool>& tools() {
    static const std::vector<Tool> all = {
        {"Draft", Event::Escape, ""},
        {"Next", Event::Character('w'), "w"},
        {"Find", Event::Character('/'), "/"},
        {"Shapes", Event::Character('f'), "f"},
        {"Build", Event::Character('u'), "u"},
        {"Sheet", Event::Character(':'), ":"},
        {"Pads", Event::Character('y'), "y"},
        {"Play", Event::Character('G'), "G"},
        {"Voices", Event::Character('v'), "v"},
        {"Parts", Event::Character('Q'), "Q"},
        {"From tracker", Event::Character('Z'), "Z"},
        {"Take", Event::F3, "F3"},
        {"Saved", Event::Character('V'), "V"},
    };
    return all;
  }
  int openTool() const {
    if (taking_) return 11;
    if (padPage_) return 6;
    if (reading_) return 10;
    switch (browser_) {
      case Browser::Next: return 1;
      case Browser::Finder: return 2;
      case Browser::Shapes: return 3;
      case Browser::Builder: return 4;
      case Browser::Chart: return 5;
      case Browser::Play: return 7;
      case Browser::Leading: return 8;
      case Browser::Parts: return 9;
      case Browser::Ideas: return 12;
      default: return 0;
    }
  }
  void useTool(Context& c, int tool) {
    auto send = [&](const Event& e) {
      if (!beforeGlobal(c, e)) onEvent(c, e);
    };
    for (int i = 0; i < 6 && (openTool() || browser_ != Browser::None); ++i) send(Event::Escape);
    if (openTool()) {
      c.flash = "Finish this first, or cancel it with Esc";
      return;
    }
    if (tool) send(tools()[static_cast<std::size_t>(tool)].key);
  }
  Element toolRow(Context& c) {
    Elements row;
    const int current = openTool();
    for (int i = 0; i < static_cast<int>(tools().size()); ++i) {
      const auto& tool = tools()[static_cast<std::size_t>(i)];
      const bool on = i == current;
      auto label = hbox({text(" " + std::string(tool.name)) | color(on ? palette::bg : palette::text),
                         text(c.width >= 112 && *tool.shown ? " " + std::string(tool.shown) + " " : " ") |
                             color(on ? palette::bg : palette::dim)});
      if (on) label = label | bold | bgcolor(palette::lilac);
      row.push_back(c.action(std::move(label), [this, i](Context& ctx) { useTool(ctx, i); }));
    }
    row.push_back(filler());
    return hbox(std::move(row)) | bgcolor(palette::surface);
  }

  Element render(Context& c) override {
    sync(c);
    if (c.height < 28 || c.width < 90) return page(c);
    c.height -= 1;
    auto body = page(c);
    c.height += 1;
    return vbox({toolRow(c), body | flex});
  }
  Element page(Context& c) {
    if (reading_) return reader_.render(c);
    if (taking_) return take_.render(c);
    if (padPage_) return pads_.render(c);
    if (browser_ == Browser::Chart) return chart_.render(c);
    if (browser_ == Browser::Parts) return parts_.render(c);
    if (browser_ == Browser::Next) return next_.render(c);
    if (browser_ == Browser::Leading) return voicePanel_.render(c);
    if (browser_ == Browser::Play) {
      const auto& tr = c.module.transport();
      const bool active = tr.playing.load() && tr.preview.load();
      const bool loop = active && tr.mode.load() != LoopMode::Once;
      int position = active && !comparingPlay_ && !draftPlaying_ ? tr.global.load() - previewStart_ : -1;
      return playPanel_.render(c, choice_, currentVoice(c, choice_), draft_ ? slot_ : -1, position, loop,
                               backingBadge(c));
    }
    if (browser_ != Browser::None) return renderBrowser(c);
    const auto& h = c.session.song().harmony;
    const auto& ch = choice_;
    const auto& sc = scaleFor(h.scale);
    const auto& slots = voices(h);
    const auto& play = c.module.transport();
    std::span<const int> prev;
    if (h.smooth && !slots.empty() && (!draft_ || slot_ > 0))
      prev = slots[draft_ ? slot_ - 1 : static_cast<int>(slots.size()) - 1].pitches;
    const auto voice = voiceChord(h, ch, prev);
    const int cw = std::max(5, c.width / 7);
    Elements cards;
    for (int i = 1; i <= 7; ++i) {
      auto temp = ch;
      temp.degree = i;
      const auto chord = voiceChord(h, temp, prev);
      bool pressed = false;
      if (live())
        for (int key = 0; key < 128; ++key)
          if (held_[key] && padDegree(key) == i) pressed = true;
      const bool on = pressed || i == ch.degree;
      auto title = text(std::to_string(i) + "  " + chord.degree) | bold | color(on ? palette::bg : palette::dim);
      auto name = text(fit(chord.name, cw - 2)) | bold | color(on ? palette::bg : palette::lilac);
      auto button = vbox({hbox({filler(), title, filler()}), hbox({filler(), name, filler()})}) |
                    size(WIDTH, EQUAL, cw - 1) |
                    bgcolor(pressed ? palette::green
                            : on    ? palette::lilac
                                    : palette::raised);
      cards.push_back(c.button(button, Event::Character(static_cast<char>('0' + i))));
      cards.push_back(text(" "));
    }
    auto values = std::vector<std::string>{pitchClass(h.key),
                                           std::string(sc.label),
                                           ch.quality,
                                           ch.inversion ? std::to_string(ch.inversion)
                                           : h.smooth   ? "auto"
                                                        : "root",
                                           ch.voicing,
                                           ch.bass < 0 ? "auto" : pitchClass(ch.bass),
                                           std::to_string(h.octave),
                                           std::to_string(ch.rows) + " rows",
                                           std::to_string(ch.velocity),
                                           decimal(ch.gate * 100) + "%",
                                           decimal(ch.strum * 100) + "%",
                                           h.smooth ? "on" : "off",
                                           std::to_string(ch.accidental),
                                           std::to_string(ch.octave)};
    const int setupWidth = c.width < 90 ? 29 : 34;
    const int visible = std::max(1, c.height - 10);
    const int start = std::clamp(field_ - visible / 2, 0, std::max(0, kFields - visible));
    Elements settings;
    for (int i = start; i < std::min(start + visible, kFields); ++i) {
      auto row = paramRow(options[i], fit(values[i], setupWidth - 15), i == field_, 11);
      settings.push_back(c.value(
          row,
          [this, i](Context&) {
            draft_ = false;
            field_ = i;
          },
          Event::ArrowRight));
    }
    settings.push_back(filler());
    auto left = pane("Shape · ↑↓  ←→", vbox(settings), !draft_) | size(WIDTH, EQUAL, setupWidth);
    Elements list;
    const int total = static_cast<int>(slots.size());
    const bool running = draftPlaying_ && play.preview.load() && play.playing.load();
    int focus = slot_;
    if (running) {
      int position = play.global.load() - previewStart_;
      for (int i = 0; i < total; ++i) {
        position -= h.draft[i].rows;
        if (position < 0) {
          focus = i;
          break;
        }
      }
    }
    const int top = std::clamp(focus - visible / 2, 0, std::max(0, total - visible));
    int at = 0;
    if (!total) {
      list.push_back(filler());
      list.push_back(text("  1–7   Hear a chord") | bold | color(palette::lilac));
      list.push_back(c.button(text("  /     Find by sound or notes") | color(palette::value), Event::Character('/')));
      list.push_back(c.button(text("  w     Suggest the next chord") | color(palette::accent), Event::Character('w')));
      list.push_back(c.button(text("  :     Type a chord sheet") | color(palette::value), Event::Character(':')));
      list.push_back(c.button(text("  y     Map controller pads") | color(palette::lilac), Event::Character('y')));
      list.push_back(text("  t     Try richer versions") | color(palette::text));
      list.push_back(c.button(text("  u     Build a chord by ear") | color(palette::accent), Event::Character('u')));
      list.push_back(c.button(text("  G     Play styles and rhythm") | color(palette::value), Event::Character('G')));
      list.push_back(text("  Enter Keep it in this draft") | color(palette::text));
      list.push_back(text("  Space Hear the whole draft") | color(palette::text));
      list.push_back(text("  J     Type a chord symbol") | color(palette::text));
      list.push_back(c.button(text("  F3    Record a chord take") | color(palette::accent), Event::F3));
      list.push_back(c.button(text("  Z     Read from the tracker") | color(palette::value), Event::Character('Z')));
      list.push_back(text("  g     Recognize a MIDI chord") | color(palette::text));
      list.push_back(text("  n V   Save and compare drafts") | color(palette::text));
      if (c.session.track(c.track).engine == EngineType::None) {
        const auto& out = c.session.song().midiOut;
        if (out.tracks[c.track].channel)
          list.push_back(text(out.audition ? "  External MIDI · Ctrl+O routes" : "  Ctrl+O a  Hear via MIDI") |
                         color(palette::lilac));
        else
          list.push_back(text("  First play sets up Plaits here") | color(palette::dim));
      }
    }
    for (int i = 0; i < total; ++i) {
      const auto& v = slots[i];
      const auto& slot = h.draft[i];
      const bool current =
          running && play.global.load() - previewStart_ >= at && play.global.load() - previewStart_ < at + slot.rows;
      at += slot.rows;
      if (i < top || i >= top + visible) continue;
      Elements parts = {
          text(std::string(current      ? "▶"
                           : i == slot_ ? "›"
                                        : " ") +
               padded(i + 1) + " ") |
              color(current ? palette::green : palette::accent),
          text(fit(v.name, 15)) | bold | color(i == slot_ ? palette::accent : palette::lilac) | size(WIDTH, EQUAL, 16),
          text(v.degree) | color(palette::dim) | size(WIDTH, EQUAL, 6),
          text(padded(slot.rows) + " r ") | color(palette::value)};
      if (slot.play.mode != "stack")
        parts.push_back(text(fit(std::string(playLabel(slot.play.mode)), c.width - setupWidth - 35)) |
                        color(palette::value));
      else if (c.width >= 96)
        parts.push_back(text(fit(tones(v), c.width - setupWidth - 37)) | color(palette::dim));
      parts.push_back(filler());
      list.push_back(c.item(
          hbox(parts) | bgcolor(i == slot_ ? palette::raised : palette::bg),
          [this, i](Context& ctx) { selectSlot(ctx, i); }, [this](Context& ctx) { selectSlot(ctx, slot_); },
          Event::Character('z')));
    }
    list.push_back(filler());
    if (total && total < visible) {
      const auto space = c.width - setupWidth - 2;
      const bool first = canStartParts(c.session.song());
      Elements actions;
      if (space >= 42) actions.push_back(c.button(badge("Spc Hear", palette::green, false), Event::Character(' ')));
      if (space >= 50) actions.push_back(c.button(badge("w Next", palette::lilac, false), Event::Character('w')));
      actions.push_back(filler());
      if (space >= 64 || !first)
        actions.push_back(c.button(badge("i Here", palette::value, false), Event::Character('i')));
      actions.push_back(c.button(badge("Q Parts", palette::lilac, false), Event::Character('Q')));
      actions.push_back(
          c.button(badge(first ? "! First loop" : "N New", palette::accent), Event::Character(first ? '!' : 'N')));
      list.push_back(hbox(actions));
    }
    auto right = pane("Draft · " + std::to_string(total) + (total == 1 ? " slot · " : " slots · ") +
                          std::to_string(chordRows(h)) + " rows",
                      vbox(list), draft_) |
                 flex;
    Elements info = {badge(voice.name, palette::lilac), text("  " + voice.feel + "  ") | color(palette::accent),
                     text(tones(voice)) | color(palette::value), filler()};
    const int full = static_cast<int>(voice.pitches.size());
    auto warning = polyphony(c.session, c.track).warning(live() ? full : playPolyphony(ch, full));
    if (ch.play.mode != "stack")
      info.push_back(
          c.button(badge("G " + std::string(playLabel(ch.play.mode)), palette::value, false), Event::Character('G')));
    if (!warning.empty())
      info.push_back(c.button(text(" " + warning + " ") | color(palette::record), Event::F4));
    else if (c.width >= 106)
      info.push_back(text(" " + std::string(sc.feel) + " ") | color(palette::dim));
    Elements footer = {
        badge(pitchClass(h.key) + " " + std::string(sc.label), palette::value, false),
        text("  " + std::to_string(c.track + 1) + " " + fit(trackLabel(c, c.track), 10) + " ") | color(palette::text),
        c.button(badge(learn_  ? "● Listen"
                       : midi_ ? (live() ? "● Held pads" : "● Timed pads")
                               : "F9 MIDI",
                       midi_ ? palette::record : palette::dim, midi_),
                 Event::F9),
        c.button(text("  " + (learn_ ? fit(feedback_, 22) : std::string("g Listen  "))) | color(palette::accent),
                 Event::Character('g')),
        filler(),
        backingBadge(c),
        c.button(text(" V Drafts " + std::to_string(h.ideas.size()) + " ") | color(palette::lilac),
                 Event::Character('V')),
        text(" › " + fit(pattern(c).id, 6) + " · " + padded(c.cursor.row, 3) + " ") | color(palette::accent)};
    return vbox({studioBar(c, "CHORDS"), hbox(cards), hbox(info) | bgcolor(palette::surface),
                 hbox({left, right}) | flex, hbox(footer)});
  }
};
}  // namespace
std::unique_ptr<Screen> makeChordsScreen() {
  return std::make_unique<Chords>();
}
}  // namespace ion::ui
