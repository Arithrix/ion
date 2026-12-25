#include <doctest.h>

#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "audio/wav.h"
#include "project/media.h"
#include "project/session.h"
#include "studio/agent.h"
#include "ui/app.h"

using namespace ion;
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;

struct MediaRig {
  fs::path home = fs::temp_directory_path() / ("ion-media-" + std::to_string(std::random_device{}()));
  Paths paths = Paths::under(home);
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, paths, config};
  fs::path local = paths.projectDir("Relink");
  fs::path bank = home / "new sample pack";
  std::string old = "offline/Pack/Original.wav", second = "missing.wav", error;
  MediaRig() {
    s.newProject("Relink");
    s.setEngine(2, EngineType::Drum);
    s.setEngine(6, EngineType::Sampler);
    s.setPadSample(2, 7, old);
    s.setPadSample(6, 0, old);
    Song song;
    Clip clip{old, 3, 6.25, 2, .01};
    clip.span = .05;
    clip.reverse = true;
    song.patterns[0].clips = {clip, {second, 2, 8, 4}};
    auto alt = song.patterns[0];
    alt.id = "open";
    alt.clips.resize(1);
    song.patterns.push_back(alt);
    REQUIRE(s.setSong(song, "Seed", error));
    s.commitEdit();
    REQUIRE(s.waitForSamples(3000));
  }
  ~MediaRig() { fs::remove_all(home); }
  std::string add(const fs::path& path, int frames = 4800) {
    fs::create_directories(path.parent_path());
    wav::Audio zero;
    zero.channels = 1;
    zero.sampleRate = 48000;
    zero.samples.resize(frames);
    REQUIRE(wav::write(path, zero, error));
    return projectReference(s, path);
  }
  void scan(const fs::path& folder) {
    ScanProgress progress;
    std::array<fs::path, 1> roots{folder};
    auto report = scanSamples(paths, roots, progress);
    REQUIRE(report.problems.empty());
  }
};
}  // namespace

TEST_CASE("studio media: every stored path includes linked, unused and shared destinations once") {
  MediaRig r;
  auto info = mediaReport(r.s, {});
  CHECK(info["files"] == 2);
  CHECK(info["unavailable"] == 2);
  CHECK(info["references"] == 5);
  MediaOptions opt;
  opt.source = r.old;
  opt.limit = 2;
  auto first = mediaReport(r.s, opt);
  CHECK(first["total"] == 4);
  CHECK(first["next"] == 2);
  CHECK(first["asset"]["locations"][0] == json{{"track", 3}, {"pad", 8}});
  CHECK(first["asset"]["status"] == "missing");
  CHECK(first["asset"]["local"] == true);
  opt.offset = 2;
  auto page = mediaReport(r.s, opt);
  CHECK(page["next"].is_null());
  CHECK(page["asset"]["locations"][1]["pattern"] == "open");
  opt.source = "";
  opt.limit = 1;
  opt.offset = 2147483647;
  CHECK(mediaReport(r.s, opt)["items"].empty());
  opt.offset = 0;
  CHECK(mediaReport(r.s, opt)["next"] == 1);
  opt.source = "unknown";
  CHECK_THROWS(mediaReport(r.s, opt));
}

TEST_CASE("studio media: same names give ranked choices without stale paths, links or hidden roots") {
  MediaRig r;
  auto a = r.add(r.bank / "Pack" / "original.WAV");
  r.add(r.bank / "Potential" / "Original.wav", 3100);
  r.add(r.bank / "Short" / "Original.wav", 500);
  r.add(r.bank / "Too short" / "Original.wav", 480);
  r.add(r.bank / "Will move" / "Original.wav");
  r.add(r.local / "samples" / "Original.wav");
  r.scan(r.bank);
  r.scan(r.local);
  fs::rename(r.bank / "Will move", r.bank / "Moved");
  fs::create_directory_symlink(r.bank / "Moved", r.bank / "Will move");
  MediaOptions opt;
  opt.source = r.old;
  opt.candidates = true;
  auto info = mediaReport(r.s, opt)["asset"];
  CHECK(info["candidate_count"] == 4);
  CHECK(info["candidates"][0]["file"] == a);
  CHECK(info["candidates"][0]["same_folders"] == 1);
  CHECK(info["candidates"][0]["exact_name"] == false);
  CHECK(info["candidates"][3]["short_window"] == true);
  opt.roots = {r.local};
  info = mediaReport(r.s, opt)["asset"];
  CHECK(info["candidate_count"] == 1);
  CHECK(info["candidates"][0]["file"] == "samples/Original.wav");
}

TEST_CASE("studio media: relink is simultaneous and reversible in one undo with all settings intact") {
  MediaRig r;
  const auto copy = r.s.song();
  r.add(r.local / r.second);
  auto to = r.add(r.local / "samples" / "alt.wav");
  applyEdit(r.s, {{"relink", json::array({{{"from", r.old}, {"file", r.second}, {"uses", 4}},
                                          {{"from", r.second}, {"file", to}, {"uses", 1}}})}});
  r.s.commitEdit();
  REQUIRE(r.s.waitForSamples(3000));
  CHECK(mediaReport(r.s, {})["unavailable"] == 0);
  CHECK(r.s.track(6).pads[0].sample == r.second);
  CHECK(r.s.track(2).pads[7].sample == r.second);
  CHECK(r.s.song().patterns[0].clips[1].file == to);
  auto expected = copy.patterns[0].clips[0];
  expected.file = r.second;
  CHECK(r.s.song().patterns[1].clips[0] == expected);
  CHECK(r.s.undo().find("Relink 2") != std::string::npos);
  CHECK(r.s.song() == copy);
  CHECK(r.s.track(2).pads[7].sample == r.old);
  r.s.redo();
  CHECK(r.s.track(6).pads[0].sample == r.second);
}

TEST_CASE("studio media: stale counts, offset failures, duplicate keys and absent files abort entire batch") {
  MediaRig r;
  auto ok = r.add(r.local / "ok.wav");
  auto shortFile = r.add(r.bank / "short.wav", 480);
  auto copy = r.s.song();
  MediaLink good{r.second, ok, 1};
  for (auto bad : std::vector<MediaLink>{{r.old, ok, 3},
                                         {r.old, shortFile, 4},
                                         {r.old, "no-such-file.wav", 4},
                                         {r.old, r.old, 4},
                                         {"never", ok, 1},
                                         good}) {
    std::array batch{good, bad};
    CHECK_THROWS(r.s.relinkMedia(batch));
    CHECK(r.s.song() == copy);
    CHECK(r.s.track(6).pads[0].sample == r.old);
  }
  for (auto value : {json::array(), json::array({{{"from", r.old}, {"file", ok}, {"uses", 4.5}}}),
                     json::array({{{"from", r.old}, {"file", ok}, {"uses", 4}, {"force", true}}})})
    CHECK_THROWS(readMediaLinks(value));
}

TEST_CASE("studio media: a remounted library can be retried without any document changes") {
  MediaRig r;
  const auto copy = r.s.song();
  r.add(r.local / r.old);
  r.add(r.local / r.second);
  CHECK(r.s.retryUnavailableMedia() == 4);
  REQUIRE(r.s.waitForSamples(3000));
  CHECK(r.s.song() == copy);
  CHECK(mediaReport(r.s, {})["unavailable"] == 0);
  CHECK(r.s.retryUnavailableMedia() == 0);
}
