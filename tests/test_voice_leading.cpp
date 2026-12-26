#include <doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <nlohmann/json.hpp>

#include "studio/chord_play.h"
#include "studio/song.h"
#include "studio/voice_leading.h"

namespace {
using namespace ion;
using nlohmann::json;
Keys classes(Keys notes) {
  for (auto& note : notes) note %= 12;
  std::sort(notes.begin(), notes.end());
  return notes;
}
int travel(const RegisterPlan& notes) {
  int total = 0;
  for (std::size_t i = 0; i < notes.size(); ++i) total += movement(notes[i], notes[(i + 1) % notes.size()]).travel;
  return total;
}
Harmony registers(int n) {
  Harmony h;
  auto ch = chordFromSymbol(h, "Dbmaj9(#11)/Ab");
  for (int i = 0; i < n; ++i) {
    ch.octave = i % 2 ? -1 : 1;
    ch.play.mode = "down";
    ch.velocity = 65 + i % 40;
    ch.strum = .17;
    h.draft.push_back(ch);
  }
  return h;
}
TEST_CASE("studio voicing: monotone motion matches each note at most once") {
  const Keys a{33, 58, 65, 67, 93};
  const Keys b{57, 65, 68};
  for (auto reverse : {false, true}) {
    const auto m = reverse ? movement(b, a) : movement(a, b);
    CHECK(m.common == 1);
    CHECK(m.largest == 1);
    CHECK(m.travel == 2);
    REQUIRE(m.links.size() == 5);
    int i = 0;
    for (auto link : m.links) {
      const int s = reverse ? link.to : link.from, t = reverse ? link.from : link.to;
      CHECK(s == i);
      CHECK(t == ((i == 0 || i == 4) ? -1 : i - 1));
      ++i;
    }
  }
  CHECK_THROWS(movement(Keys{}, a));
  CHECK_THROWS(movement(Keys{66, 66}, b));
  CHECK_THROWS(movement(a, Keys{128}));
}
TEST_CASE("studio voicing: octave edits preserve slash bass, original chord definition and touch") {
  auto h = registers(3);
  auto original = soundingKeys(h);
  auto desired = original;
  auto& notes = desired[1];
  notes = liftKey(notes, static_cast<int>(notes.size()) - 1, 1);
  auto edited = withRegisters(h, desired);
  REQUIRE(soundingKeys(edited) == desired);
  CHECK(edited.draft[0] == h.draft[0]);
  CHECK(edited.draft[2] == h.draft[2]);
  auto& changed = edited.draft[1];
  CHECK(changed.octaves.size() == notes.size());
  auto expected = h.draft[1];
  expected.octaves = changed.octaves;
  CHECK(changed == expected);
  validateHarmony(edited);
  CHECK(voiceDraft(edited)[1].name == voiceDraft(h)[1].name);
  Song source;
  source.harmony = edited;
  auto document = writeSong(source);
  auto saved = readSong(document);
  CHECK(saved.harmony == edited);
  CHECK(soundingKeys(saved.harmony) == desired);
  for (const auto& incorrect : std::vector<json>{json{0}, json{-.5, 0}, json{11}, json::array({1e40}), json("bad")}) {
    auto bad = document;
    bad["harmony"]["draft"][1]["octaves"] = incorrect;
    CHECK_THROWS(readSong(bad));
  }
  auto wrong = desired;
  wrong[1].erase(wrong[1].begin());
  CHECK_THROWS(withRegisters(h, wrong));
  wrong = desired;
  wrong[1].back() += 1;
  CHECK_THROWS(withRegisters(h, wrong));
  auto top = desired[1];
  top.front() += 12;
  std::sort(top.begin(), top.end());
  CHECK_THROWS(setRegisters(h, h.draft[1], top));
  CHECK_THROWS(liftKey(Keys{60, 72}, 0, 1));
  CHECK_THROWS(liftKey(Keys{119}, 0, 1));
  CHECK_THROWS(liftKey(Keys{35}, 1, 1));
  CHECK_THROWS(liftKey(Keys{36}, 0, 0));
}
TEST_CASE("studio voicing: smooth neighbors remain exact after editing a single slot") {
  Harmony h;
  h.smooth = true;
  h.draft.assign(5, chordFromSymbol(h, "C13(b9,#11)"));
  auto before = soundingKeys(h);
  auto frozen = withRegisters(h, before, true);
  for (const auto& chord : frozen.draft) CHECK_FALSE(chord.octaves.empty());
  CHECK(soundingKeys(frozen) == before);
  for (auto& n : before[1]) n -= 12;
  auto edited = withRegisters(h, before);
  CHECK(soundingKeys(edited) == before);
  CHECK(edited.smooth);
  for (std::size_t i = 0; i < before.size(); ++i) CHECK(edited.draft[i].quality == h.draft[i].quality);
}
TEST_CASE("studio voicing: cyclic fit reduces jumps and honors exact locks and bounds") {
  auto h = registers(8);
  auto source = soundingKeys(h);
  VoiceSettings s;
  auto fit = leadVoices(h, s);
  CHECK(fit == leadVoices(h, s));
  CHECK(fit.front() == source.front());
  CHECK(travel(fit) < travel(source));
  for (std::size_t i = 0; i < fit.size(); ++i) {
    CHECK(classes(source[i]) == classes(fit[i]));
    CHECK(fit[i].front() % 12 == h.draft[i].bass);
  }
  s.pins = {3, 6};
  for (auto profile : {LeadStyle::Flow, LeadStyle::Compact, LeadStyle::Open}) {
    s.style = profile;
    for (auto loop : {false, true}) {
      s.loop = loop;
      s.keepBass = true;
      s.keepTop = true;
      const auto pinned = leadVoices(h, s);
      CHECK(pinned[3] == source[3]);
      CHECK(pinned[6] == source[6]);
      for (std::size_t i = 0; i < fit.size(); ++i) {
        CHECK(source[i].front() == pinned[i].front());
        CHECK(source[i].back() == pinned[i].back());
      }
      CHECK(soundingKeys(withRegisters(h, pinned)) == pinned);
    }
  }
  s.pins.clear();
  s.keepBass = s.keepTop = false;
  s.low = 40;
  s.high = 82;
  for (const auto& keys : leadVoices(h, s)) {
    CHECK(keys.front() >= 40);
    CHECK(keys.back() <= 82);
  }
  s.high = 41;
  CHECK_THROWS(leadVoices(h, s));
  s.high = 127;
  s.pins = {0, 0};
  CHECK_THROWS(leadVoices(h, s));
  s.pins = {8};
  CHECK_THROWS(leadVoices(h, s));
}
TEST_CASE("studio voicing: catalog inversions and repeated pitch classes stay lossless") {
  Harmony h;
  h.smooth = true;
  int index = 0;
  for (const auto& q : qualities()) {
    Chord c;
    c.quality = q.id;
    if (c.quality == "custom") c.custom = {0, 2, 4, 6, 8, 9, 11, 12, 16, 24, 26, 36};
    c.voicing = voicings()[index % voicings().size()];
    c.inversion = index % 11;
    if (index % 3 == 0) c.bass = index % 12;
    h.key = index % 12;
    h.octave = index % 7;
    h.draft = {c, c};
    auto before = soundingKeys(h);
    VoiceSettings s;
    s.pins.clear();
    s.style = LeadStyle::Open;
    const auto solved = leadVoices(h, s);
    auto next = withRegisters(h, solved, true);
    validateHarmony(next);
    CHECK(soundingKeys(next) == solved);
    CHECK(classes(before[0]) == classes(solved[0]));
    CHECK(classes(before[1]) == classes(solved[1]));
    ++index;
  }
  auto longDraft = registers(kMaxDraftSlots);
  VoiceSettings unpinned;
  unpinned.pins.clear();
  auto plan = leadVoices(longDraft, unpinned);
  CHECK(plan.size() == kMaxDraftSlots);
  CHECK(travel(plan) == 0);
  CHECK(soundingKeys(withRegisters(longDraft, plan)) == plan);
}
}  // namespace
