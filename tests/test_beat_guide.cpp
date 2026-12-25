#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <random>
#include <thread>

#include "audio/wav.h"
#include "project/session.h"
#include "studio/bounce.h"

namespace {
using namespace ion;
namespace fs = std::filesystem;
struct TimedRig {
  fs::path root = fs::temp_directory_path() / ("ion-count-" + std::to_string(std::random_device{}()));
  Config config;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  Session session{*m, Paths::under(root), config};
  BeatGuide& guide = m->beatGuide();
  const PlayStatus& tr = m->transport();
  std::string error;
  Song song;
  int64_t done = 0;
  std::vector<int64_t> hits;
  std::vector<float> levels;
  TimedRig() {
    fs::create_directories(root);
    session.newProject("Count");
    song = session.song();
    song.patterns[0].rows = 16;
    ClickSample impulse{{1}, 1};
    guide.sound(impulse);
    config.guide.mode = 3;
    config.guide.countBars = 1;
  }
  void setup() {
    guide.configure(config.guide);
    REQUIRE_MESSAGE(session.setSong(song, "Meter", error), error);
    session.commitEdit();
    session.tick();
  }
  void run(int64_t count) {
    while (count > 0) {
      const auto n = std::min<int64_t>(count, 257);
      std::array<float, 514> block{};
      m->process(block.data(), static_cast<std::size_t>(n), 2'000'000'000LL + done * 1'000'000'000LL / kSampleRate);
      for (int i = 0; i < n; ++i) {
        if (!block[2 * i]) continue;
        REQUIRE(block[2 * i] == block[2 * i + 1]);
        hits.push_back(done + i);
        levels.push_back(block[2 * i]);
      }
      count -= n;
      done += n;
    }
  }
  void input(MidiMessage message, int64_t frame) { REQUIRE(m->pushMidi({message, MidiEvent::Timing::Frame, frame})); }
  ~TimedRig() { fs::remove_all(root); }
};
TEST_CASE("studio timing: count bounds MIDI, click, metering and transport at non-aligned audio frames") {
  TimedRig r;
  r.song.beatsPerBar = 3;
  r.song.bpm = 139.35;
  r.song.midiOut.clock = ClockSend::Transport;
  r.config.guide.division = 3;
  r.setup();
  const auto duration = std::llround(3 * 60. * kSampleRate / r.song.bpm);
  REQUIRE(duration % kBlockSize != 0);
  r.m->midiOutput().arm();
  auto token = r.session.captureInput(true);
  r.session.play();
  r.input({0x90, 60, 74}, 180);
  r.input({0x80, 60, 0}, duration - 1);
  r.input({0x90, 60, 88}, duration);
  r.input({0x80, 60, 0}, duration + 1);
  r.run(1024);
  CHECK(r.tr.countLeft.load() == 3);
  CHECK(r.tr.playing.load());
  CHECK(r.tr.frame.load() == 0);
  CHECK_FALSE(r.m->popInput());
  CHECK_FALSE(r.m->midiOutput().pop());
  r.run(duration - 2048);
  CHECK(r.tr.countLeft.load() == 1);
  CHECK_FALSE(r.m->popInput());
  CHECK_FALSE(r.m->midiOutput().pop());
  r.run(1400);
  CHECK(r.tr.countLeft.load() == 0);
  CHECK(r.tr.frame.load() > 0);
  CHECK(r.tr.loops.load() == 0);
  REQUIRE(r.hits.size() == 10);
  for (int i = 0; i <= 9; ++i) {
    const auto at = duration + std::llround((i - 9) * 60. * kSampleRate / (3 * r.song.bpm));
    CHECK(r.hits[i] == at + Limiter::kLookahead);
    const auto gain = std::pow(10.f, (i % 9 == 0 ? -12.f : -18.f) / 20.f) * (i % 3 == 0 ? 1 : .5);
    CHECK(r.levels[i] == doctest::Approx(gain));
  }
  auto note = r.m->popInput();
  REQUIRE(note);
  CHECK(note->token == token);
  CHECK(note->msg.data2 == 88);
  CHECK(note->row == 0);
  CHECK(note->frame == duration);
  auto release = r.m->popInput();
  REQUIRE(release);
  CHECK(release->frame == duration + 1);
  CHECK_FALSE(r.m->popInput());
  auto start = r.m->midiOutput().pop();
  REQUIRE(start);
  CHECK(start->message.status == 0xfa);
  CHECK(start->frame == duration);
  auto pulse = r.m->midiOutput().pop();
  REQUIRE(pulse);
  CHECK(pulse->message.status == 0xf8);
  CHECK(pulse->frame == duration);
  CHECK(r.m->status().master.peakLeft.load() == 0);
}
TEST_CASE("studio timing: armed option, pattern wraps, silent mode, count cancellation and external clock") {
  TimedRig r;
  SUBCASE("Normal playback skips a record-only lead") {
    r.setup();
    r.session.play({0, LoopMode::Pattern});
    r.run(96000 + 256);
    CHECK(r.tr.countLeft.load() == 0);
    CHECK(r.tr.loops.load() == 1);
    CHECK(r.hits == std::vector<int64_t>{48, 24048, 48048, 72048, 96048});
  }
  SUBCASE("A cursor between beats keeps the destination clock phase") {
    r.song.order.push_back({"01", "Faster", 1, 0, 240});
    r.config.guide.countAll = true;
    r.setup();
    r.session.play({18, LoopMode::Once});
    r.run(64);
    CHECK(r.tr.global.load() == 18);
    CHECK(r.tr.countLeft.load() == 4);
    r.run(56000);
    CHECK(r.tr.countLeft.load() == 0);
    CHECK(r.hits == std::vector<int64_t>{6048, 18048, 30048, 42048, 54048});
    CHECK(r.guide.pulses() == 5);
  }
  SUBCASE("Silent count bypasses a preview and cancels without an input echo") {
    r.config.guide.mode = 0;
    r.config.guide.countBars = 4;
    r.config.guide.countAll = true;
    r.setup();
    r.session.captureInput(true);
    r.session.play();
    r.run(128);
    CHECK(r.tr.countLeft.load() == 16);
    r.session.stop();
    r.run(128);
    CHECK_FALSE(r.tr.playing.load());
    CHECK(r.tr.countLeft.load() == 0);
    CHECK_FALSE(r.m->popInput());
    CHECK(r.hits.empty());
    r.session.previewSong(r.song, {});
    r.run(128);
    CHECK(r.tr.countLeft.load() == 0);
    CHECK(r.tr.preview.load());
    CHECK(r.tr.frame.load() > 0);
  }
  SUBCASE("A recording count is a separate region before the first pass") {
    r.config.guide.mode = 2;
    r.setup();
    r.session.recSetup().source = RecSource::Master;
    REQUIRE_MESSAGE(r.session.armPasses(0, 4, 1, 2, 1, r.error), r.error);
    r.run(128);
    const auto* t = r.session.take();
    REQUIRE(t);
    CHECK(t->startFrame == 96000 + 24000);
    CHECK(t->frames.load() == 0);
    r.run(168000);
    REQUIRE(t->frames.load() == 48000);
    CHECK(t->state.load() == Take::State::Done);
    CHECK(std::all_of(t->left.begin(), t->left.end(), [](float x) { return x == 0; }));
    CHECK(std::all_of(t->right.begin(), t->right.end(), [](float x) { return x == 0; }));
    CHECK(r.hits.size() == 7);
  }
  SUBCASE("Follow starts on the first clock and follows absolute incoming beats") {
    r.config.guide.countAll = true;
    r.setup();
    r.session.followClock(true);
    r.input({0xfa}, 0);
    for (int k = 0; k < 50; ++k) r.input({0xf8}, 17 + k * 1031);
    r.run(53000);
    CHECK(r.tr.external.load());
    CHECK(r.tr.playing.load());
    CHECK(r.tr.countLeft.load() == 0);
    CHECK(r.hits == std::vector<int64_t>{65, 65 + 24 * 1031, 65 + 48 * 1031});
  }
  SUBCASE("Offline mixdown has neither count nor clicks even with the guide configured") {
    r.config.guide.countAll = true;
    r.setup();
    BounceOptions opts;
    opts.analyze = true;
    opts.tail = 0;
    std::vector<float> samples;
    auto report = bounce(*r.m, r.session, opts, &samples);
    CHECK(report.frames == 96000);
    CHECK(samples.size() == 192000);
    CHECK(std::all_of(samples.begin(), samples.end(), [](float x) { return x == 0; }));
    CHECK(r.guide.pulses() == 0);
  }
}
TEST_CASE("studio timing: local click decode, configuration and concurrent replacement") {
  TimedRig r;
  auto stock = loadClick();
  CHECK(stock.length == 4096);
  CHECK(stock.samples[4095] == 0);
  auto path = r.root / "short.wav";
  wav::Audio wave;
  wave.samples.resize(96000);
  REQUIRE(wav::write(path, wave, r.error));
  CHECK_THROWS(loadClick(path));
  wave.samples[101] = -.25;
  wave.samples[106] = .1f;
  REQUIRE(wav::write(path, wave, r.error));
  auto click = loadClick(path);
  CHECK(click.length == 5760);
  CHECK(click.samples[0] == -1);
  CHECK(click.samples[3] == 0);
  r.config.guide = {2, -24, 9, 3, 4, true};
  r.config.clickFile = path.string();
  REQUIRE(r.config.save(r.root / "config.toml", r.error));
  std::vector<std::string> warnings;
  const auto cfg = Config::load(r.root / "config.toml", warnings);
  CHECK(warnings.empty());
  CHECK(cfg.guide.mode == 2);
  CHECK(cfg.guide.level == -24);
  CHECK(cfg.guide.accent == 9);
  CHECK(cfg.guide.division == 3);
  CHECK(cfg.guide.countBars == 4);
  CHECK(cfg.guide.countAll);
  CHECK(cfg.clickFile == path.string());
  std::atomic<bool> ready{false};
  std::thread writer([&] {
    while (!ready.load()) std::this_thread::yield();
    for (int i = 0; i < 5000; ++i) {
      r.guide.sound(i % 2 ? stock : click);
      if (i % 100 == 0) r.guide.test();
    }
  });
  ready.store(true);
  bool valid = true;
  for (int i = 0; i < 2500; ++i) {
    std::array<float, 128> audio{};
    r.m->process(audio.data(), 64);
    for (auto v : audio) valid &= std::isfinite(v) && std::abs(v) <= 1.f;
  }
  writer.join();
  CHECK(valid);
}
}  // namespace
