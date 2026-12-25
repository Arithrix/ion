// Independent MIDI, render and control threads. A silent gate counter receives
// overlapping key presses and pedal changes while the song follows a clock.
// 44,800 s at 48 kHz crosses the signed 32-bit sample-position boundary.
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <random>
#include <thread>

#include "frame_boundary.h"
#include "project/session.h"

using namespace ion;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;
namespace {
struct SilentCounter final : Engine {
  std::array<bool, 128> held{};
  int voices = 0;
  uint64_t on = 0, off = 0, faults = 0;
  EngineType type() const override { return EngineType::Chip; }
  void noteOn(uint8_t n, uint8_t) override {
    if (held[n]) ++faults;
    held[n] = true;
    ++voices;
    ++on;
  }
  void noteOff(uint8_t n) override {
    if (!held[n]) ++faults;
    held[n] = false;
    --voices;
    ++off;
  }
  void allNotesOff() override {
    held.fill(false);
    voices = 0;
  }
  void controlChange(uint8_t, uint8_t) override {}
  void pitchBend(int) override {}
  void setParam(int, float) override {}
  void render(float*, float*, std::size_t) override {}
  int voiceCount() const override { return voices; }
};
}  // namespace

int main(int argc, char** argv) {
  const int seconds = argc > 1 ? std::atoi(argv[1]) : 45;
  // Only compress the wall clock. Feed all frames with the same timestamps
  // to cover long-session counter boundaries without changing engine time.
  const int speed = argc > 2 ? std::atoi(argv[2]) : 1;
  if (seconds < 5 || seconds > 86400 || speed < 1 || speed > 12 || argc > 4) return 2;
  const int64_t limit = static_cast<int64_t>(seconds) * kSampleRate;
  auto m = std::make_unique<Module>();
  auto origin = FrameBoundaryFixture::origin(argc > 3 ? argv[3] : "start", seconds);
  FrameBoundaryFixture::set(*m, origin);
  Config config;
  config.autosaveMinutes = 0;
  char dir[] = "/tmp/ion-clock-XXXXXX";
  if (!::mkdtemp(dir)) return 2;
  Session s(*m, Paths::under(dir), config);
  s.newProject("Probe");
  Song song;
  song.rowsPerBeat = 7;
  song.patterns.front().rows = 23;
  song.order[0].repeat = 3;
  song.swing = .21;
  song.lanes = {{"track1.pan", {{0, -.25}, {12, .25, Shape::Smooth}, {69, 0}}}};
  std::string error;
  if (!s.setSong(song, "setup", error)) return 2;
  s.commitEdit();
  auto* counter = new SilentCounter;
  Command install;
  install.type = Command::Type::SetEngine;
  install.engine = counter;
  if (!m->pushCommand(install)) return 2;
  auto token = s.captureInput(true, 0);
  Harmony harmony;
  Chord chord;
  chord.quality = "maj13#11";
  s.setChordPads(token, 0, makeChordPads(harmony, chord));
  s.followClock(true);
  std::atomic<unsigned> faults{0};
  std::atomic<uint64_t> queued{0}, clocks{0}, gaps{0}, observedGaps{0};
  std::atomic<int64_t> done{0};
  std::atomic<bool> ready{false};
  auto start = Clock::now();
  std::thread midi([&] {
    std::mt19937 rng(918);
    int64_t frame = 2048;
    uint64_t pulses = 0;
    auto push = [&](MidiMessage msg) {
      if (!m->pushMidi({msg, MidiEvent::Timing::Frame, origin + frame}))
        ++faults;
      else
        ++queued;
    };
    while (frame < limit - 4800) {
      while (frame > done.load() + kSampleRate * std::min(speed, 5) / 5) {
        ready.store(true);
        std::this_thread::sleep_for(std::chrono::microseconds(8000 / speed));
      }
      if (!pulses)
        push({0xfa});
      else if ((pulses + 300) % 512 == 0 && frame + 36000 < limit - 4800) {
        // More than half a second of missing clock, then reposition and resume.
        ++gaps;
        frame += 36000;
        push({0xf2, static_cast<uint8_t>(rng() % 128), static_cast<uint8_t>(rng() % 8)});
        push({0xfb});
      } else if (pulses % 384 == 98)
        push({0xfc});
      else if (pulses % 384 == 103)
        push({0xfb});
      push({0xf8});
      ++clocks;
      push({0xb0, 1, static_cast<uint8_t>(rng() % 128)});
      if (rng() % 5 == 0) {
        const auto key = static_cast<uint8_t>((rng() % 2) ? 60 : 72);
        if (rng() % 2)
          push({0x90, key, static_cast<uint8_t>(1 + rng() % 127)});
        else
          push({0x80, key, 0});
      }
      if (rng() % 43 == 0) push({0xb0, 64, static_cast<uint8_t>(rng() % 2 ? 127 : 0)});
      static constexpr int periods[] = {800, 1297, 609, 1981, 1000, 518};
      frame += periods[(pulses / 271) % 6] + static_cast<int>(rng() % 33) - 16;
      ++pulses;
    }
    frame = limit - 2048;
    push({0xb0, 64, 0});
    push({0x80, 60, 0});
    push({0x80, 72, 0});
    push({0xfc});
    ready.store(true);
  });
  std::thread audio([&] {
    while (!ready.load()) std::this_thread::yield();
    int64_t frame = 0;
    std::array<float, 1024> buffer{};
    int i = 0;
    bool wasLost = false;
    while (frame < limit) {
      int n = static_cast<int>(std::min<int64_t>(limit - frame, i % 3 == 0 ? 239 : i % 3 == 1 ? 273 : 256));
      m->process(buffer.data(), static_cast<std::size_t>(n));
      const bool lost = m->transport().clockLost.load();
      if (lost && !wasLost) ++observedGaps;
      wasLost = lost;
      for (int j = 0; j < 2 * n; ++j)
        if (buffer[j] != 0) ++faults;
      frame += n;
      done.store(frame);
      ++i;
      std::this_thread::sleep_until(start + std::chrono::nanoseconds(frame * 1000000000LL / (kSampleRate * speed)));
    }
  });
  uint64_t echoes = 0, updates = 0;
  int64_t last = -1;
  auto poll = [&] {
    s.tick();
    while (auto event = m->popInput()) {
      if (event->token != token || event->frame < last || event->frame < origin || event->frame > origin + limit ||
          !std::isfinite(event->elapsed()) || event->row < 0 || event->row > song.totalRows())
        ++faults;
      last = event->frame;
      if (!event->stopping) ++echoes;
    }
  };
  auto report = [&](int elapsed) {
    std::printf(
        "elapsed=%ds frames=%lld clocks=%llu events=%llu echoes=%llu updates=%llu clock_losses=%llu/%llu faults=%u "
        "drops=%u\n",
        elapsed, static_cast<long long>(done.load() + origin), static_cast<unsigned long long>(clocks.load()),
        static_cast<unsigned long long>(m->status().midiReceived.load()), static_cast<unsigned long long>(echoes),
        static_cast<unsigned long long>(updates), static_cast<unsigned long long>(observedGaps.load()),
        static_cast<unsigned long long>(gaps.load()), faults.load(),
        m->status().droppedMidi.load() + m->transport().droppedInput.load());
    std::fflush(stdout);
  };
  for (int i = 0; i < seconds * 25; ++i) {
    std::this_thread::sleep_until(start + std::chrono::microseconds((i + 1) * 40000LL / speed));
    poll();
    if (i % 63 == 0) {
      chord.inversion = static_cast<int>(updates % 6);
      s.setChordPads(token, 0, makeChordPads(harmony, chord));
      auto changed = s.song();
      changed.swing = static_cast<double>(updates % 14) / 20;
      if (!s.setSong(std::move(changed), "hot edit", error)) ++faults;
      ++updates;
    }
    if (i % 3000 == 2999) report((i + 1) / 25);
  }
  midi.join();
  audio.join();
  poll();
  if (m->transport().playing.load() || m->status().midiReceived.load() != queued.load() || counter->voices ||
      !counter->on || counter->on != counter->off || counter->faults || done.load() != limit ||
      m->status().droppedMidi.load() || m->transport().droppedInput.load() || !echoes ||
      observedGaps.load() != gaps.load())
    ++faults;
  report(seconds);
  std::printf("gate_ons=%llu offs=%llu bad_transitions=%llu queued=%llu\n",
              static_cast<unsigned long long>(counter->on), static_cast<unsigned long long>(counter->off),
              static_cast<unsigned long long>(counter->faults), static_cast<unsigned long long>(queued.load()));
  fs::remove_all(dir);
  return faults.load() ? 1 : 0;
}
