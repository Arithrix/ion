// Any number of tracks: their storage, arranging them, and rendering them on
// several processors.
#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>
#include <thread>

#include "engine/crew.h"
#include "project/changes.h"
#include "project/session.h"
#include "project/track_layout.h"
#include "studio/agent.h"
#include "studio/kits.h"
#include "studio/mix.h"
#include "studio/song.h"
#include "studio/sounds.h"

using namespace ion;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {
struct Desk {
  fs::path root = fs::temp_directory_path() / ("ion-tracks-" + std::to_string(std::random_device{}()));
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  std::string error;
  Desk() { s.newProject("Desk"); }
  ~Desk() { fs::remove_all(root); }
  // The audio thread, as a callback would: commands are taken in between.
  std::vector<float> run(int blocks) {
    std::vector<float> out(static_cast<std::size_t>(blocks) * 2 * 128);
    for (int i = 0; i < blocks; ++i) {
      module->process(out.data() + i * 256, 128);
      s.tick();
    }
    return out;
  }
  json document() const {
    auto j = json::parse(s.toJson());
    j.erase("saved_at");
    return j;
  }
};

Song notes(const Session& s, std::initializer_list<Note> list) {
  Song song = s.song();
  song.patterns[0].notes = list;
  return song;
}
}  // namespace

TEST_CASE("tracks: a song of a hundred saves, loads and undoes") {
  Desk d;
  CHECK(d.s.trackCount() == kNewTracks);
  REQUIRE(d.s.addTracks(92) == 8);
  REQUIRE(d.s.trackCount() == 100);
  CHECK(d.s.undoLabel() == "add 92 tracks");
  d.s.commitEdit();
  d.s.setEngine(99, EngineType::Acid);
  d.s.setParam({99, kFader}, -7);
  d.s.setInsert(99, 1, EffectType::Delay);
  Song song = notes(d.s, {{0, 99, 40, 100, 2}});
  song.names[99] = "Hundredth";
  song.patterns[0].lanes = {{"track100.pan", {{0, -1}, {16, 1}}}};
  REQUIRE_MESSAGE(d.s.setSong(song, "notes", d.error), d.error);
  d.s.commitEdit();
  const auto doc = d.document();
  CHECK(doc["song"]["track_names"].size() == 100);
  CHECK(doc["tracks"].size() == 100);
  REQUIRE(d.s.save(d.error));

  Desk other;
  REQUIRE_MESSAGE(other.s.fromJson(d.s.toJson(), other.error), other.error);
  CHECK(other.document() == doc);
  CHECK(other.s.track(99).engine == EngineType::Acid);
  // A track past the sixteenth has no channel to listen on until it's given one.
  CHECK(other.s.track(99).channel == -1);
  CHECK(other.s.track(15).channel == 15);

  while (d.s.trackCount() > kNewTracks) REQUIRE_FALSE(d.s.undo().empty());
  CHECK(d.s.track(99).engine == EngineType::None);
  while (d.s.canRedo()) d.s.redo();
  CHECK(d.document() == doc);
  // Leaving the project leaves none of its tracks behind.
  d.s.newProject("Next");
  CHECK(d.s.trackCount() == kNewTracks);
  REQUIRE(d.s.addTracks(92) == 8);
  CHECK(d.s.track(99).engine == EngineType::None);
  CHECK(d.s.param({99, kFader}) == 0);
  CHECK(d.s.insert(99, 1) == EffectType::None);
}

TEST_CASE("tracks: a sound on track 40 is heard, and a note past the last one is refused") {
  Desk d;
  REQUIRE(d.s.addTracks(40) == 8);
  d.s.setEngine(39, EngineType::Chip);
  REQUIRE(d.s.setSong(notes(d.s, {{0, 39, 60, 100, 4}}), "notes", d.error));
  d.run(4);
  d.s.play();
  float peak = 0;
  for (float x : d.run(40)) peak = std::max(peak, std::fabs(x));
  CHECK(peak > .001f);
  Song song = notes(d.s, {{0, 60, 40, 100, 2}});
  CHECK_FALSE(d.s.setSong(song, "notes", d.error));
  CHECK(d.error.find("there is no track 61") != std::string::npos);
}

TEST_CASE("tracks: a track moves, is copied and removed with everything that belongs to it") {
  Desk d;
  auto& s = d.s;
  s.setEngine(1, EngineType::Acid);
  s.setParam({1, kFader}, -9);
  s.setEngine(3, EngineType::Chip);
  s.setParam({3, kDuckSource}, 2);  // ducked by track 2
  s.setInsert(3, 0, EffectType::Multiband);
  const auto key = s.parseParamKey("track4.fx1.key");
  REQUIRE(key.has_value());
  s.setParam(*key, 2);
  REQUIRE(s.addMapping(kAnyChannel, 20, {1, kPan}, 0, 1) >= 0);
  Song song = notes(s, {{0, 1, 40, 100, 2}, {4, 3, 60, 90, 1}});
  song.names[1] = "Bass";
  song.patterns[0].lanes = {{"track2.pan", {{0, 0}, {8, 1}}}, {"track4.pan", {{0, 0}, {8, 1}}}};
  song.midiOut.tracks[1].channel = 5;
  song.clips = {{"/audio/loop.wav", 1, 0, 16}};
  Cue cue;
  cue.id = "cue-1";
  cue.title = "Bass";
  cue.track = 1;
  song.cues = {cue};
  REQUIRE_MESSAGE(s.setSong(song, "song", d.error), d.error);
  s.storeMix(captureMix(s, "A"));
  s.commitEdit();
  const auto start = d.document();

  SUBCASE("moved") {
    REQUIRE_MESSAGE(s.moveTrack(1, 6, d.error), d.error);
    CHECK(s.undoLabel() == "track 2 → 7");
    CHECK(s.song().names[6] == "Bass");
    CHECK(s.track(6).engine == EngineType::Acid);
    CHECK(s.track(1).engine == EngineType::None);
    CHECK(s.track(2).engine == EngineType::Chip);
    CHECK(s.param({6, kFader}) == -9);
    CHECK(s.param({2, kDuckSource}) == 7);
    CHECK(s.param(*s.parseParamKey("track3.fx1.key")) == 7);
    CHECK(s.song().patterns[0].notes[0].track == 6);
    CHECK(s.song().patterns[0].notes[1].track == 2);
    CHECK(s.song().patterns[0].lanes[0].target == "track7.pan");
    CHECK(s.song().midiOut.tracks[6].channel == 5);
    CHECK(s.song().midiOut.tracks[1].channel == 0);
    CHECK(s.song().clips[0].track == 6);
    CHECK(s.song().cues[0].track == 6);
    CHECK(s.ccMappings().front().mapping.target == ParamRef{6, kPan});
    const auto& mix = s.savedMix("A");
    CHECK(mix.params[6][kFader] == -9);
    CHECK(mix.params[2][kDuckSource] == 7);
    CHECK(mix.inserts[2][0] == EffectType::Multiband);
  }
  SUBCASE("removed") {
    REQUIRE_MESSAGE(s.removeTrack(1, d.error), d.error);
    CHECK(s.trackCount() == 7);
    CHECK(s.track(2).engine == EngineType::Chip);
    CHECK(s.param({2, kDuckSource}) == 0);
    CHECK(s.song().patterns[0].notes.size() == 1);
    CHECK(s.song().patterns[0].lanes.size() == 1);
    CHECK(s.song().clips.empty());
    CHECK(s.song().cues[0].track == -1);
    CHECK(s.ccMappings().empty());
  }
  SUBCASE("copied") {
    REQUIRE_MESSAGE(s.duplicateTrack(1, d.error), d.error);
    CHECK(s.trackCount() == 9);
    CHECK(s.track(1).engine == EngineType::Acid);
    CHECK(s.track(2).engine == EngineType::Acid);
    CHECK(s.track(1).channel == 1);
    CHECK(s.track(2).channel == 8);  // the first nobody uses
    CHECK(s.song().names[2] == "Bass copy");
    CHECK(s.param({2, kFader}) == -9);
    CHECK(s.param({4, kDuckSource}) == 2);
    CHECK(s.song().patterns[0].notes.size() == 3);
    CHECK(s.song().clips.size() == 2);
    CHECK(s.song().midiOut.tracks[2].channel == 0);
  }
  const auto after = d.document();
  s.commitEdit();
  REQUIRE_FALSE(s.undo().empty());
  CHECK(d.document() == start);
  REQUIRE_FALSE(s.redo().empty());
  CHECK(d.document() == after);
}

TEST_CASE("tracks: a project from when there were eight opens as it was") {
  Desk d;
  auto old = json::parse(d.s.toJson());
  old["format"] = 11;
  old["song"]["track_names"][2] = "Drums";
  REQUIRE_MESSAGE(d.s.fromJson(old.dump(), d.error), d.error);
  CHECK(d.s.trackCount() == 8);
  CHECK(d.s.song().names[2] == "Drums");
  CHECK(json::parse(d.s.toJson())["format"] == kProjectFormat);
}

TEST_CASE("tracks: an edit adds the tracks it names, and arranges them") {
  Desk d;
  applyEdit(d.s, json::parse(R"({"tracks":[{"track":12,"engine":"chip","name":"Arp"}],"params":{"track12.fader":-3},
    "ops":[{"op":"notes","pattern":"01","items":[{"row":0,"track":12,"note":60,"velocity":100,"gate":1}]}]})"));
  CHECK(d.s.trackCount() == 12);
  CHECK(d.s.song().names[11] == "Arp");
  CHECK(d.s.param({11, kFader}) == -3);
  CHECK_THROWS_WITH(
      applyEdit(d.s, json::parse(R"({"ops":[{"op":"notes","pattern":"01","items":[{"row":0,"track":13,"note":60}]}]})")),
      doctest::Contains("There is no track 13: the song has 12"));
  CHECK_THROWS_WITH(applyEdit(d.s, json::parse(R"({"params":{"track13.fader":-3}})")), doctest::Contains("track13.fader"));
  applyEdit(d.s, json::parse(R"({"track_edits":[{"action":"move","track":12,"to":1},{"action":"remove","track":5},
    {"action":"duplicate","track":1},{"action":"add","count":3}]})"));
  CHECK(d.s.trackCount() == 15);
  CHECK(d.s.song().names[0] == "Arp");
  CHECK(d.s.song().names[1] == "Arp copy");
  CHECK_THROWS(applyEdit(d.s, json::parse(R"({"track_edits":[{"action":"remove","track":99}]})")));
}

TEST_CASE("tracks: the sound is the same however many processors render it") {
  auto render = [](int helpers) {
    Desk d;
    REQUIRE(d.s.addTracks(16) == 8);
    const EngineType engines[] = {EngineType::Fm, EngineType::Plaits, EngineType::Acid, EngineType::Chip};
    Song song = d.s.song();
    for (int t = 0; t < 24; ++t) {
      if (t == 2) {
        d.s.applyKit(t, {0});
      } else
        d.s.setEngine(t, engines[t % 4]);
      const auto scope = static_cast<uint16_t>(t);
      d.s.setInsert(t, 0, t % 2 ? EffectType::Compressor : EffectType::Delay);
      d.s.setInsert(t, 1, t % 3 ? EffectType::Multiband : EffectType::Reverb);
      if (t % 5 == 0) d.s.setParam({scope, kDuckSource}, 3);
      if (t % 7 == 0) d.s.setParam({scope, kOutput}, 1.f + static_cast<float>(t % 4));
      d.s.setParam({scope, kSendA}, -12);
      d.s.setParam({scope, kFader}, -14);
      for (int row = 0; row < 32; row += 4) song.patterns[0].notes.push_back({row, t, 36 + (t * 5 + row) % 36, 100, 2});
    }
    std::string error;
    REQUIRE_MESSAGE(d.s.setSong(song, "notes", error), error);
    d.module->share(Module::Share::Always);
    d.module->crew().start(helpers);
    // The kit's samples arrive when they arrive; the rest is exact.
    for (int pad = 0; pad < 16; ++pad)
      for (int i = 0; i < 500 && d.s.padStatus(2, pad) == Session::PadStatus::Loading; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        d.s.tick();
      }
    d.run(8);
    d.s.play();
    auto out = d.run(700);
    d.module->crew().stop();
    return out;
  };
  const auto one = render(0);
  float peak = 0;
  for (float x : one) peak = std::max(peak, std::fabs(x));
  CHECK(peak > .05f);
  // Not CHECK(a == b): a difference would print every sample.
  CHECK((render(0) == one));
  CHECK((render(1) == one));
  CHECK((render(3) == one));
}

TEST_CASE("crew: every piece of a job is done exactly once, job after job") {
  Crew crew;
  crew.start(3);
  std::vector<std::atomic<int>> done(200);
  long expected = 0, total = 0;
  for (int round = 0; round < 3000; ++round) {
    const int count = 1 + round % 200;
    crew.wake();
    crew.each(count, [&](int i) { done[static_cast<std::size_t>(i)].fetch_add(1, std::memory_order_relaxed); });
    if (round % 3 == 0) crew.rest();
    expected += count;
  }
  for (auto& n : done) total += n.load();
  CHECK(total == expected);
  CHECK(done[0].load() == 3000);
  crew.stop();
}
