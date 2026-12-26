#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <random>
#include <thread>

#include "audio/wav.h"
#include "project/session.h"
#include "studio/bounce.h"
#include "studio/reference.h"

namespace {
using namespace ion;
namespace fs = std::filesystem;

std::shared_ptr<Comparison> calibration() {
  auto pair = std::make_shared<Comparison>();
  pair->side[0].loudness = -20;
  pair->side[1].loudness = -14;
  pair->side[0].stereo.resize(4096);
  pair->side[1].stereo.resize(4096);
  for (int i = 0; i < 2048; ++i) {
    pair->side[0].stereo[2 * i] = .2f;
    pair->side[1].stereo[2 * i + 1] = .4f;
  }
  return pair;
}
struct Rig {
  fs::path root = fs::temp_directory_path() / ("ion-references-" + std::to_string(std::random_device{}()));
  fs::path renderer = fs::read_symlink("/proc/self/exe").parent_path().parent_path() / "ion-song";
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  std::string error;
  Rig() {
    fs::create_directories(root);
    s.setBackground(true);
    s.newProject("Reference");
  }
  ~Rig() { fs::remove_all(root); }
  void impulses() {
    wav::Audio data;
    data.samples.resize(2 * kSampleRate);
    for (std::size_t i = 2048; i < data.samples.size(); i += 2048) data.samples[i] = data.samples[i + 1] = .2f;
    auto file = root / "meter impulse.wav";
    REQUIRE(wav::write(file, data, error));
    auto song = s.song();
    song.patterns[0].clips.push_back({file.string(), 0, 0, 16});
    REQUIRE(s.setSong(song, "Meter", error));
  }
};

TEST_CASE("studio comparison: switch, match, rewind, stop and reclaim off the callback") {
  auto pair = calibration();
  ComparisonPlayer player;
  std::weak_ptr<const Comparison> weak = pair;
  CHECK(pair->frames() == 2048);
  CHECK(pair->measurable());
  CHECK(pair->matchGain(0) == 1);
  CHECK(pair->matchGain(1) == doctest::Approx(.501187f));
  player.play(pair, false, false);
  pair.reset();
  REQUIRE(player.playing());
  float block[1024]{};
  player.apply(block, 512);
  CHECK(player.position() == 512);
  CHECK(block[1022] == doctest::Approx(.2));
  CHECK(block[1023] == 0);
  player.select(true);
  player.apply(block, 512);
  CHECK(block[0] == doctest::Approx(.2).epsilon(.005));
  CHECK(block[1022] == 0);
  CHECK(block[1023] == doctest::Approx(.4));
  player.match(true);
  player.apply(block, 512);
  CHECK(block[1023] == doctest::Approx(.4 * .501187));
  player.apply(block, 512);
  CHECK(player.position() == 0);
  CHECK(block[1023] == 0);
  player.apply(block, 300);
  player.rewind();
  player.apply(block, 1);
  CHECK(player.position() == 1);
  CHECK(block[0] == 0);
  CHECK(block[1] == 0);
  player.stop();
  CHECK_FALSE(player.playing());
  std::fill_n(block, 1024, .23f);
  player.apply(block, 512);
  CHECK(player.position() == 0);
  CHECK(block[1022] == .23f);
  CHECK(block[1023] == .23f);
  CHECK_FALSE(weak.expired());
  player.reclaim();
  CHECK(weak.expired());
}

TEST_CASE("studio comparison: unequal durations pad with silence, no gain boost or nonfinite samples") {
  auto pair = calibration();
  pair->side[0].stereo.resize(1024);
  pair->side[0].loudness = -120;
  pair->side[1].stereo[2001] = std::numeric_limits<float>::quiet_NaN();
  CHECK_FALSE(pair->measurable());
  CHECK(pair->matchGain(1) == 1);
  ComparisonPlayer player;
  CHECK_THROWS(player.play(nullptr, false, true));
  CHECK_THROWS(player.play(std::make_shared<Comparison>(), false, true));
  float block[2400]{};
  player.play(pair, false, true);
  player.apply(block, 1200);
  CHECK(block[800] == doctest::Approx(.2));
  CHECK(block[1200] == 0);
  player.play(pair, true, true);
  player.apply(block, 1200);
  CHECK(block[2001] == 0);
  CHECK(block[2101] == doctest::Approx(.4));
  player.stop();
  player.apply(block, 1200);
  player.reclaim();
  CHECK(pair.use_count() == 1);
  pair->side[1].stereo.push_back(0);
  CHECK_THROWS(player.play(pair, false, true));
}

TEST_CASE("studio comparison: a switch at the same frame is independent of callback size") {
  auto pair = calibration();
  auto run = [&](int size) {
    ComparisonPlayer p;
    p.play(pair, true, false);
    std::vector<float> data(8192, .1f);
    int pos = 0;
    auto to = [&](int end) {
      while (pos < end) {
        auto n = std::min(end - pos, size);
        p.apply(data.data() + 2 * pos, n);
        pos += n;
      }
    };
    to(365);
    p.select(false);
    to(1021);
    p.match(true);
    to(1231);
    p.select(true);
    to(2201);
    p.rewind();
    to(3711);
    p.stop();
    to(4096);
    return data;
  };
  CHECK(run(3) == run(2048));
}

TEST_CASE("studio comparison: the reference reaches output without entering the program meter or stems") {
  Rig r;
  auto pair = calibration();
  auto& monitor = r.module->monitor();
  monitor.comparison().play(pair, false, false);
  monitor.select(Listen::Mono);
  std::array<float, 1024> block{};
  for (int i = 0; i < 48; ++i) r.module->process(block.data(), 512);
  CHECK(block[600] == doctest::Approx(.1));
  CHECK(block[601] == doctest::Approx(.1));
  std::array<float, 2 * kBlockSize> tap{};
  r.module->copyStem(0, tap.data());
  CHECK(std::all_of(tap.begin(), tap.end(), [](float v) { return v == 0; }));
  monitor.comparison().stop();
  r.module->process(block.data(), 512);
  CHECK(block[1000] == 0);
  CHECK(block[1001] == 0);
}

TEST_CASE("studio comparison: concurrent starts and fast cancellations hand every reference back") {
  auto a = calibration(), b = calibration();
  ComparisonPlayer p;
  std::atomic<bool> done{false};
  std::atomic<int> blocks{0};
  std::thread listener([&] {
    float block[256]{};
    while (!done.load()) {
      p.apply(block, 128);
      ++blocks;
    }
    p.apply(block, 128);
    p.apply(block, 128);
  });
  while (!blocks.load()) std::this_thread::yield();
  for (int i = 0; i < 10000; ++i) {
    p.play(i % 2 ? a : b, i % 2, i % 3);
    if (i % 4 == 0) p.stop();
    if (i % 3 == 0) p.rewind();
    p.select(i % 5);
    if (i % 7 == 0) p.reclaim();
  }
  p.stop();
  done = true;
  listener.join();
  p.reclaim();
  CHECK(a.use_count() == 1);
  CHECK(b.use_count() == 1);
}

TEST_CASE("studio comparison: two isolated versions match the float mix with lookahead compensated") {
  Rig r;
  r.impulses();
  const auto before = r.s.toJson();
  r.s.setParam({0, kFader}, -6);
  auto after = r.s.toJson();
  std::atomic<bool> cancel{false};
  auto pair = renderComparison(r.renderer, r.s.name(), before, after, {0, 1}, cancel);
  REQUIRE(pair->frames() == 96000);
  CHECK(pair->side[0].from == 0);
  CHECK(pair->side[1].end == 16);
  CHECK(pair->side[1].peak > 0);
  CHECK(pair->side[1].peak / pair->side[0].peak == doctest::Approx(.501187).epsilon(.001));
  CHECK(pair->measurable());
  CHECK(pair->matchGain(0) == doctest::Approx(.501187).epsilon(.001));
  CHECK(pair->matchGain(1) == 1.f);
  CHECK_FALSE(fs::exists(r.s.paths().projectFile(r.s.name())));
  BounceOptions opts;
  opts.output = r.root / "comparison.wav";
  opts.bits = 32;
  opts.end = 16;
  opts.tail = 0;
  auto measurement = bounce(*r.module, r.s, opts);
  CHECK(measurement.integrated == pair->side[1].loudness);
  wav::Audio output;
  REQUIRE(wav::read(opts.output, output, r.error));
  CHECK(output.samples == pair->side[1].stereo);
  cancel = true;
  CHECK_THROWS(renderComparison(r.renderer, r.s.name(), before, after, {0, 1}, cancel));
  cancel = false;
  CHECK_THROWS(renderComparison(r.renderer, r.s.name(), "{}", after, {-1, 1}, cancel));
  CHECK_THROWS(renderComparison(r.renderer, r.s.name(), "[", after, {0, 1}, cancel));
  CHECK_THROWS(renderComparison(r.renderer, r.s.name(), before, after, {64, 1}, cancel));
  CHECK_THROWS(renderComparison(r.renderer, r.s.name(), before, after, {0, 1, 0}, cancel));
  CHECK_THROWS(renderComparison(r.root / "missing", r.s.name(), before, after, {0, 1}, cancel));
}

TEST_CASE("studio comparison: slow tempo clips to at most thirty seconds on a whole row") {
  Rig r;
  Song slow;
  slow.bpm = 20;
  slow.rowsPerBeat = 1;
  slow.beatsPerBar = 16;
  REQUIRE(r.s.setSong(slow, "Clock", r.error));
  auto clip = makeReference(*r.module, r.s, {3, 8});
  CHECK(clip.from == 3);
  CHECK(clip.end == 13);
  CHECK(clip.frames() == 30 * kSampleRate);
}
}  // namespace
