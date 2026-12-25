#include <doctest.h>

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

#include "studio/chord_play.h"
#include "studio/next_chord.h"
#include "studio/voice_leading.h"

using namespace ion;
namespace {
std::bitset<12> pitchSet(const Voiced& voice) {
  std::bitset<12> notes;
  for (int n : voice.pitches) notes.set(n % 12);
  return notes;
}
}  // namespace

TEST_CASE("studio next: seven useful starting sounds in every scale and register") {
  Harmony h;
  for (auto& scale : scales())
    for (int octave : {0, 3, 6}) {
      h.scale = scale.id;
      h.key = 11;
      h.octave = octave;
      auto list = nextChords(h, {}, 6);
      CHECK(list.left == -1);
      CHECK(list.right == -1);
      REQUIRE(list.choices.size() >= 7);
      CHECK(list.choices.front().result.root == h.key);
      std::set<unsigned long> seen;
      for (const auto& c : list.choices) {
        CHECK(!c.why.empty());
        CHECK(c.result.outside == 0);
        CHECK(seen.insert(pitchSet(c.result.voice).to_ulong()).second);
        CHECK(c.result.chord.rows == 6);
        CHECK(c.need == static_cast<int>(c.result.voice.pitches.size()));
        CHECK(c.result.voice == voiceChord(h, c.result.chord));
      }
    }
}

TEST_CASE("studio next: preserve a complex slot's rhythm and use both neighbors for a replacement") {
  Harmony h;
  h.smooth = true;
  auto probe = chordFromSymbol(h, "Dbmaj9(#11)/Ab");
  probe.rows = 11;
  probe.gate = .7;
  probe.velocity = 111;
  probe.strum = -.41;
  probe.play.mode = "outside";
  probe.play.stepRows = 2;
  h.draft = {probe, probe, probe};
  NextRequest r{1, true, true, true};
  r.color = ChordColor::Rich;
  auto list = nextChords(h, r, 4);
  REQUIRE(list.choices.size() > 100);
  CHECK(list.left == 0);
  CHECK(list.right == 2);
  CHECK(list.rows == 11);
  auto original = voiceDraft(h);
  for (const auto& c : list.choices) {
    const auto& result = c.result;
    CHECK(result.voice.pitches.size() >= 5);
    CHECK(c.need == playPolyphony(result.chord, static_cast<int>(result.voice.pitches.size())));
    CHECK(result.chord.rows == 11);
    CHECK(result.chord.gate == .7);
    CHECK(result.chord.velocity == 111);
    CHECK(result.chord.strum == -.41);
    CHECK(result.chord.play == probe.play);
    auto copy = h;
    placeChoice(copy, r, c);
    validateHarmony(copy);
    auto voiced = voiceDraft(copy);
    CHECK(voiced[1] == result.voice);
    CHECK(copy.draft.front() == probe);
    CHECK(copy.draft.back() == probe);
    CHECK(pitchSet(voiced[1]) != pitchSet(original[1]));
    auto m = movement(voiced[0].pitches, voiced[1].pitches);
    CHECK(m.common == c.common);
    CHECK(m.travel == c.travel);
  }
  r.replace = false;
  r.index = 3;
  auto end = nextChords(h, r, 4);
  CHECK(end.left == 2);
  CHECK(end.right == 0);
  r.index = 0;
  auto beginning = nextChords(h, r, 4);
  CHECK(beginning.left == 2);
  CHECK(beginning.right == 0);
  r.index = 2;
  auto between = nextChords(h, r, 4);
  CHECK(between.left == 1);
  CHECK(between.right == 2);
  auto copy = h;
  placeChoice(copy, r, between.choices.front());
  CHECK(copy.draft.size() == 4);
  CHECK(voiceDraft(copy).at(2) == between.choices.front().result.voice);
}

TEST_CASE("studio next: color preferences, top key and bass pitch locks match the suggested operation") {
  Harmony h;
  h.draft = {chordFromSymbol(h, "Dbmaj9(#11)/Ab")};
  const auto before = voiceDraft(h).front();
  NextRequest r{1, false, false, true};
  for (int d = 0; d < static_cast<int>(Direction::Count); ++d) {
    r.direction = static_cast<Direction>(d);
    auto result = nextChords(h, r, 4);
    REQUIRE(result.choices.size() >= 7);
    CHECK(nextChords(h, r, 4).choices == result.choices);
    const auto& picked = result.choices.front().result;
    const auto set = pitchSet(picked.voice);
    auto tone = [&](int key) { return set[(picked.root + key) % 12]; };
    if (r.direction == Direction::Settle) CHECK(picked.root == h.key);
    if (r.direction == Direction::Bright) CHECK(tone(4));
    if (r.direction == Direction::Dark) CHECK(tone(3));
    if (r.direction == Direction::Float) {
      CHECK_FALSE(tone(3));
      CHECK_FALSE(tone(4));
    }
    if (r.direction == Direction::Tension) {
      CHECK(tone(4));
      CHECK(tone(10));
    }
    if (r.direction == Direction::Surprise) CHECK(picked.outside >= 1);
  }
  r.keepTop = r.keepBass = true;
  auto options = nextChords(h, r, 4);
  REQUIRE(!options.choices.empty());
  for (const auto& c : options.choices) {
    CHECK(c.result.voice.pitches.front() % 12 == before.pitches.front() % 12);
    CHECK(c.result.voice.pitches.back() == before.pitches.back());
  }
  r.maxVoices = 3;
  r.color = ChordColor::Rich;
  CHECK(nextChords(h, r, 4).choices.empty());
}

TEST_CASE("studio next: reject impossible draft destinations and missing locks") {
  Harmony h;
  NextRequest r;
  r.keepTop = true;
  CHECK_THROWS_AS(nextChords(h, r, 4), std::invalid_argument);
  r.keepTop = false;
  r.replace = true;
  CHECK_THROWS_AS(nextChords(h, r, 4), std::invalid_argument);
  r.index = -1;
  CHECK_THROWS_AS(nextChords(h, r, 4), std::invalid_argument);
  h.draft.resize(kMaxDraftSlots);
  r.index = kMaxDraftSlots - 1;
  auto list = nextChords(h, r, 4);
  REQUIRE(!list.choices.empty());
  r.replace = false;
  CHECK_THROWS_AS(nextChords(h, r, 4), std::invalid_argument);
  CHECK_THROWS_AS(placeChoice(h, r, list.choices.front()), std::invalid_argument);
  CHECK(h.draft.size() == kMaxDraftSlots);
}
