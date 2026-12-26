#include <doctest.h>
#include <samplerate.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>
#include <thread>

#include "audio/stream_take.h"
#include "audio/wav.h"
#include "audio/wave_writer.h"
#include "project/session.h"
#include "studio/clip_edit.h"
#include "studio/timing.h"
#include "ui/app.h"

using namespace ion;
namespace {
namespace fs = std::filesystem;
struct Scratch {
  fs::path path = fs::temp_directory_path() / ("ion-stream-" + std::to_string(std::random_device{}()));
  Scratch() { fs::create_directories(path); }
  ~Scratch() { fs::remove_all(path); }
};
struct PunchRig {
  Scratch root;
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session session{*module, Paths::under(root.path), config};
  std::string error;
  Song song;
  std::unique_ptr<Timeline> grid;
  int64_t first = 0, end = 0;
  Punch setup{3, 9, 1, 1, true};
  PunchRig() {
    session.newProject("Punch");
    song = session.song();
    song.patterns.front().rows = 4;
    song.order[0].repeat = 2;
    song.order.push_back({"01", "change", 1, 0, 94.75});
    song.swing = .23;
    grid = compileTiming(song);
    first = grid->frameAt(setup.first);
    end = grid->frameAt(setup.end);
    const auto file = root.path / "probe.wav";
    wav::Audio probe;
    probe.samples.resize(2 * grid->duration());
    for (auto frame : {first - 1, first, end - 1, end}) probe.samples[2 * frame] = .375f;
    for (auto frame : {first + 73, end - 78}) probe.samples[2 * frame + 1] = -.25f;
    REQUIRE(wav::write(file, probe, error));
    Clip source{file.string(), 0, 0, 12};
    source.fadeIn = source.fadeOut = 0;
    song.clips.push_back(source);
    song.clips.push_back({file.string(), 1, 1, 9});
    song.patterns[0].clips.push_back({file.string(), 1, 1, 2});
    REQUIRE(session.setSong(song, "Source", error));
    session.commitEdit();
    REQUIRE(session.waitForSamples());
    auto& rec = session.recSetup();
    rec.source = RecSource::Tracks;
    rec.tracks = 1;
    rec.tap = RecTap::Pre;
    rec.muteSources = true;
    session.commitEdit();
  }
  void process(int64_t frames) {
    std::array<float, 512> out{};
    while (frames > 0) {
      const auto block = std::min<int64_t>(frames, 256);
      module->process(out.data(), static_cast<std::size_t>(block));
      frames -= block;
    }
    session.tick();
  }
  int staged() const {
    int result = 0;
    for (auto& f : fs::directory_iterator(session.recordingsDir()))
      if (f.path().filename().string().starts_with(".ion.writing")) ++result;
    return result;
  }
  auto snapshot(std::vector<std::string> keys) {
    return ui::snapshot(session, *module, ui::ScreenId::Rec, 92, 25, false, false, 1, keys);
  }
};
}  // namespace

TEST_CASE("studio punch: range preview and recording use identical swung boundaries across tempos") {
  PunchRig r;
  auto& s = r.session;
  REQUIRE_MESSAGE(s.armPunch(r.setup, r.error), r.error);
  REQUIRE(s.take());
  CHECK(s.take()->left.empty());
  CHECK(s.take()->right.empty());
  CHECK(s.take()->leadFrames == r.first);
  CHECK(s.take()->capacity == r.end - r.first);
  r.process(512);
  CHECK(r.staged() == 1);
  CHECK(s.recordings().empty());
  CHECK(s.take()->frames.load() == 0);
  r.process(r.first);
  REQUIRE(s.take());
  CHECK(s.take()->frames.load() > 0);
  CHECK(s.take()->stream->peak(0) == doctest::Approx(.375f));
  r.process(r.end - r.first + 512);
  CHECK_FALSE(s.take());
  REQUIRE_MESSAGE(s.song().clips.size() == 4, s.takeMessage());
  CHECK(s.song().patterns == r.song.patterns);
  CHECK(s.song().clips.front() == r.song.clips.front());
  CHECK(s.song().clips[1].row == 1);
  CHECK(s.song().clips[1].length == 2);
  CHECK(s.song().clips[1].trimOut == 7);
  CHECK(s.song().clips[2].row == 9);
  CHECK(s.song().clips[2].length == 1);
  CHECK(s.song().clips[2].trimIn == 8);
  auto c = s.song().clips.back();
  CHECK(c.row == 3);
  CHECK(c.length == 6);
  CHECK(c.track == 1);
  CHECK(r.staged() == 0);
  REQUIRE(s.waitForSamples());
  auto sample = s.clipSample(c.file);
  REQUIRE(sample);
  const auto n = r.end - r.first;
  CHECK(sample->frames == n);
  CHECK(sample->channel(0)[0] == doctest::Approx(.375));
  CHECK(sample->channel(0)[n - 1] == doctest::Approx(.375));
  CHECK(sample->channel(1)[73] == doctest::Approx(-.25));
  CHECK(sample->channel(1)[n - 78] == doctest::Approx(-.25));
  auto saved = s.song();
  s.commitEdit();
  CHECK(s.undo() == "Punch recording");
  CHECK(s.song() == r.song);
  CHECK(s.redo() == "Punch recording");
  CHECK(s.song() == saved);
  auto wave = s.paths().projectDir(s.name()) / c.file;
  auto side = wave;
  side.replace_extension(".json");
  auto meta = nlohmann::json::parse(std::ifstream(side));
  CHECK(meta["punch"]["from"] == 3);
  CHECK(meta["punch"]["complete"] == true);
  CHECK(meta["frames"] == n);
}

TEST_CASE("studio punch: stops, dropped input and cancellations never overwrite a prior take") {
  PunchRig r;
  auto& s = r.session;
  const auto before = s.song();
  SUBCASE("Stop during lead-in") {
    REQUIRE(s.armPunch(r.setup, r.error));
    r.process(512);
    s.stopTake();
    r.process(512);
    CHECK(s.recordings().empty());
  }
  SUBCASE("Discard active take") {
    REQUIRE(s.armPunch(r.setup, r.error));
    r.process(r.first + 2048);
    s.cancelTake();
    r.process(512);
    CHECK(s.recordings().empty());
  }
  SUBCASE("Early stop keeps a shortened WAV with final header") {
    r.setup.leadBars = 0;
    REQUIRE(s.armPunch(r.setup, r.error));
    r.process(3392);
    s.stopTake();
    r.process(256);
    REQUIRE(s.recordings().size() == 1);
    CHECK(s.recordings().front().seconds == doctest::Approx(3392. / 48000));
    CHECK(s.takeMessage().find("stopped early") != std::string::npos);
  }
  SUBCASE("No input frames") {
    s.recSetup().source = RecSource::Input;
    REQUIRE(s.armPunch(r.setup, r.error));
    r.process(r.end + 8192);
    REQUIRE(s.recordings().size() == 1);
    CHECK(s.takeMessage().find("Input gaps") != std::string::npos);
  }
  SUBCASE("Hard stop") {
    REQUIRE(s.armPunch(r.setup, r.error));
    r.process(r.first + 2261);
    s.stop();
    r.process(512);
    CHECK(s.recordings().size() == 1);
  }
  CHECK_FALSE(s.take());
  CHECK(s.song() == before);
  CHECK(r.staged() == 0);
}

TEST_CASE("studio punch: guards, cue recall and track selection with the terminal") {
  PunchRig r;
  auto& s = r.session;
  CHECK_FALSE(s.armPunch({-1, 4, 0}, r.error));
  CHECK_FALSE(s.armPunch({1, 1, 0}, r.error));
  CHECK_FALSE(s.armPunch({1, 13, 0}, r.error));
  CHECK_FALSE(s.armPunch({1, 4, 8}, r.error));
  CHECK_FALSE(s.armPunch({1, 4, 1, 9}, r.error));
  s.followClock(true);
  CHECK_FALSE(s.armPunch(r.setup, r.error));
  s.followClock(false);
  auto song = r.song;
  song.cues.push_back({"cue", "Test range", "marker", 3, 9, 1});
  REQUIRE(s.setSong(song, "cue", r.error));
  auto ui = r.snapshot({"P", "]", "4"});
  CHECK(ui.find("PUNCH IN") != std::string::npos);
  CHECK(ui.find("T4") != std::string::npos);
  CHECK(ui.find("9 excl.") != std::string::npos);
  CHECK(ui.find("6 rows") != std::string::npos);
  r.snapshot({"P", "]", "4", "r"});
  REQUIRE(s.take());
  CHECK(s.take()->punch.first == 3);
  CHECK(s.take()->punch.track == 3);
  r.process(r.end + 512);
  REQUIRE(s.song().clips.size() == 3);
  CHECK(s.song().clips.back().track == 3);
  CHECK(s.song().clips.back().length == 6);
}

TEST_CASE(
    "studio punch: bounded stereo writer wraps its queue, publishes a short take and rejects over-capacity input") {
  Scratch tmp;
  const auto path = tmp.path / "stream.wav";
  const int total = 5 * static_cast<int>(StreamTake::capacity) + 89;
  StreamTake writer(path, total + 1000);
  std::array<float, 1021> left{}, right{};
  CHECK_FALSE(writer.push(nullptr, nullptr, StreamTake::capacity + 1));
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < total;) {
    const int frames = std::min(total - i, static_cast<int>(left.size()));
    for (int j = 0; j < frames; ++j) {
      left[j] = (i + j) % 2129 == 0 ? .875f : 0;
      right[j] = (i + j) % 9923 == 0 ? -.125f : 0;
    }
    while (writer.pending() > static_cast<int64_t>(StreamTake::capacity) - frames) {
      REQUIRE_FALSE(writer.failed());
      REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(writer.push(left.data(), right.data(), frames));
    i += frames;
  }
  CHECK_FALSE(fs::exists(path));
  auto& wav = writer.finish(total);
  REQUIRE(wav.publishAs(path));
  wav.commit();
  CHECK(writer.pending() == 0);
  std::string error;
  auto smp = SampleLoader::loadNow(path, error);
  REQUIRE_MESSAGE(smp, error);
  CHECK(smp->frames == total);
  CHECK(smp->sourceBits == 0);
  for (int i = 0; i < total; i += 2129) CHECK(smp->channel(0)[i] == .875f);
  for (int i = 0; i < total; i += 9923) CHECK(smp->channel(1)[i] == -.125f);
}

TEST_CASE("studio samples: block conversion matches the whole-file resampler across rates, channel counts and tails") {
  Scratch root;
  const auto path = root.path / "fixture.wav";
  for (const auto rate : {8000, 32000, 44100, 48000, 88200, 96000, 192000}) {
    CAPTURE(rate);
    wav::Audio a;
    a.sampleRate = rate;
    a.channels = 4;
    const int frames = rate == 8000 ? 21844 : rate == 96000 ? 65536 : 49183;
    a.samples.resize(frames * a.channels);
    std::vector<float> input(2 * frames);
    for (int i = 0; i < frames; ++i) {
      a.samples[4 * i] = input[2 * i] = i % 373 == 0 ? .5f : 0.f;
      a.samples[4 * i + 1] = input[2 * i + 1] = (i % 641 == 0 || i == frames - 1) ? -.125f : 0.f;
      a.samples[4 * i + 2] = 1.f;
      a.samples[4 * i + 3] = -1.f;
    }
    std::string error;
    REQUIRE(wav::write(path, a, error));
    auto sample = SampleLoader::loadNow(path, error);
    REQUIRE_MESSAGE(sample, error);
    CHECK(sample->sourceChannels == 4);
    CHECK(sample->channels == 2);
    std::vector<float> reference;
    if (rate == 48000)
      reference = input;
    else {
      SRC_DATA data{};
      data.data_in = input.data();
      data.input_frames = frames;
      data.src_ratio = 48000. / rate;
      data.output_frames = static_cast<long>(std::ceil(data.src_ratio * frames)) + 16;
      reference.resize(data.output_frames * 2);
      data.data_out = reference.data();
      REQUIRE(src_simple(&data, SRC_SINC_MEDIUM_QUALITY, 2) == 0);
      reference.resize(data.output_frames_gen * 2);
    }
    REQUIRE(sample->frames == static_cast<int64_t>(reference.size() / 2));
    float worst = 0;
    for (int ch = 0; ch < 2; ++ch) {
      for (int64_t i = 0; i < sample->frames; ++i)
        worst = std::max(worst, std::abs(reference[2 * i + ch] - sample->channel(ch)[i]));
      for (int i = 0; i < Sample::kGuard; ++i) {
        CHECK(sample->channel(ch)[-1 - i] == 0.f);
        CHECK(sample->channel(ch)[sample->frames + i] == 0.f);
      }
    }
    CHECK(worst < 1e-6f);
  }
}

TEST_CASE("studio punch: PipeWire delay is excluded at both ends, including partial final blocks") {
  PunchRig r;
  auto& s = r.session;
  s.recSetup().source = RecSource::Input;
  const auto gen = r.module->primeInput(kBlockSize);
  std::array<float, 2 * kBlockSize> packet{}, mixed{};
  r.module->process(mixed.data(), kBlockSize);
  for (int i = 0; i < 3; ++i) {
    r.module->pushInput(packet.data(), kBlockSize);
    r.module->process(mixed.data(), kBlockSize);
  }
  REQUIRE(r.module->inputReady(gen));
  REQUIRE(s.armPunch(r.setup, r.error));
  for (int64_t frame = 0; frame < r.end + 5 * static_cast<int64_t>(kBlockSize); frame += kBlockSize) {
    packet.fill(0);
    for (int64_t marker : {r.first - 1, r.first, r.end - 1, r.end}) {
      if (frame <= marker && marker - frame < static_cast<int64_t>(kBlockSize)) packet[(marker - frame) * 2] = .5f;
    }
    r.module->pushInput(packet.data(), kBlockSize);
    r.module->process(mixed.data(), kBlockSize);
  }
  s.tick();
  REQUIRE_FALSE(s.take());
  REQUIRE_MESSAGE(s.song().clips.size() == 4, s.takeMessage());
  REQUIRE(s.waitForSamples());
  auto sample = s.clipSample(s.song().clips.back().file);
  REQUIRE(sample);
  CHECK(sample->frames == r.end - r.first);
  CHECK(sample->channel(0)[0] == .5f);
  CHECK(sample->channel(0)[sample->frames - 1] == .5f);
  CHECK(std::count(sample->channel(0), sample->channel(0) + sample->frames, .5f) == 2);
}
