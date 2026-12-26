#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "project/session.h"
#include "studio/agent.h"
#include "studio/chord_read.h"
#include "studio/chord_read_json.h"
#include "ui/app.h"
#include "ui/chord_read_panel.h"

using namespace ion;
using json = nlohmann::json;
namespace {
Song isolatedStack() {
  Song s;
  s.order[0].transpose = 2;
  s.patterns[0].rows = 12;
  auto c = chordFromSymbol(s.harmony, "Dbmaj9(#11)/Ab");
  c.rows = 4;
  c.velocity = 79;
  c.gate = .92;
  c.strum = -.48;
  s.harmony.draft.push_back(c);
  writeDraft(s, 0, 2, 3, false, s.order[0].transpose);
  s.harmony.draft.clear();
  normalizeSong(s);
  return s;
}

void checkNotes(const Pattern& a, const Pattern& b) {
  REQUIRE(a.notes.size() == b.notes.size());
  for (std::size_t i = 0; i < a.notes.size(); ++i) {
    const auto& x = a.notes[i];
    const auto& y = b.notes[i];
    CHECK(x.note == y.note);
    CHECK(x.row == y.row);
    CHECK(x.velocity == y.velocity);
    CHECK(x.track == y.track);
    CHECK(x.delay == doctest::Approx(y.delay).epsilon(1e-9));
    CHECK(x.gate == doctest::Approx(y.gate).epsilon(1e-9));
  }
}
}  // namespace

TEST_CASE("studio chord read: a transposed down-strum can be lifted, edited and returned without changing any notes") {
  Song source = isolatedStack();
  auto options = chordSource(source, {{"order", 0}, {"track", 3}});
  auto reading = readChords(source, options);
  REQUIRE(reading.stacks.size() == 1);
  CHECK(reading.first == 3);
  CHECK(reading.end == 7);
  CHECK(reading.exact());
  auto& c = reading.stacks.front().slot;
  CHECK(c.strum == doctest::Approx(-.48));
  CHECK(c.gate == doctest::Approx(.92));
  CHECK(c.velocity == 79);
  CHECK(c.rows == 4);
  CHECK(c.quality == "maj9#11");
  CHECK(c.bass == 8);
  CHECK(reading.stacks.front().name == "D♭maj9♯11/A♭");
  auto next = source;
  keepReading(next.harmony, reading, ChordDestination::Append);
  CHECK(next.patterns == source.patterns);
  writeDraft(next, 0, 2, reading.first, true, options.transpose);
  normalizeSong(next);
  checkNotes(next.patterns[0], source.patterns[0]);
  options.trim = false;
  auto whole = readChords(source, options);
  CHECK(whole.end == 12);
  CHECK_FALSE(whole.exact());  // strummed voices shorten by different relative fractions
  options.end = 7;
  auto exact = readChords(source, options);
  CHECK(exact.exact());
}

TEST_CASE("studio chord read: isolated extended shapes preserve sounding register and gate in every scale") {
  int checked = 0;
  for (const auto& scale : scales())
    for (const auto& q : qualities()) {
      if (q.id == "custom") continue;
      Song s;
      s.harmony.scale = scale.id;
      s.harmony.smooth = checked % 2;
      Chord chord;
      chord.quality = q.id;
      chord.strum = checked % 3 == 0 ? .67 : checked % 3 == 1 ? -.45 : 0;
      chord.degree = 1 + checked % 7;
      chord.inversion = checked % 4;
      chord.rows = 3;
      chord.gate = .95;
      chord.velocity = 1 + checked % 127;
      s.harmony.draft.push_back(chord);
      const auto pitches = voiceDraft(s.harmony).front().pitches;
      if (pitches.back() - pitches.front() > 36 || pitches.size() > 12) continue;
      writeDraft(s, 0, 0, 12, false);
      normalizeSong(s);
      const auto original = s.patterns[0];
      s.harmony.draft.clear();
      ChordSource options{"01"};
      options.minimum = 1;
      CAPTURE(scale.id);
      CAPTURE(q.id);
      auto reading = readChords(s, options);
      REQUIRE(reading.exact());
      CHECK(reading.stacks.front().voice.pitches == pitches);
      keepReading(s.harmony, reading, ChordDestination::Replace);
      writeDraft(s, 0, 0, 12, true);
      normalizeSong(s);
      checkNotes(original, s.patterns[0]);
      ++checked;
    }
  CHECK(checked > 1200);
}

TEST_CASE("studio chord read: grouping reports approximation, keeps original cells and requires an explicit edit") {
  auto s = isolatedStack();
  auto& notes = s.patterns.front().notes;
  notes.front().velocity = 41;
  notes.front().chance = 75;
  notes.front().ratchet = 3;
  notes.back().row += 1;
  notes.back().gate = 2;
  notes.push_back({1, 2, 60, 80, 3});
  notes.push_back({8, 2, -1});
  normalizeSong(s);
  const auto original = s;
  json fields = {{"pattern", "01"}, {"track", 3}, {"window", 2}, {"from", 2}};
  auto report = chordReadReport(s, fields);
  CHECK(report["exact"] == false);
  CHECK(report["cuts"] == 1);
  CHECK(report["held_before"] == 1);
  REQUIRE(report["stacks"].size() == 1);
  CHECK(report["stacks"][0]["differences"].size() >= 5);
  CHECK(report["stacks"][0]["chord"]["velocity"] == 79);
  fields["action"] = "replace";
  CHECK_THROWS_AS(chordReadEdit(s, fields), std::invalid_argument);
  CHECK(s == original);
  fields["allow_changes"] = true;
  chordReadEdit(s, fields);
  CHECK(s.harmony.draft.size() == 1);
  CHECK(s.patterns == original.patterns);
}

TEST_CASE("studio chord read: hidden attacks and wide voicings are never silently dropped") {
  Song s;
  auto& notes = s.patterns[0].notes;
  notes = {{0, 0, 48}, {0, 0, 60}, {0, 0, 91}, {0, 0, 100}, {2, 0, 60}};
  normalizeSong(s);
  ChordSource options{"01"};
  CHECK_THROWS(readChords(s, options));
  options.fold = true;
  auto folded = readChords(s, options);
  CHECK(folded.ignored == 1);
  CHECK_FALSE(folded.exact());
  REQUIRE(folded.stacks.size() == 1);
  CHECK(folded.stacks.front().pitches.size() == 4);
  CHECK(folded.stacks.front().voice.pitches == std::vector<int>{48, 76, 79});
  options.transpose = 48;
  CHECK_THROWS(readChords(s, options));
  options.transpose = 0;
  options.from = 1;
  CHECK_THROWS(readChords(s, options));
  options.minimum = 1;
  CHECK(readChords(s, options).stacks.size() == 1);
}

TEST_CASE("studio chord read: bounds and idea storage fail atomically") {
  auto s = isolatedStack();
  auto h = s.harmony;
  json fields = {{"order", 0}, {"track", 3}};
  auto options = chordSource(s, fields);
  auto reading = readChords(s, options);
  CHECK_THROWS(reading.slots(1));
  CHECK_THROWS(reading.slots(-1));
  CHECK_THROWS(reading.slots(0, 0));
  CHECK_THROWS(reading.slots(0, 134));
  keepReading(h, reading, ChordDestination::Idea, 0, -1, "Original");
  CHECK(h.draft.empty());
  REQUIRE(h.ideas.size() == 1);
  CHECK(h.ideas.front().draft == reading.slots());
  auto saved = h;
  CHECK_THROWS(keepReading(h, reading, ChordDestination::Idea, 0, -1, "Original"));
  CHECK(h == saved);
  h.draft.resize(kMaxDraftSlots);
  auto full = h;
  CHECK_THROWS(keepReading(h, reading, ChordDestination::Append));
  CHECK(h == full);
  for (auto f : {json{{"order", 1}}, json{{"track", 0}}, json{{"pattern", "01"}}, json{{"window", 0}},
                 json{{"minimum", 13}}, json{{"from", 512}}, json{{"end", -4}}, json{{"order", 1.25}},
                 json{{"minimum", 0x100000001ULL}}, json{{"full", 2}}}) {
    auto args = fields;
    args.update(f);
    CHECK_THROWS(chordSource(s, args));
  }
}

TEST_CASE("studio chord read: select a contiguous subset of an existing strip, including a repeated attack") {
  Song s;
  s.patterns[0].rows = 32;
  for (int row : {2, 6, 11, 22}) s.patterns[0].notes.push_back({row, 0, 60, 90, 1});
  normalizeSong(s);
  ChordSource options{"01"};
  options.minimum = 1;
  auto reading = readChords(s, options);
  REQUIRE(reading.stacks.size() == 4);
  auto selected = reading.slots(1, 2);
  REQUIRE(selected.size() == 2);
  CHECK(selected[0].rows == 5);
  CHECK(selected[1].rows == 11);
  CHECK(reading.exact());
  keepReading(s.harmony, reading, ChordDestination::Append, 1, 2);
  CHECK(s.harmony.draft == selected);
  s.patterns.front().rows = 512;
  s.patterns.front().notes.clear();
  for (int i = 0; i <= 128; ++i) s.patterns.front().notes.push_back({i, 0, 60, 81, .5});
  normalizeSong(s);
  CHECK_THROWS(readChords(s, options));
  options.end = 128;
  CHECK(readChords(s, options).stacks.size() == 128);
}

namespace {
struct ReaderRig {
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("ion-reading-" + std::to_string(std::random_device{}()));
  Session s{*m, Paths::under(path), cfg};
  ReaderRig() {
    s.newProject("Reading");
    set(isolatedStack());
  }
  void set(Song song) {
    std::string error;
    REQUIRE(s.setSong(std::move(song), "Source", error));
    s.commitEdit();
  }
  ~ReaderRig() { std::filesystem::remove_all(path); }
  auto view(const std::vector<std::string>& keys, int track = 2, int width = 80, int height = 24) {
    return ui::snapshot(s, *m, ui::ScreenId::Chords, width, height, false, false, track, keys);
  }
  void poll() {
    float scratch[2 * kBlockSize]{};
    m->process(scratch, kBlockSize);
    s.tick();
  }
};
}  // namespace

TEST_CASE("studio chord read: terminal user can keep an idea, append or replace as a single undoable change") {
  ReaderRig r;
  auto source = r.s.song();
  auto shot = r.view({"Z"});
  CHECK(shot.find("READ CHORDS") != std::string::npos);
  CHECK(shot.find("Matches this note stack") != std::string::npos);
  CHECK(shot.find("1 selected") != std::string::npos);
  CHECK(r.view({"Z", "-", "f", "t", "Tab", "Escape"}).find("READ CHORDS") == std::string::npos);
  CHECK(r.s.song() == source);
  r.view({"Z", "n", "P", "i", "n", "Return", "Escape"});
  REQUIRE(r.s.song().harmony.ideas.size() == 1);
  CHECK(r.s.song().harmony.ideas.front().name == "Pin");
  CHECK(r.s.song().harmony.draft.empty());
  CHECK(r.s.song().patterns == source.patterns);
  const auto named = r.s.song();
  r.view({"Z", "Return"});
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(r.s.song().harmony.draft == r.s.song().harmony.ideas.front().draft);
  const auto one = r.s.song();
  r.s.undo();
  CHECK(r.s.song() == named);
  r.s.redo();
  CHECK(r.s.song() == one);
  r.view({"Z", "Return"});
  CHECK(r.s.song().harmony.draft.size() == 2);
  CHECK(r.view({"Z", "Tab", "Return"}).find("Enter confirms") != std::string::npos);
  CHECK(r.s.song().harmony.draft.size() == 2);
  r.view({"Z", "Tab", "Return", "Return"});
  CHECK(r.s.song() == one);
}

TEST_CASE("studio chord read: empty, approximate and marked ranges have separate user paths") {
  ReaderRig r;
  CHECK(r.view({"Z"}, 1).find("No matching stacks") != std::string::npos);
  auto s = r.s.song();
  s.patterns[0].notes[0].velocity = 44;
  s.patterns[0].notes.push_back({9, 2, 65});
  r.set(s);
  auto warn = r.view({"Z", "Return"});
  CHECK(warn.find("Enter confirms") != std::string::npos);
  CHECK(warn.find("highest velocity") != std::string::npos);
  CHECK(r.s.song().harmony.draft.empty());
  r.view({"Z", "-", "Down", "z", "Return"});
  REQUIRE(r.s.song().harmony.draft.size() == 1);
  CHECK(voiceDraft(r.s.song().harmony).front().pitches == std::vector<int>{67});
  CHECK(r.s.song().patterns == s.patterns);
}

TEST_CASE("studio chord read: source A/B and stale document guard") {
  ReaderRig r;
  // An empty sampler exercises transport without producing sound.
  r.s.setEngine(2, EngineType::Sampler);
  const auto original = r.s.song();
  ui::Context c(r.s, *r.m, nullptr, nullptr);
  c.track = 2;
  c.cursor.sync(r.s);
  ui::ChordReadPanel reader;
  reader.open(c);
  auto action = [&](char key) { return reader.handle(c, ftxui::Event::Character(key)); };
  action('a');
  r.poll();
  CHECK(r.m->transport().preview.load());
  CHECK(r.m->transport().global.load() == 3);
  action(' ');
  r.poll();
  CHECK(r.m->transport().global.load() == 3);
  action('b');
  action('o');
  r.poll();
  CHECK(r.m->transport().global.load() == 0);
  CHECK(r.m->transport().mode.load() == LoopMode::Song);
  CHECK(r.s.song() == original);
  auto next = original;
  next.names[0] = "Changed";
  r.set(next);
  CHECK(reader.handle(c, ftxui::Event::Return) == ui::ChordReadPanel::Result::Handled);
  CHECK(c.flash.find("Source changed") != std::string::npos);
  CHECK(r.s.song() == next);
  reader.close(c);
  r.poll();
  CHECK_FALSE(r.m->transport().playing.load());
}

TEST_CASE("studio chord read: agent actions validate each field and resolve the audible section pitches") {
  ReaderRig r;
  json op = {{"op", "read_chords"}, {"order", 0}, {"track", 3}, {"action", "store"}, {"name", "Copy"}};
  const auto original = r.s.song();
  applyEdit(r.s, {{"ops", json::array({op})}});
  REQUIRE(r.s.song().harmony.ideas.size() == 1);
  auto& idea = r.s.song().harmony.ideas[0];
  auto read = readChords(original, chordSource(original, op));
  CHECK(idea.draft == read.slots());
  CHECK(r.s.song().patterns == original.patterns);
  for (const auto& patch : {json{{"order", 1}}, json{{"count", 2}}, json{{"unknown", true}}, json{{"action", "append"}},
                            json{{"window", 65}}, json{{"start_slot", 0xffffffffu}}}) {
    auto bad = op;
    bad.update(patch);
    CHECK_THROWS(applyEdit(r.s, {{"ops", json::array({bad})}}));
  }
}
