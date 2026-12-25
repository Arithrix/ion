#include <doctest.h>

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <random>
#include <thread>

#include "audio/wav.h"
#include "library/sample_index.h"
#include "project/paths.h"

using namespace ion;
namespace {
namespace fs = std::filesystem;
struct IndexRig {
  fs::path root = fs::temp_directory_path() / ("studio-samples-" + std::to_string(std::random_device{}()));
  fs::path pack = root / "pack";
  Paths paths = Paths::under(root);
  std::string error;
  ~IndexRig() { fs::remove_all(root); }
  fs::path add(fs::path file, std::size_t frames = 160, unsigned channels = 1, unsigned rate = 48000) {
    const auto path = pack / file;
    fs::create_directories(path.parent_path());
    wav::Audio zero;
    zero.channels = channels;
    zero.sampleRate = rate;
    zero.samples.resize(frames * channels);
    REQUIRE(wav::write(path, zero, error));
    return path;
  }
  ScanReport scan(const std::vector<fs::path>& roots, bool force = false) {
    ScanProgress p;
    auto r = scanSamples(paths, roots, p, force);
    CHECK_FALSE(r.cancelled);
    CHECK(p.visited.load() == r.added + r.updated + r.kept);
    CHECK(p.examined.load() == r.added + r.updated);
    CHECK(p.written.load() == p.examined.load());
    return r;
  }
};
}  // namespace

TEST_CASE("studio samples: incremental indexing with overlapping and missing roots, user data and format checks") {
  IndexRig r;
  auto a = r.add("Kick 2.wav", 22050, 1, 44100);
  auto b = r.add("Breaks/HAT 3.WAV", 96000, 2);
  auto other = r.add(r.root / "packs" / "Clip.wav");
  r.add(".private/not seen.wav");
  r.add("proposals/hidden.wav");
  r.add(".hide.wav");
  fs::create_symlink(other, r.pack / "external.wav");
  fs::create_directory_symlink(r.root / "packs", r.pack / "alias");
  REQUIRE(writeFileAtomic(r.pack / "broken.aiff", "unreadable", r.error));
  REQUIRE(writeFileAtomic(r.pack / "not_audio.txt", "", r.error));
  CHECK(indexedSamples(r.paths).empty());
  CHECK_FALSE(fs::exists(r.paths.dataDir));
  const auto initial = r.scan({r.pack, b, r.root / "packs"});
  CHECK(initial.added == 4);
  CHECK(initial.invalid == 1);
  CHECK(initial.kept == 0);
  const std::vector roots{r.pack};
  auto files = indexedSamples(r.paths, roots);
  REQUIRE(files.size() == 3);
  auto hits = findSamples(files, {});
  REQUIRE(hits.size() == 2);
  CHECK(files[hits.front()].path == b);
  CHECK(files[hits.front()].category == "hat");
  CHECK(files[hits.back()].info.seconds == .5);
  CHECK(files[hits.back()].info.channels == 1);
  CHECK(fileCurrent(files[hits.back()]));
  labelSample(r.paths, a, true, "  #Dry,   Dry  bpm:120 KEY:F#m   ");
  CHECK(r.scan(roots).kept == 3);
  r.add("Kick 2.wav", 1234, 2);
  CHECK_FALSE(fileCurrent(files[hits.back()]));
  CHECK(r.scan(roots).updated == 1);
  CHECK(r.scan(roots, true).updated == 3);
  fs::remove(a);
  auto report = r.scan(roots);
  CHECK(report.missing == 1);
  CHECK(report.kept == 2);
  CHECK(r.scan(roots).missing == 0);
  files = indexedSamples(r.paths, roots);
  hits = findSamples(files, SampleFilter{.query = "state:missing #dry * key:f#min"});
  REQUIRE(hits.size() == 1);
  CHECK(files[hits[0]].tags == "dry bpm:120 key:f#m");
  CHECK(files[hits[0]].bpm == 120);
  CHECK(files[hits[0]].key == "F#m");
  CHECK(files[hits[0]].info.channels == 2);
  CHECK(findSamples(indexedSamples(r.paths), {}).size() == 2);
  r.add("Kick 2.wav", 400);
  CHECK(r.scan(roots).updated == 1);
  CHECK(findSamples(indexedSamples(r.paths), SampleFilter{.query = "mono * #dry"}).size() == 1);
  CHECK_THROWS(labelSample(r.paths, r.pack / "no.wav", true));
  CHECK_THROWS(labelSample(r.paths, a, std::nullopt, "cat:wrong"));
  CHECK_THROWS(labelSample(r.paths, a, true, "key:XYZ"));
  labelSample(r.paths, a, false);
  CHECK(findSamples(indexedSamples(r.paths), SampleFilter{.query = "-* #dry"}).size() == 1);
  labelSample(r.paths, a, std::nullopt, "");
  CHECK(findSamples(indexedSamples(r.paths), SampleFilter{.query = "#dry"}).empty());
}

TEST_CASE("studio samples: combine hints, numeric ranges, tags and natural order across matching folders") {
  IndexRig r;
  r.add("FX/riser_BPM125_C#min.wav", 3000);
  r.add("Bass/Deep_Eb_99BPM.WAV", 48000, 2);
  r.add("Noise/closedhat3.wav", 2000);
  r.add("Perc/Kick 12.wav", 2050);
  r.add("Perc/Kick 2.wav", 2300);
  auto clip = r.add("BPM/Loud_Loop_115_bpm_Dmin.wav", 2000);
  r.add("Perc/Clap.wav", 1000, 1, 24000);
  r.scan({r.pack});
  labelSample(r.paths, clip, true, "Quiet, #Favorite cat:strings bpm:91 key:Db");
  auto bank = indexedSamples(r.paths);
  auto search = [&](const std::string& query, SampleOrder order = SampleOrder::Name) {
    return findSamples(bank, SampleFilter{.query = query, .order = order});
  };
  REQUIRE(search("kick -hat").size() == 2);
  CHECK(bank[search("kick").front()].name == "Kick 2.wav");
  CHECK(search("cat:hat mono").size() == 1);
  CHECK(search("cat:bass key:eb rate:48000 stereo len:1..").size() == 1);
  CHECK(search("cat:fx key:c#m bpm:120..125").size() == 1);
  CHECK(search("bpm:..124 ext:wav").size() == 2);
  CHECK(search("key:dmin").empty());
  CHECK(search("cat:strings #quiet #favorite -stereo bpm:91 key:db *").size() == 1);
  CHECK(search("cat:strings #qui").empty());
  CHECK(search("mono len:..0.05 -#quiet").size() == 4);
  CHECK(bank[search("", SampleOrder::Tempo).front()].path == clip);
  CHECK(bank[search("", SampleOrder::Tempo).back()].bpm == 0);
  CHECK(bank[search("", SampleOrder::Longest).front()].category == "bass");
  CHECK(bank[search("", SampleOrder::Shortest).front()].category == "clap");
  CHECK_THROWS(search("bpm:90..80"));
  CHECK_THROWS(search("len:inf"));
  CHECK_THROWS(search("state:bogus"));
  CHECK_THROWS(search("key:nope"));
  for (int i = 0; i <= static_cast<int>(SampleOrder::Folder); ++i) {
    SampleFilter f;
    f.query = "mono";
    f.order = static_cast<SampleOrder>(i);
    auto ordering = sampleOrdering(bank, f.order);
    CHECK(findSamples(bank, f, ordering) == findSamples(bank, f));
    ordering.front() = -1;
    CHECK_THROWS(findSamples(bank, f, ordering));
  }
  CHECK_THROWS(normalizeSampleTags("bpm:123 bpm:100"));
  CHECK_THROWS(normalizeSampleTags("x\ny"));
}

TEST_CASE("studio samples: cancellation, missing mount recovery and simultaneous tagging never discard scan metadata") {
  IndexRig r;
  auto file = r.add("a.wav");
  const std::vector roots{r.pack};
  r.scan(roots);
  labelSample(r.paths, file, true, "preserve");
  const auto outside = r.root / "moved";
  fs::rename(r.pack, outside);
  ScanProgress aborted;
  aborted.cancel = true;
  CHECK(scanSamples(r.paths, roots, aborted).cancelled);
  REQUIRE(indexedSamples(r.paths).size() == 1);
  CHECK(indexedSamples(r.paths).front().available);
  auto offline = r.scan(roots);
  CHECK(offline.missing == 1);
  CHECK(offline.skipped == 1);
  fs::rename(outside, r.pack);
  CHECK(r.scan(roots).updated == 1);
  auto writer = std::async(std::launch::async, [&] {
    for (int i = 1; i <= 15; ++i) labelSample(r.paths, file, std::nullopt, "note" + std::to_string(i));
  });
  for (int i = 0; i < 15; ++i) CHECK(r.scan(roots, true).updated == 1);
  writer.get();
  auto items = indexedSamples(r.paths);
  REQUIRE(items.size() == 1);
  CHECK(items.front().tags == "note15");
  CHECK(items.front().starred);
  CHECK(items.front().available);
  CHECK(fileCurrent(items.front()));
}

TEST_CASE("studio samples: edge cases are classified without reading a waveform") {
  SampleEntry e;
  e.path = "/library/Cymbals/Crash_142BPM.wav";
  e.info = {true, 901, 44100, 2};
  describeSample(e);
  CHECK(e.category == "cymbal");
  CHECK(e.bpm == 142);
  CHECK(e.status() == "long");
  e.info.seconds = 0;
  CHECK(e.status() == "invalid");
  e.info.seconds = 900;
  CHECK(e.status() == "ready");
  e.available = false;
  CHECK(e.status() == "missing");
  CHECK(sampleCategories().size() == 18);
  CHECK(sampleSortName(SampleOrder::Shortest) == "shortest");
}
