#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/polyphony.h"
#include "studio/tones.h"
#include "ui/app.h"
#include "ui/screens.h"

using namespace ion;

TEST_CASE("studio chord symbols: catalog spelling, alterations, shorthand and slash bass") {
  Harmony h;
  for (const auto& q : qualities()) {
    if (q.stack || q.id == "custom") continue;
    INFO(q.id);
    CHECK(chordFromSymbol(h, "C" + std::string(q.id)).quality == q.id);
    CHECK(chordFromSymbol(h, "C" + std::string(q.symbol)).quality == q.id);
  }
  CHECK(chordFromSymbol(h, "C-7").quality == "m7");
  CHECK(chordFromSymbol(h, "Cm(maj7)").quality == "mMaj7");
  CHECK(chordFromSymbol(h, "cM7").quality == "maj7");
  CHECK(chordFromSymbol(h, "CΔ9").quality == "maj9");
  CHECK(chordFromSymbol(h, "Cø").quality == "m7b5");
  CHECK(chordFromSymbol(h, "C°7").quality == "dim7");
  CHECK(chordFromSymbol(h, " C7 (b9, #11) ").quality == "7b9#11");
  CHECK(chordFromSymbol(h, "Cm6/9/G").quality == "m6/9");
  CHECK(chordFromSymbol(h, "Cm6/9/G").bass == 7);
  const auto rich = chordFromSymbol(h, "D♭maj9(♯11)/A♭");
  CHECK(rich.degree == 2);
  CHECK(rich.accidental == -1);
  CHECK(rich.bass == 8);
  CHECK(rich.quality == "maj9#11");
  CHECK(voiceChord(h, rich).name == "D♭maj9♯11/A♭");
  CHECK(chordFromSymbol(h, "F#").degree == 4);
  CHECK(chordFromSymbol(h, "Gb").degree == 5);
  for (const auto* invalid :
       {"", "Cmajj", "C/", "H", "C7(xx)", "C7(b9", "C)/E", "C()", "F#q7", "#9", "C7/B/Ab", "Cm7/Y"})
    CHECK_THROWS_AS(chordFromSymbol(h, invalid), std::invalid_argument);
}

TEST_CASE("studio chord symbols: every chromatic root fits all scales and keys") {
  Harmony h;
  for (const auto& scale : scales()) {
    h.scale = scale.id;
    for (int key = 0; key < 12; ++key) {
      h.key = key;
      for (int pc = 0; pc < 12; ++pc) {
        auto c = chordFromSymbol(h, pitchClass(pc) + "m9");
        auto v = voiceChord(h, c);
        if (v.pitches.front() % 12 != pc || c.quality != "m9" || c.degree < 1 || c.degree > 7)
          FAIL("wrong pitch mapping");
      }
    }
  }
}

TEST_CASE("studio chord ideas: canonical storage and validation include saved settings and slots") {
  Song song;
  auto& h = song.harmony;
  h.key = 9;
  h.scale = "dorian";
  h.smooth = true;
  h.octave = 2;
  h.draft.push_back(chordFromSymbol(h, "Am11"));
  h.ideas.push_back(saveIdea(h, "Texture"));
  h.draft.clear();
  h.key = 2;
  h.smooth = false;
  auto json = writeSong(song);
  auto restored = readSong(json);
  REQUIRE(restored == song);
  auto& re = restored.harmony;
  recallIdea(re, re.ideas.front());
  CHECK(re.scale == "dorian");
  CHECK(re.key == 9);
  CHECK(re.smooth);
  REQUIRE(re.draft.size() == 1);
  CHECK(re.draft.front().quality == "m11");
  CHECK(re.ideas.size() == 1);
  auto& list = json["harmony"]["ideas"];
  auto saved = list[0];
  list.push_back(saved);
  CHECK_THROWS_AS(readSong(json), std::invalid_argument);
  list.erase(1);
  list[0]["draft"] = nlohmann::json::array();
  CHECK_THROWS_AS(readSong(json), std::invalid_argument);
  list[0] = saved;
  list[0]["draft"][0]["quality"] = "invalid";
  CHECK_THROWS_AS(readSong(json), std::invalid_argument);
}

namespace {
struct DraftRig {
  Config config;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session s{
      *m,
      Paths::under(std::filesystem::temp_directory_path() / ("studio-ideas-" + std::to_string(std::random_device{}()))),
      config};
  DraftRig() { s.newProject("Pad"); }
  ~DraftRig() { std::filesystem::remove_all(s.paths().projectsDir.parent_path()); }
  std::string keys(const std::vector<std::string>& keys) {
    return ui::snapshot(s, *m, ui::ScreenId::Chords, 80, 24, false, false, 0, keys);
  }
};
}  // namespace

TEST_CASE("studio chord ideas: audition and recall without changing tracker notes") {
  DraftRig r;
  auto screen = r.keys({"J", "D",      "b",      "m", "a", "j", "9", "#", "1",      "1", "/", "A",
                        "b", "Return", "Return", "n", "G", "l", "o", "w", "Return", "c", "V", "Down"});
  CHECK(screen.find("SAVED DRAFTS") != std::string::npos);
  CHECK(screen.find("Glow") != std::string::npos);
  REQUIRE(r.s.song().harmony.ideas.size() == 1);
  CHECK(r.s.song().harmony.draft.empty());
  CHECK(r.s.song().harmony.ideas[0].draft.front().quality == "maj9#11");
  r.keys({"V", "Down", " ", "Escape"});
  CHECK(r.s.song().harmony.draft.empty());
  r.keys({"V", "Down", "Return"});
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(r.s.song().harmony.draft[0].bass == 8);
  CHECK(r.s.song().patterns[0].notes.empty());
  r.keys({"V", "Down", "x"});
  CHECK(r.s.song().harmony.ideas.empty());
  CHECK(!r.s.undo().empty());
  CHECK(r.s.song().harmony.ideas.size() == 1);
}

TEST_CASE("studio chord ideas: agent symbol input and saved draft actions round trip") {
  using json = nlohmann::json;
  DraftRig r;
  applyEdit(r.s, json::parse(R"({"ops":[{"op":"slot","action":"insert","chord":{"symbol":"Cmaj9","voicing":"drop2"}},
                                    {"op":"idea","action":"store","name":"Compare"}]})"));
  auto original = r.s.song().harmony.draft;
  REQUIRE(original.size() == 1);
  CHECK(original[0].quality == "maj9");
  CHECK(original[0].voicing == "drop2");
  auto canonical = writeSong(r.s.song()).at("harmony");
  CHECK_FALSE(canonical.at("draft").at(0).contains("symbol"));
  applyEdit(r.s, json::parse(R"({"ops":[{"op":"slot","index":0,"action":"update","chord":{"symbol":"Cmaj13#11"}}]})"));
  CHECK(r.s.song().harmony.draft[0].quality == "maj13#11");
  applyEdit(r.s, json::parse(R"({"ops":[{"op":"idea","action":"recall","name":"Compare"},
                                     {"op":"idea","action":"remove","name":"Compare"}]})"));
  CHECK(r.s.song().harmony.draft == original);
  CHECK(r.s.song().harmony.ideas.empty());
}

TEST_CASE("studio chords: the backing preview preserves the song and only replaces onsets on its strip") {
  DraftRig r;
  Song source;
  source.swing = .5;
  auto& p = source.patterns[0];
  p.rows = 3;
  p.notes = {{0, 0, 1}, {0, 1, 2}};
  p.lanes = {{"master.fader", {{0, -6}}}};
  source.lanes = {{"master.fader", {{1, -12}}}};
  source.order[0].repeat = 2;
  source.order[0].transpose = 7;
  source.order.push_back({"01", "", 1, 3, 60});
  auto& c = source.harmony.draft.emplace_back();
  c.quality = "maj9#11";
  c.strum = -.75;
  c.rows = 7;
  std::string error;
  REQUIRE(r.s.setSong(source, "preview", error));
  const auto saved = r.s.song();
  auto plan = r.s.timeline(saved);
  const auto demo = previewDraft(saved, 0, 0);
  const auto start = 3;
  const auto tail = plan->duration();
  plan->overlayDraft(demo, start, 0);
  CHECK(plan->count() == 10);
  CHECK(plan->rows[3].repeat == 1);
  CHECK(plan->rows[6].bpm == 60);
  CHECK(plan->rows[9].bpm == 60);
  CHECK(plan->frameAt(9) == tail);
  CHECK(plan->duration() == tail + 12000);
  CHECK(plan->lanes.size() == 1);
  CHECK(plan->local[plan->rows[6].pattern].size() == 1);
  CHECK(plan->local[plan->rows[9].pattern].empty());
  auto triggers = [](const auto& events, int track) {
    std::vector<Trigger> hits;
    for (const auto& e : events)
      if (e.track == track && e.velocity > 0) hits.push_back(e);
    return hits;
  };
  const auto other = triggers(plan->events, 1);
  REQUIRE(other.size() == 2);
  CHECK(other[0].frame == plan->frameAt(start));
  CHECK(other[0].note == 9);
  CHECK(other[1].frame == plan->frameAt(6));
  CHECK(other[1].note == 5);
  auto voice = triggers(plan->events, 0);
  REQUIRE(voice.size() == demo.patterns[0].notes.size());
  for (const auto& note : demo.patterns[0].notes) {
    auto it = std::find_if(voice.begin(), voice.end(), [&](const Trigger& e) { return e.note == note.note; });
    REQUIRE(it != voice.end());
    CHECK(it->frame == plan->frameAt(start + note.delay));
    CHECK(it->until == plan->frameAt(start + note.delay + note.gate));
  }
  CHECK_THROWS_AS(plan->overlayDraft(demo, -1, 0), std::invalid_argument);
  CHECK(r.s.song() == saved);
}

TEST_CASE("studio chords: loop preview starts at the cursor, and a queued stop cannot cut normal playback") {
  DraftRig r;
  Song song;
  song.patterns[0].rows = 9;
  song.harmony.draft.emplace_back().rows = 3;
  std::string error;
  REQUIRE(r.s.setSong(song, "preview", error));
  const auto temp = previewDraft(song, 0, 0);
  auto run = [&](int frames) {
    float scratch[512];
    while (frames > 0) {
      auto count = std::min(frames, 256);
      r.m->process(scratch, static_cast<std::size_t>(count));
      frames -= count;
    }
    r.s.tick();
  };
  const auto& transport = r.m->transport();
  r.s.previewSong(temp, {7, LoopMode::Song}, 0);
  run(18001);
  CHECK(transport.playing.load());
  CHECK(transport.preview.load());
  CHECK(transport.mode.load() == LoopMode::Range);
  CHECK(transport.loops.load() == 1);
  CHECK(transport.global.load() == 7);
  r.s.stopSongPreview();
  run(64);
  CHECK_FALSE(transport.playing.load());
  r.s.previewSong(temp, {1, LoopMode::Once}, 0);
  r.s.stopSongPreview();
  run(64);
  CHECK_FALSE(transport.playing.load());
  r.s.previewSong(temp, {1, LoopMode::Once}, 0);
  r.s.play();
  r.s.stopSongPreview();
  run(64);
  CHECK(transport.playing.load());
  CHECK_FALSE(transport.preview.load());
  CHECK(transport.global.load() == 0);
  CHECK(r.s.song() == song);
}

TEST_CASE("studio chords: pick up an existing stack with section transpose for further editing") {
  DraftRig r;
  Song song;
  song.order[0].transpose = 3;
  const std::vector<int> actual = {44, 56, 63, 67, 70};
  for (int n : actual) song.patterns.front().notes.push_back({0, 0, n - 3, 101});
  std::string error;
  REQUIRE(r.s.setSong(song, "stack", error));
  auto saved = r.s.song().patterns;
  const auto view = r.keys({"b", "Y", "Return"});
  CHECK(view.find("b +Song") != std::string::npos);
  const auto& h = r.s.song().harmony;
  REQUIRE(h.draft.size() == 1);
  CHECK(voiceDraft(h)[0].pitches == actual);
  CHECK(h.draft[0].velocity == 101);
  CHECK(r.s.song().patterns == saved);
}

TEST_CASE("studio chord builder: stacked pads cover all keys and modes, chromatic cells work independently") {
  Harmony h;
  for (const auto& sc : scales()) {
    h.scale = sc.id;
    for (int key = 0; key < 12; ++key) {
      h.key = key;
      for (int degree = 1; degree <= 7; ++degree) {
        Chord c;
        c.degree = degree;
        c.gate = .34;
        c.strum = .25;
        c.rows = 11;
        c.velocity = 101;
        const auto pads = tonePads(h, c);
        REQUIRE(pads.front() == 0);
        auto extended = c;
        for (std::size_t i = 3; i < pads.size(); ++i) extended = editTone(h, extended, ToneAction::Add, pads[i]);
        auto relative = c;
        relative.quality = "thirteenth";
        REQUIRE(voiceChord(h, extended).pitches == voiceChord(h, relative).pitches);
        REQUIRE(extended.gate == c.gate);
        REQUIRE(extended.velocity == c.velocity);
        REQUIRE(extended.rows == c.rows);
        REQUIRE(extended.strum == c.strum);
        for (int offset : pads) {
          REQUIRE(toneInScale(h, c, offset));
          REQUIRE(!toneName(h, c, offset).empty());
          REQUIRE(!toneFor(offset).label.empty());
        }
      }
    }
  }
  h = {};
  Chord c;
  auto moved = editTone(h, c, ToneAction::Move, 7, 8);
  CHECK(moved.quality == "aug");
  auto added = editTone(h, c, ToneAction::Add, 14);
  CHECK(added.quality == "add9");
  auto extra = editTone(h, c, ToneAction::Add, 36);
  CHECK(extra.quality == "custom");
  CHECK(extra.custom == std::vector<int>{0, 4, 7, 36});
  CHECK(voiceChord(h, extra).pitches.back() == 96);
  CHECK_FALSE(toneInScale(h, c, 18));
  CHECK_THROWS(editTone(h, c, ToneAction::Move, 7, 4));
  CHECK_THROWS(editTone(h, c, ToneAction::Move, 7, 37));
  CHECK_THROWS(editTone(h, c, ToneAction::Add, -1));
  CHECK_THROWS(editTone(h, c, ToneAction::Remove, 13));
  CHECK_THROWS(withTones(h, c, {}));
  CHECK_THROWS(withTones(h, c, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
}

TEST_CASE("studio chord builder: audition, comparison, cancel, palette and draft stay distinct") {
  DraftRig r;
  auto before = r.s.song();
  auto frame = r.keys({"u", "4", "5", "6", "ShiftRight", "7", "o"});
  CHECK(frame.find("Cmaj13♯11") != std::string::npos);
  CHECK(r.s.song() == before);
  r.keys({"u", "4", "5", "Escape", "Return"});
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(r.s.song().harmony.draft[0].quality == "triad");
  r.keys({"Tab", "u", "4", "5", "6", "ShiftRight", "7", "o", "Return", "Return"});
  auto h = r.s.song().harmony;
  REQUIRE(h.draft.size() == 1);
  CHECK(h.draft[0].quality == "maj13#11");
  CHECK(r.s.song().patterns == before.patterns);
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song().harmony.draft[0].quality == "triad");
  r.keys({"Tab", "u", "Home", "+", "s", "v", "i", "Backspace", "Return", "Return"});
  auto chord = r.s.song().harmony.draft[0];
  CHECK(chord.voicing == "open");
  CHECK(chord.bass == 0);
  CHECK(chord.inversion == 0);
  CHECK(chord.custom == std::vector<int>{0, 4, 7, 12});
  CHECK(readSong(writeSong(r.s.song())) == r.s.song());
}

TEST_CASE("studio chord builder: mouse edits and fit voices respect engine limits and undo") {
  DraftRig r;
  r.s.setEngine(0, EngineType::Plaits);
  auto limit = polyphony(r.s, 0);
  REQUIRE(limit.voices);
  CHECK(limit.maximum == 8);
  r.s.setParam(*limit.voices, 2);
  r.s.commitEdit();
  r.keys({"u", "click:15,11", "F4", "Return", "Return"});
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(r.s.song().harmony.draft[0].quality == "add9");
  CHECK(polyphony(r.s, 0).current == 4);
  CHECK_FALSE(fitVoices(r.s, 0, 12));
  CHECK_FALSE(fitVoices(r.s, 0, 2));
  CHECK_FALSE(r.s.undo().empty());
  CHECK(r.s.song().harmony.draft.empty());
  CHECK_FALSE(r.s.undo().empty());
  CHECK(polyphony(r.s, 0).current == 2);
  r.s.setEngine(0, EngineType::Fm);
  const auto fm = polyphony(r.s, 0);
  REQUIRE(fm.mono);
  r.s.setParam(*fm.mono, 1);
  CHECK(polyphony(r.s, 0).current == 1);
  REQUIRE(fitVoices(r.s, 0, 12));
  CHECK(polyphony(r.s, 0).current == 12);
  CHECK_FALSE(fitVoices(r.s, 0, 8));
  CHECK(polyphony(r.s, 0).current == 12);
  r.s.setEngine(0, EngineType::Acid);
  CHECK_FALSE(fitVoices(r.s, 0, 4));
  CHECK(polyphony(r.s, 0).current == 1);
}

TEST_CASE("studio chord builder: agent edits match the terminal, inspect reports excess voices") {
  DraftRig a, b;
  using json = nlohmann::json;
  a.keys({"u", "4", "5", "6", "ShiftRight", "7", "Return", "Return"});
  b.s.setEngine(0, EngineType::Plaits);
  applyEdit(b.s, json::parse(R"({"ops":[{"op":"slot","action":"insert","chord":{"symbol":"Cmaj9"}},
    {"op":"tone","action":"add","index":0,"offset":17},
    {"op":"tone","action":"move","index":0,"offset":17,"to":18},
    {"op":"tone","action":"add","index":0,"offset":21}]})"));
  auto original = b.s.song();
  CHECK(original.harmony == a.s.song().harmony);
  auto info = describeSession(b.s);
  CHECK(info["draft"][0]["intervals"] == chordIntervals(original.harmony, original.harmony.draft.front()));
  CHECK(info["draft"][0]["row"] == 0);
  CHECK(info["tracks"][0]["peak_keys"] == 0);
  CHECK_FALSE(info["tracks"][0].contains("peak_row"));
  CHECK_THROWS(applyEdit(b.s, json::parse(R"({"ops":[{"op":"tone","action":"remove","index":0,"offset":36}]})")));
  CHECK(b.s.song() == original);
  applyEdit(b.s,
            json::parse(R"({"params":{"track1.plaits.poly":4},"write_draft":{"pattern":"01","track":1,"row":6}})"));
  info = describeSession(b.s);
  CHECK(info["tracks"][0]["voices"] == 4);
  CHECK(info["tracks"][0]["max_voices"] == 8);
  CHECK(info["tracks"][0]["peak_keys"] == 7);
  CHECK(info["tracks"][0]["peak_row"] == 6);
  CHECK(info["warnings"].dump().find("7 keys") != std::string::npos);
  CHECK(fitVoices(b.s, 0, 7));
  CHECK(describeSession(b.s)["warnings"].dump().find("7 keys") == std::string::npos);
  CHECK(harmonyCatalog()["tones"].size() == 37);
}

TEST_CASE("studio chord symbols: combine extensions, alterations and omissions outside the catalog") {
  Harmony h;
  auto notes = [&](const std::string& name) { return chordIntervals(h, chordFromSymbol(h, name)); };
  auto layered = chordFromSymbol(h, "D♭maj9(♯11, 13, no5)/A♭");
  CHECK(layered.bass == 8);
  CHECK(layered.quality == "custom");
  CHECK(layered.custom == std::vector<int>{0, 4, 11, 14, 18, 21});
  CHECK(notes("Cm7(add9,add11,add13,omit5)") == std::vector<int>{0, 3, 10, 14, 17, 21});
  CHECK(notes("C7(b9,#9,#11,b13,no5)") == std::vector<int>{0, 4, 10, 13, 15, 18, 20});
  CHECK(notes("C7b9#9#11b13no5") == notes("C7alt"));
  CHECK(notes("C9(b9,no3)") == std::vector<int>{0, 7, 10, 13});
  CHECK(notes("C9(addb9,no3)") == std::vector<int>{0, 7, 10, 13, 14});
  CHECK(notes("Cm7(no3,no5)") == std::vector<int>{0, 10});
  CHECK(notes("C(add8,add15,add22)") == std::vector<int>{0, 4, 7, 12, 24, 36});
  CHECK(notes("C7(13,b9,#11)") == std::vector<int>{0, 4, 7, 10, 13, 18, 21});
  CHECK(notes("Cmaj7#11(no5)") == std::vector<int>{0, 4, 11, 18});
  CHECK(notes("Cm(maj7)(no5)") == std::vector<int>{0, 3, 11});
  CHECK(notes("C7(no1,no5,add9)") == std::vector<int>{4, 10, 14});
  CHECK(notes("C7omit3") == std::vector<int>{0, 7, 10});
  for (const auto* bad : {"C7(#)", "C7(add999)", "C(b1)", "C(add#22)", "C7(9,,11)", "C7(b9,)", "C7(,b9)", "C7(omit12)",
                          "C7(omit)", "C7(b9,b9)", "Cmaj7foo(no5)", "C7/9", "C7((b9))", "C(no1,no3,no5)"}) {
    CAPTURE(bad);
    CHECK_THROWS_AS(chordFromSymbol(h, bad), std::invalid_argument);
  }
  auto song = writeSong(Song{});
  song["harmony"]["draft"] = {{{"symbol", "Dbmaj9(#11,13,no5)/Ab"}}};
  CHECK(readSong(song).harmony.draft.front() == layered);
}

TEST_CASE("studio chord symbols: readable custom names preserve their actual interval sets") {
  Harmony h;
  auto example = chordFromSymbol(h, "D♭maj9(♯11,13,no5)/A♭");
  CHECK(voiceChord(h, example).name == "D♭maj13♯11(no5)/A♭");
  CHECK(customSymbol(std::vector<int>{12}) == "[12]");
  CHECK(customSymbol(std::vector<int>{0, 4, 11, 14, 18, 21}) == "maj13♯11(no5)");
  for (const auto& q : qualities()) {
    if (q.stack || q.id == "custom") continue;
    for (int semitone = 0; semitone <= 36; ++semitone) {
      auto tones = q.intervals;
      auto it = std::lower_bound(tones.begin(), tones.end(), semitone);
      if (it != tones.end() && *it == semitone)
        tones.erase(it);
      else
        tones.insert(it, semitone);
      const auto suffix = customSymbol(tones);
      if (suffix.starts_with('[')) continue;
      CAPTURE(q.id);
      CAPTURE(semitone);
      CAPTURE(suffix);
      const auto named = chordFromSymbol(h, "C" + suffix);
      REQUIRE(chordIntervals(h, named) == tones);
    }
  }
}
