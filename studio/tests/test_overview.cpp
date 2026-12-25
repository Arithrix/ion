#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <random>

#include "audio/wav.h"
#include "project/session.h"
#include "studio/clip_edit.h"
#include "studio/overview.h"
#include "ui/app.h"

using namespace ion;
namespace {
namespace fs = std::filesystem;
struct Source {
  fs::path path = fs::temp_directory_path() / ("ion-map-" + std::to_string(std::random_device{}()));
  Source() { fs::create_directories(path); }
  ~Source() { fs::remove_all(path); }
};
struct MapRig {
  Source source;
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session session{*module, Paths::under(source.path), config};
  Song s;
  std::string error;
  MapRig() {
    session.newProject("Overlook");
    s = session.song();
    const auto file = source.path / "probe.wav";
    wav::Audio probe;
    probe.samples.resize(48000);
    probe.samples.at(5000) = .625f;
    REQUIRE_MESSAGE(wav::write(file, probe, error), error);
    auto& p = s.patterns.front();
    p.rows = 8;
    p.notes = {{0, 0, 60, 100, 5}, {0, 3, 60, 100, 1, 0, 100, 2}, {3, 0, -1}, {4, 2, 60, 110, 3, 0, 0, 1}};
    p.lanes = {{"track1.fader", {{0, -3}, {4, -3}, {8, -3}}}, {"track2.pan", {{1, 0}}, false}};
    p.clips = {{file.string(), 1, 2, 2}};
    s.lanes = {{"master.fader", {{0, -6}, {16, -6}}}, {"track1.pan", {{3, 0}, {16, 0}}}};
    s.clips = {{file.string(), 0, 1, 6}, {file.string(), 0, 4, 6}};
    for (auto& c : s.clips) {
      c.mode = ClipMode::Loop;
      c.fadeIn = c.fadeOut = 0;
    }
    s.order.push_back({"01", "second", 1, 0, 90});
    s.swing = .2;
    Cue cue;
    cue.title = "Marked region";
    cue.id = "mark";
    cue.row = 4;
    cue.end = 8;
    cue.status = "open";
    s.cues.push_back(cue);
    REQUIRE_MESSAGE(session.setSong(s, "Fixture", error), error);
    session.commitEdit();
    REQUIRE(session.waitForSamples());
    s = session.song();
  }
  auto draw(const std::vector<std::string>& keys, int width = 100, int height = 32, int track = 0) {
    return ui::snapshot(session, *module, ui::ScreenId::Arrange, width, height, false, false, track, keys);
  }
};
}  // namespace
TEST_CASE("studio overview: visible events, hidden cuts, ratchets and envelopes match the playback plan") {
  MapRig r;
  auto plan = r.session.timeline(r.s);
  REQUIRE(plan->warnings.empty());
  auto full = playbackOverview(r.s, *plan, 0, 16, 500, true);
  REQUIRE(full.columns.size() == 16);
  const auto& a = full.columns;
  CHECK(a[0].tracks[0].attacks == 1);
  CHECK(a[1].tracks[0].held);
  CHECK(a[2].tracks[0].held);
  CHECK(a[0].tracks[3].attacks == 2);
  CHECK(a[3].tracks[0].cuts == 1);
  CHECK_FALSE(a[4].tracks[0].held);
  CHECK(a[4].tracks[0].songClips == 2);
  CHECK(a[1].tracks[0].peak == doctest::Approx(.625));
  CHECK(a[7].tracks[0].songClips == 1);
  CHECK(a[10].tracks[0].songClips == 0);
  CHECK(a[2].tracks[1].patternClips == 1);
  CHECK(a[10].tracks[1].patternClips == 1);
  CHECK(a[1].tracks[1].patternPoints == 0);
  CHECK(a[4].cues == 1);
  CHECK(a[4].tasks == 1);
  CHECK(a[4].tracks[2].attacks == 0);
  CHECK(a[3].tracks[0].songPoints == 1);
  CHECK(a[15].tracks[0].songPoints == 1);
  CHECK(a[15].busPoints == 1);
  CHECK(a[7].tracks[0].patternPoints == 1);
  CHECK(a[15].tracks[0].patternPoints == 1);
  CHECK(a[8].sections == 1);
  CHECK(a.back().stop == plan->duration());
  for (int start = 0; start < 16; ++start)
    for (int stop = start + 1; stop <= 16; ++stop)
      for (int width = 1; width <= 18; ++width) {
        auto map = playbackOverview(r.s, *plan, start, stop, width);
        CHECK(map.at(start - 1) == -1);
        CHECK(map.at(stop) == std::min(stop - start, width));
        for (int i = start; i < stop; ++i) {
          auto& bin = map.columns.at(map.at(i));
          CHECK(bin.row <= i);
          CHECK(bin.end > i);
          CHECK(bin.tracks[0].held == a[bin.row].tracks[0].held);
          CHECK(bin.frame == plan->frameAt(bin.row));
          CHECK(bin.stop == plan->frameAt(bin.end));
        }
      }
  CHECK_THROWS(playbackOverview(r.s, *plan, -1, 16, 2));
  CHECK_THROWS(playbackOverview(r.s, *plan, 0, 0, 1));
  CHECK_THROWS(playbackOverview(r.s, *plan, 0, 17, 1));
  CHECK_THROWS(playbackOverview(r.s, *plan, 0, 1, 0));
}

TEST_CASE("studio overview: complementary crossfade samples on swung rows, actual tails and hidden trims") {
  MapRig r;
  for (auto curve : {FadeCurve::Linear, FadeCurve::Smooth, FadeCurve::Power}) {
    auto s = r.s;
    s.clips[0].length = 8.65;
    s.clips[1].length = 9.5;
    s.clips[0].trimOut = 1;
    s.clips[0].carryOut = 1;
    s.clips[1].trimIn = .5;
    s.clips[1].carryIn = .5;
    crossfadeAudio(r.session, s, 1, 0, curve);
    CHECK(s.clips[0].carryOut == 0);
    CHECK(s.clips[1].carryIn == 0);
    auto plan = r.session.timeline(s);
    REQUIRE(plan->songRegions.size() == 2);
    const auto& l = plan->regions.at(plan->songRegions[0]);
    const auto& right = plan->regions.at(plan->songRegions[1]);
    CHECK(l.level(static_cast<double>(right.start)) == doctest::Approx(1));
    CHECK(right.level(static_cast<double>(right.start)) == 0);
    CHECK(l.level(static_cast<double>(l.end - 1)) == doctest::Approx(0).epsilon(.000001));
    CHECK(right.level(static_cast<double>(l.end - 1)) == doctest::Approx(1));
    for (auto f = right.start; f < l.end; ++f) {
      const double a = l.level(static_cast<double>(f)), b = right.level(static_cast<double>(f));
      REQUIRE(std::abs((curve == FadeCurve::Power ? a * a + b * b : a + b) - 1) < .000002);
    }
  }
  auto s = r.s;
  s.clips[0].mode = ClipMode::Once;
  crossfadeAudio(r.session, s, 0, 1, FadeCurve::Power);
  auto plan = r.session.timeline(s);
  auto left = plan->regions.at(plan->songRegions.front());
  CHECK(left.end - left.start == 24000);
  CHECK(left.end < left.crop);
  CHECK(left.fadeOut == doctest::Approx(static_cast<double>(left.end - plan->frameAt(4) - 1)));
  s.clips[1].row = 6;
  CHECK_THROWS(crossfadeAudio(r.session, s, 0, 1, FadeCurve::Power));
  CHECK_THROWS(crossfadeAudio(r.session, s, 0, 0, FadeCurve::Power));
  CHECK_THROWS(crossfadeAudio(r.session, s, 0, 7, FadeCurve::Power));
  s.clips[1].row = 3;
  s.clips[1].track = 2;
  CHECK_THROWS(crossfadeAudio(r.session, s, 0, 1, FadeCurve::Power));
}

TEST_CASE("studio overview: keyboard and pointer select the same rows for edits and punch") {
  MapRig r;
  auto compact = r.draw({"H", "Right", "ShiftRight", "ShiftRight"}, 80, 24);
  INFO(compact);
  CHECK(compact.find("MARK 1…3") != std::string::npos);
  CHECK(compact.find("T8 ") != std::string::npos);
  CHECK(compact.find("Song #1") != std::string::npos);
  auto wide = r.draw({"H"}, 140, 38);
  CHECK(wide.find("Overview") != std::string::npos);
  CHECK(wide.find("Auto") != std::string::npos);
  auto drag = r.draw({"H", "drag:20,4,28"}, 80, 24);
  INFO(drag);
  CHECK(drag.find("MARK 1…3") != std::string::npos);
  auto punch = r.draw({"H", "Right", "ShiftRight", "ShiftRight", "P"}, 80, 24);
  CHECK(punch.find("PUNCH IN") != std::string::npos);
  CHECK(punch.find("Range from arrangement") != std::string::npos);
  auto clips = r.draw({"H", "Right", "D"});
  CHECK(clips.find("SONG AUDIO") != std::string::npos);
  CHECK(r.s == r.session.song());
}
TEST_CASE(
    "studio overview: move is staged, range clipboard keeps overlaps, undo restores audio and leaves patterns "
    "untouched") {
  MapRig r;
  auto cancel = r.draw({"H", "]", "e", "Right", "Down", "Escape"});
  CHECK(r.session.song() == r.s);
  CHECK(cancel.find("Move cancelled") != std::string::npos);
  auto moved = r.draw({"H", "]", "e", "Right", "Down", "Return"});
  INFO(moved);
  CHECK(r.session.song().clips[0].track == 1);
  CHECK(r.session.song().clips[0].row == 2);
  CHECK(r.session.undo() == "Move song clip");
  auto pasted = r.draw({"H", "b", "Right", "z", "b", "b", "Right", "y", "4", "Home", "V"});
  INFO(pasted);
  auto s = r.session.song();
  REQUIRE(s.clips.size() == 4);
  CHECK(s.clips[2].track == 3);
  CHECK(s.clips[2].row == 0);
  CHECK(s.clips[3].row == 0);
  CHECK(s.clips[2].length == 2);
  CHECK(s.clips[3].length == 2);
  CHECK(s.clips[2].trimIn == 3);
  CHECK(r.session.undo() == "Paste song audio");
  r.draw({"H", "b", "Right", "ShiftRight", "^X"});
  CHECK(r.session.song().clips[0].length == 3);
  CHECK(r.session.song().clips[1].row == 9);
  CHECK(r.session.song().patterns == r.s.patterns);
  CHECK(r.session.undo() == "Cut song audio");
  r.draw({"H", "b", "Right", "h"});
  CHECK(r.session.song().clips[0].outCurve == FadeCurve::Power);
  CHECK(r.session.song().clips[1].inCurve == FadeCurve::Power);
  CHECK(r.session.undo() == "Equal-power crossfade");
  CHECK(r.s == r.session.song());
}
