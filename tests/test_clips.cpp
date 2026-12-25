#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "audio/wav.h"
#include "project/session.h"
#include "studio/clip_edit.h"
#include "studio/stretch.h"
#include "studio/timeline.h"
#include "ui/app.h"

using namespace ion;
namespace {
std::shared_ptr<Sample> testSource(int frames) {
  auto sample = std::make_shared<Sample>();
  sample->frames = frames;
  sample->channels = 2;
  sample->data.resize(2 * (frames + 2 * Sample::kGuard));
  for (int i = 0; i < frames; ++i) {
    sample->data[i + Sample::kGuard] = static_cast<float>((i * 71) % 127 - 13) / 128;
    sample->data[frames + i + 3 * Sample::kGuard] = static_cast<float>((i * 13) % 101 - 70) / 128;
  }
  return sample;
}
auto clipPlan(Song s, const std::shared_ptr<Sample>& sample) {
  normalizeSong(s);
  return compileTimeline(s, {}, [&](const std::string&) { return sample; });
}
using Columns = std::array<std::vector<float>, 2>;
Columns output(const Timeline& plan, int block = 127) {
  Columns data;
  for (auto& lane : data) lane.resize(static_cast<std::size_t>(plan.duration()));
  for (int f = 0; f < plan.duration(); f += block) {
    const int n = std::min(block, static_cast<int>(plan.duration()) - f);
    for (const auto& a : plan.regions) a.add(data[0].data() + f, data[1].data() + f, f, n);
  }
  return data;
}
Song clipSong() {
  Song s;
  s.patterns[0].rows = 7;
  s.bpm = 233.27;
  s.rowsPerBeat = 12;
  s.swing = .17;
  s.patterns[0].clips.push_back({"probe.wav", 1, .25, 5.875});
  return s;
}
}  // namespace

TEST_CASE("studio clip: nested splits preserve both channels through held fades, swung fractions and tempo changes") {
  auto s = clipSong();
  s.order.push_back({"01", "", 2, 0, 186.541});
  auto sample = testSource(12345);
  auto& a = s.patterns[0].clips.front();
  a.offset = .00125;
  a.fadeIn = 185;
  a.fadeOut = 91;
  a.gain = -2.25;
  for (auto mode : {ClipMode::Once, ClipMode::Loop, ClipMode::Fit}) {
    for (float pitch : {-7.3f, 0.f, 11.f}) {
      for (bool reverse : {false, true}) {
        CAPTURE(static_cast<int>(mode));
        CAPTURE(pitch);
        CAPTURE(reverse);
        a.mode = mode;
        a.span = mode == ClipMode::Loop ? .037 : 0;
        a.pitch = pitch;
        a.reverse = reverse;
        auto edited = s;
        auto& pat = edited.patterns[0];
        splitClip(pat, 0, 2.731);
        splitClip(pat, 1, 4.7732);
        REQUIRE(pat.clips.size() == 3);
        auto restored = readSong(writeSong(edited));
        CHECK(restored == edited);
        auto before = output(*clipPlan(s, sample), 43);
        auto after = output(*clipPlan(restored, sample), 512);
        if (before != after) FAIL("A cut changed the waveform");
      }
    }
  }
}

TEST_CASE("studio clip: trimmed edges fade and reveal restores the initial source region") {
  auto s = clipSong();
  auto source = testSource(9700);
  auto& p = s.patterns.front();
  auto& a = p.clips.front();
  a.reverse = true;
  const auto pristine = s;
  auto before = clipPlan(s, source);
  trimClip(p, 0, 1.25, 4.25);
  CHECK(a.trimIn == 1.);
  CHECK(a.trimOut == doctest::Approx(1.875));
  auto after = clipPlan(s, source);
  const auto& c = after->regions.front();
  CHECK(c.start == after->frameAt(1.25));
  CHECK(c.end == after->frameAt(4.25));
  CHECK(c.level(static_cast<double>(c.start)) == 0.f);
  CHECK(c.level(static_cast<double>(c.end - 1)) == 0.f);
  const auto f = static_cast<double>(c.start + 500);
  CHECK(c.position(f) == before->regions.front().position(f));
  revealClip(p, 0);
  CHECK(pristine == s);
  duplicateClip(p, 0, 0, 7);
  CHECK(p.clips.back().track == 7);
  CHECK(p.clips.back().row == 0.);
  removeClip(p, 1);
  CHECK(pristine == s);
  CHECK_THROWS_AS(splitClip(p, 0, .25), std::invalid_argument);
  CHECK_THROWS_AS(splitClip(p, 0, 6.125), std::invalid_argument);
  CHECK_THROWS_AS(trimClip(p, 0, 2, 1), std::invalid_argument);
  CHECK_THROWS_AS(trimClip(p, 0, 1, 7), std::invalid_argument);
  CHECK_THROWS_AS(duplicateClip(p, 0, 7, 1), std::invalid_argument);
  CHECK_THROWS_AS(removeClip(p, -1), std::invalid_argument);
  CHECK(pristine == s);
}

TEST_CASE("studio clip: a one-frame loop stays inside its source bounds at different speeds") {
  auto s = clipSong();
  auto sample = testSource(5);
  auto& a = s.patterns.front().clips.front();
  a.fadeIn = a.fadeOut = 0;
  a.mode = ClipMode::Loop;
  a.offset = 2. / 48000;
  a.span = 1. / 48000;
  for (float pitch : {-36.f, -1.f, 0.f, 13.5f, 36.f}) {
    a.pitch = pitch;
    a.reverse = !a.reverse;
    auto plan = clipPlan(s, sample);
    auto data = output(*plan);
    const auto& region = plan->regions.front();
    REQUIRE(region.samples == 1);
    for (int ch = 0; ch < 2; ++ch) {
      CHECK(data[ch][region.start - 1] == 0);
      CHECK(data[ch][region.end] == 0);
      const auto reference = sample->channel(ch)[2];
      for (int64_t n = region.start; n < region.end; ++n)
        if (std::abs(data[ch][n] - reference) > 1e-5f) FAIL("Read outside the chosen loop");
    }
  }
}

TEST_CASE("studio clip: exact playback reads one source frame per frame and Fit spans the selected window") {
  auto s = clipSong();
  auto sample = testSource(12000);
  auto& a = s.patterns.front().clips.front();
  a.fadeIn = a.fadeOut = 0;
  a.offset = .002;
  a.span = .03;
  auto plan = clipPlan(s, sample);
  auto audio = output(*plan);
  const auto& c = plan->regions.front();
  REQUIRE(c.end - c.start == 1440);
  for (int ch = 0; ch < 2; ++ch)
    CHECK(std::equal(audio[ch].begin() + c.start, audio[ch].begin() + c.end, sample->channel(ch) + 96));
  a.mode = ClipMode::Fit;
  a.reverse = true;
  auto fit = clipPlan(s, sample);
  const auto& v = fit->regions.front();
  REQUIRE(v.end == fit->frameAt(a.row + a.length));
  CHECK(v.position(static_cast<double>(v.end - 1)) == 0);
  CHECK(v.speed * static_cast<double>(v.end - v.start) == doctest::Approx(1440.));
  CHECK(v.position(static_cast<double>(v.start)) == doctest::Approx(1440 - v.speed));
  a.offset = 1;
  auto empty = clipPlan(s, sample);
  CHECK(empty->regions.empty());
  CHECK_FALSE(empty->warnings.empty());
}

TEST_CASE("studio clip: low-pass interpolation attenuates Nyquist before pitching up") {
  auto s = clipSong();
  auto sample = testSource(64000);
  auto& a = s.patterns.front().clips.front();
  a.fadeIn = a.fadeOut = 0;
  for (int n = 0; n < sample->frames; ++n) {
    sample->data[n + Sample::kGuard] = n % 2 ? 1.f : -1.f;
    sample->data[sample->frames + n + 3 * Sample::kGuard] = .125f;
  }
  for (float pitch : {2.5f, 12.f, 23.f, 36.f}) {
    a.pitch = pitch;
    auto plan = clipPlan(s, sample);
    auto data = output(*plan);
    const auto& c = plan->regions.front();
    float error = 0, alias = 0;
    for (auto i = c.start + 48; i < c.end - 48; ++i) {
      error = std::max(error, std::abs(data[1][i] - .125f));
      alias = std::max(alias, std::abs(data[0][i]));
    }
    CHECK(error < 1e-6f);
    CHECK(alias < .001f);
  }
}

TEST_CASE("studio clip: semantic checks reject inconsistent trim, source selection and modes") {
  auto doc = writeSong(clipSong());
  auto& clip = doc["patterns"][0]["clips"][0];
  for (const auto* name : {"span", "trim_in", "trim_out", "carry_in", "carry_out"}) {
    clip[name] = -1;
    CHECK_THROWS_AS(readSong(doc), std::invalid_argument);
    clip.erase(name);
  }
  clip["mode"] = "bad";
  CHECK_THROWS_AS(readSong(doc), std::invalid_argument);
  clip["mode"] = "loop";
  clip["carry_in"] = 2;
  CHECK_THROWS_AS(readSong(doc), std::invalid_argument);
  clip["trim_in"] = 3;
  CHECK_NOTHROW(readSong(doc));
}

namespace {
struct ClipRig {
  Config cfg;
  std::unique_ptr<Module> m = std::make_unique<Module>();
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("ion-clip-" + std::to_string(std::random_device{}()));
  Session s{*m, Paths::under(path), cfg};
  ClipRig() {
    s.newProject("Scratch");
    std::filesystem::create_directories(path);
    auto file = path / "fixture.wav";
    wav::Audio a;
    a.samples.resize(2 * 48000);
    for (size_t i = 600; i < a.samples.size(); i += 1024) a.samples[i] = .25f;
    a.samples[2 * 1500] = .25f;
    a.samples[2 * 2999] = -.375f;
    std::string error;
    REQUIRE(wav::write(file, a, error));
    auto song = s.song();
    song.patterns[0].rows = 8;
    song.patterns[0].clips.push_back({file.string(), 1, 0, 8});
    REQUIRE(s.setSong(song, "fixture", error));
    s.commitEdit();
    REQUIRE(s.waitForSamples());
  }
  ~ClipRig() { std::filesystem::remove_all(path); }
  const auto& clips() const { return s.song().patterns.front().clips; }
  std::vector<float> run(int frames) {
    std::vector<float> buffer(2 * frames);
    for (int offset = 0; offset < frames; offset += 256)
      m->process(buffer.data() + 2 * offset, static_cast<std::size_t>(std::min(frames - offset, 256)));
    s.tick();
    return buffer;
  }
  std::string keys(const std::vector<std::string>& events) {
    return ui::snapshot(s, *m, ui::ScreenId::Clips, 80, 24, false, false, 1, events);
  }
};
}  // namespace

TEST_CASE("studio clip console: sub-row preview loops at exact sample boundaries even inside a processing block") {
  ClipRig r;
  const auto saved = r.s.song();
  r.run(64);  // Settle the initial fader ramps.
  constexpr int delay = Limiter::kLookahead;
  auto frame = r.keys({"Q", "k", "z", "k", "o"});
  CHECK(frame.find("0.25 → 0.5") != std::string::npos);
  const auto& tr = r.m->transport();
  // The status describes the end of the last synthesized 64-frame block.
  // Check exact cut positions on the emitted stream, including partial reads.
  auto first = r.run(1499 + delay);
  CHECK(tr.preview.load());
  CHECK(tr.playing.load());
  CHECK(first[2 * delay] == doctest::Approx(.25f));
  auto seam = r.run(2);
  CHECK(seam[0] == doctest::Approx(-.375f));
  CHECK(seam[2] == doctest::Approx(.25f));
  CHECK(tr.loops.load() == 1);
  auto more = r.run(3043 - delay);
  CHECK(more[1498 * 2] == doctest::Approx(-.375f));
  CHECK(more[1499 * 2] == doctest::Approx(.25f));
  CHECK(tr.frame.load() == 1544);
  CHECK(tr.loops.load() == 3);
  r.s.stopSongPreview();
  r.run(64);
  r.keys({"Q", "k", "z", "k", "a"});
  r.run(1472);
  CHECK(tr.playing.load());
  auto final = r.run(128);
  CHECK(final[2 * (27 + delay)] == doctest::Approx(-.375f));
  CHECK(final[2 * (28 + delay)] == 0);
  CHECK_FALSE(tr.playing.load());
  CHECK(r.s.song() == saved);
}
TEST_CASE("studio clip console: waveform drag selects a range, cuts are non-destructive and undoable") {
  ClipRig r;
  const auto song = r.s.song();
  auto frame = r.keys({"drag:20,4,59,4", "t"});
  CHECK(frame.find("Trim clip") != std::string::npos);
  REQUIRE(r.clips().size() == 1);
  CHECK(r.clips()[0].row == 2.);
  CHECK(r.clips()[0].length == 4.);
  CHECK(r.clips()[0].trimIn == 2.);
  CHECK(r.clips()[0].trimOut == 2.);
  r.keys({"u"});
  CHECK(r.s.song() == song);
  r.keys({"k", "k", "c"});
  REQUIRE(r.clips().size() == 2);
  CHECK(r.clips()[1].row == 2.);
  CHECK(r.clips()[1].carryIn == 2.);
  CHECK(r.s.undo() == "Split clip");
  CHECK(r.s.song() == song);
  r.keys({"k", "z", "k", "k", "x"});
  REQUIRE(r.clips().size() == 2);
  CHECK(r.clips()[0].length == 1.);
  CHECK(r.clips()[1].row == 3.);
  CHECK(r.clips()[1].length == 5.);
  CHECK(r.s.undo() == "Delete clip");
  CHECK(r.s.song() == song);
  CHECK(std::filesystem::file_size(r.clips().front().file) > 0);
}
TEST_CASE("studio clip console: copy, paste, mode, reverse and source editing") {
  ClipRig r;
  auto frame = r.keys({"f", "r", "k", "z", "k", "y", "K", "V"});
  REQUIRE(r.clips().size() == 2);
  const auto& a = r.clips()[1];
  CHECK(a.mode == ClipMode::Loop);
  CHECK(a.reverse);
  CHECK(a.length == 1);
  CHECK(a.trimIn == 1);
  CHECK(a.row == 6);
  r.keys({"f", "Down", "Down", "Down", "Down", "Down", "Down", "Right"});
  CHECK(r.clips()[0].mode == ClipMode::Fit);
  CHECK(r.clips()[0].span == doctest::Approx(.001));
  CHECK(frame.find("AUDIO CLIPS") != std::string::npos);
}
TEST_CASE("studio clip: erasing a visible selection maintains the hidden source on each side") {
  auto p = clipSong().patterns.front();
  auto initial = p;
  eraseClipRange(p, 0, .25, 2.);
  REQUIRE(p.clips.size() == 1);
  CHECK(p.clips[0].row == 2);
  revealClip(p, 0);
  CHECK(p == initial);
  eraseClipRange(p, 0, 2., 6.125);
  REQUIRE(p.clips.size() == 1);
  CHECK(p.clips[0].length == 1.75);
  revealClip(p, 0);
  CHECK(p == initial);
  eraseClipRange(p, 0, 1., 2.);
  REQUIRE(p.clips.size() == 2);
  CHECK(p.clips[0].carryOut == 0.);
  CHECK(p.clips[1].carryIn == 0.);
  CHECK(p.clips[1].trimIn == 1.75);
  CHECK_THROWS_AS(eraseClipRange(p, 0, 0., 2.), std::invalid_argument);
  eraseClipRange(p, 0, .25, 1.);
  eraseClipRange(p, 0, 2., 6.125);
  CHECK(p.clips.empty());
}

TEST_CASE("studio stretch: identity bypass, two offline engines, cancellation and validation") {
  ClipRig r;
  auto settings = initialStretch(r.clips().front(), 8);
  if (!canStretch()) {
    CHECK_THROWS_AS(planStretch(r.s, 0, 0, settings), std::runtime_error);
    return;
  }
  StretchProgress progress;
  auto plan = planStretch(r.s, 0, 0, settings);
  CHECK(plan.outputFrames == 48000);
  CHECK(plan.inputFrames == 48000);
  CHECK(plan.ratio() == 1);
  auto id = stretchAudio(plan, progress);
  CHECK(id.engine == 0);
  CHECK(id.sample->data == plan.region.sample->data);
  for (bool fine : {true, false}) {
    if (fine && !settings.fine) continue;
    for (double shift : {0., 3.5}) {
      settings.rows = 4.5;
      settings.pitch = shift;
      settings.formants = shift != 0;
      settings.fine = fine;
      auto p = planStretch(r.s, 0, 0, settings);
      auto result = stretchAudio(p, progress);
      REQUIRE(result.sample);
      CHECK(result.engine == (fine ? 3 : 2));
      CHECK(result.sample->frames == 27000);
      CHECK(result.sample->channels == 2);
      CHECK(result.sample->peak > .001);
      CHECK(result.sample->peak < 4);
      CHECK(progress.done.load() == 1);
    }
  }
  progress.cancel = true;
  CHECK_THROWS_AS(stretchAudio(plan, progress), std::runtime_error);
  settings.rows = 9;
  CHECK_THROWS_AS(planStretch(r.s, 0, 0, settings), std::runtime_error);
  settings.rows = 1;
  settings.pitch = 25;
  CHECK_THROWS_AS(planStretch(r.s, 0, 0, settings), std::runtime_error);
  settings.pitch = 0;
  settings.rows = .001;
  CHECK_THROWS_AS(planStretch(r.s, 0, 0, settings), std::runtime_error);
}

TEST_CASE("studio stretch: processing an edited slice keeps mixer gain and fades independent") {
  if (!canStretch()) return;
  ClipRig r;
  auto song = r.s.song();
  auto& p = song.patterns.front();
  auto& a = p.clips[0];
  a.mode = ClipMode::Loop;
  a.span = .125;
  a.reverse = true;
  a.gain = -12;
  a.fadeIn = 20;
  trimClip(p, 0, 2, 6);
  std::string error;
  REQUIRE(r.s.setSong(song, "prepare", error));
  r.s.commitEdit();
  auto settings = initialStretch(a, 8);
  CHECK(settings.visible);
  auto plan = planStretch(r.s, 0, 0, settings);
  REQUIRE(plan.inputFrames == 24000);
  CHECK(plan.outputFrames == 24000);
  CHECK(plan.after.gain == -12);
  CHECK(plan.after.fadeIn == 20);
  CHECK_FALSE(plan.after.reverse);
  StretchProgress progress;
  auto out = stretchAudio(plan, progress);
  CHECK(out.sample->peak == .375f);
  auto directory = r.s.paths().projectDir(r.s.name()) / "samples";
  {
    StretchFile discarded(directory, *out.sample);
    CHECK_FALSE(std::filesystem::exists(directory / discarded.name()));
  }
  CHECK(std::filesystem::is_empty(directory));
  std::filesystem::path final;
  {
    StretchFile file(directory, *out.sample);
    final = directory / file.name();
    CHECK_FALSE(std::filesystem::exists(final));
    applyStretch(r.s, plan, file);
    CHECK(std::filesystem::exists(final));
    CHECK_THROWS_AS(file.publish(), std::runtime_error);
    r.s.commitEdit();
  }
  REQUIRE(r.s.waitForSamples());
  const auto stored = r.s.clipSample(r.clips()[0].file);
  REQUIRE(stored);
  CHECK(stored->data == out.sample->data);
  CHECK(r.s.undo() == "Stretch clip");
  CHECK(r.s.song() == song);
  CHECK(std::filesystem::exists(final));
  CHECK(std::filesystem::exists(a.file));
  CHECK(r.s.redo() == "Stretch clip");
  REQUIRE(r.s.waitForSamples());
  REQUIRE(r.s.clipSample(r.clips()[0].file));
  CHECK(r.s.clipSample(r.clips()[0].file)->data == out.sample->data);
}

TEST_CASE("studio song clips: one absolute region crosses repeated sections and split edits are transparent") {
  auto s = clipSong();
  s.order.push_back({"01", "slower", 2, 0, 168.75});
  s.clips.swap(s.patterns.front().clips);
  auto source = testSource(35101);
  for (auto mode : {ClipMode::Once, ClipMode::Loop, ClipMode::Fit}) {
    for (bool reverse : {false, true}) {
      auto copy = s;
      auto& c = copy.clips.front();
      c.row = 2.75;
      c.length = 17.0625;
      c.pitch = -2;
      c.fadeIn = 185;
      c.fadeOut = 135;
      c.mode = mode;
      c.reverse = reverse;
      if (mode == ClipMode::Loop) c.span = .0375;
      auto plan = clipPlan(copy, source);
      REQUIRE(plan->regions.size() == 1);
      CHECK(plan->regions[0].songClip);
      CHECK(plan->regions[0].start == plan->frameAt(2.75));
      CHECK(plan->regions[0].end == plan->frameAt(19.8125));
      auto before = output(*plan);
      splitClip(copy, 0, 7);
      splitClip(copy, 1, 9.25);
      splitClip(copy, 2, 15.9375);
      REQUIRE(readSong(writeSong(copy)) == copy);
      auto cut = clipPlan(copy, source);
      REQUIRE(cut->songRegions.size() == 4);
      CHECK((output(*cut, 63) == before));
      auto isolated = clipPlan(isolatedClip(copy, -1, copy.clips[2]), source);
      REQUIRE(isolated->regions.size() == 1);
      CHECK(isolated->regions[0].start == plan->frameAt(9.25));
      CHECK(isolated->regions[0].end == plan->frameAt(15.9375));
      CHECK(isolated->regions[0].origin == plan->frameAt(2.75));
    }
  }
}
TEST_CASE("studio song clips: long global offsets survive reveal and bound destructive arrangement edits") {
  Song s;
  s.order[0].repeat = 32;
  s.clips.push_back({"a.wav", 0, 441.5, 1111.5});
  normalizeSong(s);
  splitClip(s, 0, 1100.25);
  CHECK(s.clips[1].trimIn == 658.75);
  revealClip(s, 1);
  CHECK(s.clips[1].length == 1111.5);
  CHECK(s.clips[1].row == 441.5);
  CHECK(s.clips[1].trimIn == 0);
  normalizeSong(s);
  auto doc = writeSong(s);
  CHECK(readSong(doc) == s);
  doc["clips"][1]["row"] = 2048;
  CHECK_THROWS_AS(readSong(doc), std::invalid_argument);
  s.order[0].repeat = 6;
  CHECK_THROWS_AS(normalizeSong(s), std::invalid_argument);
  s.order[0].repeat = 32;
  s.clips.resize(kMaxSongClips, s.clips.front());
  CHECK_NOTHROW(normalizeSong(s));
  CHECK_THROWS_AS(splitClip(s, 0, 500), std::invalid_argument);
  s.clips.push_back(s.clips.front());
  CHECK_THROWS_AS(normalizeSong(s), std::invalid_argument);
}
TEST_CASE(
    "studio song clips: internal seek, hot update and sub-row editor preview start at the correct source offset") {
  ClipRig r;
  auto song = r.s.song();
  auto& pattern = song.patterns.front();
  pattern.rows = 2;
  song.order.front().repeat = 4;
  song.clips.swap(pattern.clips);
  std::string error;
  REQUIRE(r.s.setSong(song, "global clip", error));
  r.s.commitEdit();
  r.run(64);
  r.s.play({6, LoopMode::Once});
  auto first = r.run(512);
  // The probe marks every 512 frames, starting at frame 300. Seek is 36,000.
  constexpr int lead = Limiter::kLookahead;
  int hit = (300 - 36000 % 512 + 512) % 512;
  REQUIRE(hit + lead < 512);
  CHECK(first[2 * (hit + lead)] == doctest::Approx(.25));
  song.clips[0].gain = -6;
  REQUIRE(r.s.setSong(song, "adjust level", error));
  r.s.commitEdit();
  r.s.tick();
  auto changed = r.run(512);
  CHECK(changed[2 * (hit + lead)] == doctest::Approx(.25 * std::pow(10., -.3)));
  r.s.stop();
  r.run(512);
  auto ui = r.keys({"G", "K", "z", "Q", "k", "a"});
  CHECK(ui.find("SONG AUDIO") != std::string::npos);
  auto preview = r.run(512);
  auto mark = (300 - 24000 % 512 + 512) % 512;
  CHECK(preview[2 * (mark + lead)] == doctest::Approx(.25 * std::pow(10., -.3)));
  r.s.stop();
  r.run(512);
  r.keys({"G", "K", "k", "c"});
  REQUIRE(r.s.song().clips.size() == 2);
  CHECK(r.s.song().clips[1].row == 5);
  CHECK(r.s.song().clips[1].trimIn == 5);
  CHECK(r.s.song().patterns[0].clips.empty());
  CHECK(r.s.undo() == "Split clip");
  CHECK(r.s.song() == song);
}
TEST_CASE("studio song clips: recording placement keeps the song position captured when armed") {
  ClipRig r;
  auto song = r.s.song();
  song.order.front().repeat = 3;
  song.clips.swap(song.patterns.front().clips);
  std::string error;
  REQUIRE(r.s.setSong(song, "setup", error));
  r.s.commitEdit();
  auto& rec = r.s.recSetup();
  rec.dest = RecSetup::Dest::SongClip;
  rec.destTrack = 2;
  rec.clipAbsolute = 11;
  rec.clipRow = 3;
  rec.source = RecSource::Tracks;
  rec.tracks = 2;
  rec.muteSources = false;
  rec.bars = 1;
  rec.synced = false;
  REQUIRE(r.s.arm(error));
  r.run(1024);
  r.s.stopTake();
  r.run(256);
  REQUIRE(r.s.song().clips.size() == 2);
  auto done = r.s.song().clips[1];
  CHECK(done.track == 2);
  CHECK(done.row == 11);
  CHECK(done.length == 13);
  CHECK(done.file.starts_with("recordings/"));
  REQUIRE(r.s.waitForSamples());
  REQUIRE(r.s.clipSample(done.file));
  CHECK(r.s.clipSample(done.file)->frames == 1024);
  CHECK(r.s.song().patterns[0].clips.empty());
  CHECK(r.s.toJson().find("song clip") != std::string::npos);
}
