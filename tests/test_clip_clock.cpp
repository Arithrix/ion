#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

#include "engine/module.h"
#include "studio/clip_clock.h"
#include "studio/clip_edit.h"

using namespace ion;
namespace {
using Audio = std::vector<float>;

auto rampSource(int frames) {
  auto sample = std::make_shared<Sample>();
  sample->frames = frames;
  sample->channels = 1;
  sample->data.resize(frames + 2 * Sample::kGuard);
  for (int i = 0; i < frames; ++i)
    sample->data[i + Sample::kGuard] = .1f + .4f * static_cast<float>(i) / static_cast<float>(frames);
  return sample;
}

// Send real transport messages to the audio module, starting with stopped
// clocks so even the first pulse has a known tempo. Read only the dry stem.
Audio follow(const Song& song, const std::shared_ptr<Sample>& sample, const std::vector<int>& periods, int position = 0,
             int changeAt = -1, int loops = -1) {
  auto m = std::make_unique<Module>();
  auto publish = [&] {
    auto t = compileTimeline(song, {}, [&](const std::string&) { return sample; });
    Command plan;
    plan.type = Command::Type::SetTimeline;
    plan.timeline = t.release();
    REQUIRE(m->pushCommand(plan));
  };
  publish();
  Command clock;
  clock.type = Command::Type::FollowClock;
  clock.value = 1;
  REQUIRE(m->pushCommand(clock));
  auto send = [&](int f, uint8_t status, uint8_t data = 0) {
    REQUIRE(m->pushMidi({{status, data, 0}, MidiEvent::Timing::Frame, f}));
  };
  const int start = 513 + periods.front() * 2;
  send(513, 0xf8);
  send(513 + periods.front(), 0xf8);
  if (position) send(start - 2, 0xf2, static_cast<uint8_t>(position));
  send(start - 1, position ? 0xfb : 0xfa);
  int end = start;
  for (auto delta : periods) {
    send(end, 0xf8);
    end += delta;
  }
  send(end, 0xfc);
  Audio audio;
  std::array<float, 2 * kBlockSize> buf;
  for (int frame = 0; frame < end + 4; frame += static_cast<int>(kBlockSize)) {
    if (changeAt >= 0 && frame >= start + changeAt) {
      publish();
      changeAt = -1;
    }
    m->process(buf.data(), kBlockSize);
    m->copyStem(0, buf.data());
    for (int i = 0; i < static_cast<int>(kBlockSize); ++i) {
      if (frame + i >= start && frame + i < end) audio.push_back(buf[2 * i]);
      if (frame + i >= end) REQUIRE(std::abs(buf[2 * i]) < 1e-7);
    }
  }
  if (loops >= 0) CHECK(m->transport().loops.load() == static_cast<unsigned>(loops));
  return audio;
}

Audio internal(const Song& song, const std::shared_ptr<Sample>& sample) {
  auto plan = compileTimeline(song, {}, [&](const std::string&) { return sample; });
  Audio left(static_cast<size_t>(plan->duration())), right(left.size());
  for (const auto& c : plan->regions) c.add(left.data(), right.data(), 0, static_cast<int>(left.size()));
  return left;
}

Song fixture(ClipMode mode) {
  Song song;
  auto& p = song.patterns.front();
  p.rows = 4;
  p.clips.push_back({"ramp", 0, 0, 4});
  auto& c = p.clips.front();
  c.mode = mode;
  if (mode == ClipMode::Loop) c.span = .071;
  c.fadeIn = 7;
  c.fadeOut = 31;
  return song;
}
// Entering the middle of a clip fades in over 2 ms.
Audio entered(Audio audio) {
  for (size_t i = 0; i < 96; ++i) audio[i] *= static_cast<float>(i + 1) / 96;
  return audio;
}
void compare(const Audio& actual, const Audio& expected, float limit = 2e-5f) {
  REQUIRE(actual.size() == expected.size());
  float delta = 0;
  size_t peak = 0;
  for (size_t i = 0; i < expected.size(); ++i) {
    REQUIRE(std::isfinite(actual[i]));
    auto e = std::abs(actual[i] - expected[i]);
    if (e > delta) {
      peak = i;
      delta = e;
    }
  }
  CAPTURE(peak);
  CHECK(delta <= limit);
}
}  // namespace

TEST_CASE("studio clock clips: Once and Loop keep source rate while Fit follows the controller") {
  auto sample = rampSource(49152);
  for (const int period : {1500, 750}) {
    CAPTURE(period);
    for (auto mode : {ClipMode::Loop, ClipMode::Once, ClipMode::Fit}) {
      CAPTURE(static_cast<int>(mode));
      for (bool reverse : {false, true}) {
        CAPTURE(reverse);
        auto s = fixture(mode);
        s.patterns.front().clips.front().reverse = reverse;
        s.swing = .25;
        auto target = s;
        target.bpm = 120000. / period;
        auto expected = internal(target, sample);
        auto actual = follow(s, sample, std::vector<int>(24, period));
        compare(actual, expected);
      }
    }
  }
}

TEST_CASE("studio clock clips: a split across the nominal source end can sound at a faster tempo") {
  auto sample = rampSource(15000);
  auto s = fixture(ClipMode::Once);
  auto target = s;
  target.bpm = 200;
  splitClip(s.patterns.front(), 0, 3);
  compare(follow(s, sample, std::vector<int>(24, 600)), internal(target, sample));
}

TEST_CASE("studio clock clips: transport locate at a non-native tempo enters a trimmed loop at the correct phase") {
  auto sample = rampSource(3067);
  auto s = fixture(ClipMode::Loop);
  trimClip(s.patterns.front(), 0, .5, 3.75);
  auto target = s;
  target.bpm = 80;
  auto wanted = internal(target, sample);
  wanted.erase(wanted.begin(), wanted.begin() + 18000);
  compare(follow(s, sample, std::vector<int>(12, 1500), 2), entered(wanted));
}

TEST_CASE("studio clock clips: cuts and unchanged plan republication preserve phase through jitter and a tempo ramp") {
  auto sample = rampSource(46831);
  std::vector<int> periods;
  for (int i = 0; i < 24; ++i) periods.push_back(1100 - i * 19 + ((i % 3) - 1) * 12);
  for (auto mode : {ClipMode::Loop, ClipMode::Once, ClipMode::Fit}) {
    CAPTURE(static_cast<int>(mode));
    auto s = fixture(mode);
    s.swing = .212;
    s.patterns.front().clips.front().pitch = mode == ClipMode::Fit ? 0.f : 3.75f;
    auto baseline = follow(s, sample, periods);
    splitClip(s.patterns.front(), 0, 1.33);
    splitClip(s.patterns.front(), 1, 2.71);
    compare(follow(s, sample, periods, 0, 13741), baseline);
  }
}

TEST_CASE("studio clock clips: steady-state jitter is damped and tempo jumps settle at both limits") {
  auto follower = std::make_unique<ClipClock>();
  int64_t frame = 1LL << 34;
  auto f = frame;
  follower->tick(f, 1000, true);
  for (int i = 1; i < 31000; ++i) {
    auto jitter = (i * 23) % 65 - 32;
    f = frame + i * 1000 + jitter;
    follower->tick(f, 1000, false);
    if (i > 200) {
      auto a = follower->current();
      CHECK(std::abs(a.error) < .1);
      CHECK(std::abs(a.step * 1000 - 1) < .009);
    }
  }
  // The ring has wrapped. Project back by a full maximum-length pattern.
  constexpr int age = kMaxRows * 24;
  CHECK(follower->at(-age + .25).frame == frame + (30999 - age) * 1000 + ((30999 - age) * 23) % 65 - 32 + 250);
  for (double interval : {300., 6000., 300., 1000.}) {
    for (int i = 0; i < 120; ++i) {
      f += static_cast<int64_t>(interval);
      follower->tick(f, interval, false);
      CHECK(std::abs(follower->current().error) <= 1.);
    }
    CHECK(std::abs(follower->current().error) < .01);
    CHECK(std::abs(follower->current().step * interval - 1) < .0005);
  }
  follower->tick(21, 1500, true);
  CHECK(follower->at(-6).frame == 21 - 9000);
  CHECK(follower->current().error == 0.);
}

TEST_CASE("studio clock clips: Fit follows a tempo ramp instead of making phase jumps at packet times") {
  auto s = fixture(ClipMode::Fit);
  auto& p = s.patterns.front();
  p.rows = 16;
  p.clips.front().length = p.rows;
  p.clips.front().fadeOut = 0;
  auto sample = rampSource(42100);
  std::vector<int> periods;
  for (int i = 0; i < 96; ++i) periods.push_back(1330 - 8 * i);
  auto values = follow(s, sample, periods);
  int frame = 0;
  for (size_t i = 0; i < periods.size(); ++i) {
    if (i > 1 && i < periods.size() - 2) {
      const auto expected = .1 + .4 * static_cast<double>(i) / static_cast<double>(periods.size());
      CHECK(std::abs(values[frame] - expected) < .002);
      CHECK(std::abs(values[frame] - values[frame - 1]) < .0001f);
    }
    frame += periods[i];
  }
}

TEST_CASE("studio clock clips: editing inside the wrapped fraction of a pulse never double-counts a loop") {
  auto s = fixture(ClipMode::Loop);
  s.rowsPerBeat = 7;
  s.patterns.front().rows = 1;
  auto source = rampSource(3710);
  // One turn takes 24/7 pulses. 3.7 pulses is after the first wrap,
  // while the last received packet still belongs to the first turn.
  std::vector<int> periods(8, 1000);
  auto steady = follow(s, source, periods, 0, -1, 2);
  compare(follow(s, source, periods, 0, 3700, 2), steady);
}

TEST_CASE("studio song clips: external clock seeks into a held recording, loops and keeps phase on plan updates") {
  const auto source = rampSource(72000);
  for (auto mode : {ClipMode::Once, ClipMode::Loop, ClipMode::Fit}) {
    auto song = fixture(mode);
    auto& p = song.patterns[0];
    song.clips.swap(p.clips);
    song.order[0].repeat = 3;
    song.clips[0].length = 12;
    normalizeSong(song);
    auto expected = internal(song, source);
    auto repeat = expected;
    repeat.insert(repeat.end(), expected.begin(), expected.end());
    compare(follow(song, source, std::vector<int>(144, 1000), 0, 48800), repeat);
    auto cut = Audio(expected.begin() + 36000, expected.end());
    compare(follow(song, source, std::vector<int>(36, 1000), 6), entered(cut));
    splitClip(song, 0, 7.4375);
    compare(follow(song, source, std::vector<int>(72, 1000), 0, 32000), expected);
  }
}

TEST_CASE("studio song clips: external clock pins survive a full history wrap and remap in either direction") {
  auto clock = std::make_unique<ClipClock>();
  std::vector<double> pos = {0., 1.5, 99., 81000.75};
  int64_t frame = 0;
  ClipClock::Anchor half{};
  for (int tick = 0; tick <= 85000; ++tick) {
    int duration = tick > 100 ? 600 : 1000;
    clock->tick(frame, duration, tick == 0);
    clock->capture(pos, tick);
    if (tick == 2) half = clock->at(-.5);
    frame += duration;
  }
  CHECK(clock->at(-85000, 0).frame == 0);
  CHECK(clock->at(-84998.5, 1).frame == 1500);
  CHECK(clock->at(-84998.5, 1).error == half.error);
  CHECK(clock->at(-84901, 2).frame == 99000);
  CHECK(clock->at(-3999.25, 3).frame == clock->at(-3999.25).frame);
  clock->capture({.25, 1., 1.5, 99., 85000.}, 85000, true);
  CHECK(clock->at(-84998.5, 2).frame == 1500);
  CHECK(clock->at(-84901, 3).frame == 99000);
  clock->capture({99., 85000.}, 85000, true);
  CHECK(clock->at(-84901, 0).frame == 99000);
  clock->tick(frame, 500, true);
  clock->capture(pos, 0);
  CHECK(clock->at(0, 0).frame == frame);
}

TEST_CASE(
    "studio clock clips: equal-power, smooth and linear fades agree with the internal clock at the authored tempo") {
  auto probe = rampSource(31000);
  for (auto mode : {ClipMode::Loop, ClipMode::Fit, ClipMode::Once}) {
    for (auto shape : {FadeCurve::Power, FadeCurve::Smooth, FadeCurve::Linear}) {
      auto s = fixture(mode);
      auto clip = s.patterns[0].clips.front();
      clip.inCurve = clip.outCurve = shape;
      s.patterns[0].clips.clear();
      s.clips.push_back(clip);
      s.bpm = 120;
      auto expected = internal(s, probe);
      compare(follow(s, probe, std::vector<int>(24, 1000)), expected);
      splitClip(s, 0, 3.86);
      splitClip(s, 0, .033);
      compare(follow(s, probe, std::vector<int>(24, 1000)), expected);
    }
  }
}
