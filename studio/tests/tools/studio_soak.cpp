// Long-run silent transport test. Two threads, no audio device or output file.
// Run with a number of seconds (default 30); a callback clock advances in
// real time while the control side edits, undoes, saves and verifies projects.
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <thread>

#include "frame_boundary.h"
#include "project/session.h"

using namespace ion;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
int main(int argc, char** argv) {
  const int seconds = argc > 1 ? std::atoi(argv[1]) : 30;
  const int speed = argc > 2 ? std::atoi(argv[2]) : 1;
  if (seconds < 1 || seconds > 93600 || speed < 1 || speed > 16 || argc > 4) return 2;
  const int64_t limit = static_cast<int64_t>(seconds) * kSampleRate;
  char path[] = "/tmp/ion-studio-soak-XXXXXX";
  if (!::mkdtemp(path)) return 2;
  auto module = std::make_unique<Module>();
  auto origin = FrameBoundaryFixture::origin(argc > 3 ? argv[3] : "start", seconds);
  FrameBoundaryFixture::set(*module, origin);
  Config cfg;
  cfg.autosaveMinutes = 0;
  Session s(*module, Paths::under(path), cfg);
  s.newProject("soak");
  Song song;
  song.bpm = 173.25;
  song.rowsPerBeat = 12;
  song.patterns[0].rows = 37;
  song.order[0].repeat = 5;
  song.swing = .31;
  for (int tr = 0; tr < 8; ++tr) {
    song.patterns[0].lanes.push_back({scopeKey(tr) + ".pan", {{0, -1}, {13, 1, Shape::Smooth}, {37, 0}}});
    song.patterns[0].notes.push_back({tr, tr, -1});
  }
  song.lanes.push_back({"master.fader", {{0, -20}, {185, -6}}});
  std::string error;
  if (!s.setSong(song, "setup", error)) return 2;
  s.commitEdit();
  s.play({0, LoopMode::Song});
  std::atomic<int64_t> progress{0};
  std::atomic<unsigned> faults{0};
  const auto begin = Clock::now();
  std::thread thread([&] {
    std::array<float, 1024> buffer{};
    int64_t count = 0;
    for (int i = 0; count < limit; ++i) {
      // Non-block-sized callbacks stress carry-over between cycles.
      std::size_t n = i % 3 == 0 ? 253 : i % 3 == 1 ? 259 : 256;
      n = std::min(n, static_cast<std::size_t>(limit - count));
      module->process(buffer.data(), n);
      for (std::size_t k = 0; k < 2 * n; ++k)
        if (buffer[k] != 0) ++faults;
      count += static_cast<int64_t>(n);
      progress.store(count);
      std::this_thread::sleep_until(begin + std::chrono::nanoseconds(count * 1000000000LL / (kSampleRate * speed)));
    }
  });
  int edits = 0, saves = 0, cycles = 0;
  for (int i = 0; i < seconds * 10; ++i) {
    std::this_thread::sleep_until(begin + std::chrono::microseconds((i + 1) * 100000LL / speed));
    // Under load, wait for the audio simulation before checking or editing.
    while (progress.load() < static_cast<int64_t>(i + 1) * kSampleRate / 10)
      std::this_thread::sleep_for(std::chrono::microseconds(250));
    s.tick();
    if (i % 10 == 0) {
      Song next = s.song();
      next.bpm = 120. + std::fmod(edits * 1.37, 99.);
      next.patterns[0].lanes[edits % 8].points[1].value = static_cast<float>(edits % 10) / 10;
      if (!s.setSong(std::move(next), "live", error)) ++faults;
      s.commitEdit();
      if (edits % 7 == 0 && (s.undo().empty() || s.redo().empty())) ++faults;
      ++edits;
    }
    if (i % 300 == 0) {
      std::string text;
      if (!s.save(error) || !readFile(s.paths().projectFile(s.name()), text) || text.empty() || s.changedOnDisk())
        ++faults;
      ++saves;
    }
    if (i % 1200 == 1199) {
      s.stop();
      s.play({0, LoopMode::Song});
      ++cycles;
    }
    if (i % 600 == 599 || i == seconds * 10 - 1) {
      std::printf("elapsed=%ds frames=%llu edits=%d saves=%d restarts=%d loops=%u faults=%u dropped=%u\n", (i + 1) / 10,
                  static_cast<unsigned long long>(module->status().framesRendered.load()), edits, saves, cycles,
                  module->transport().loops.load(), faults.load(), module->status().droppedMidi.load());
      std::fflush(stdout);
    }
    if (module->status().framesRendered.load() == 0 || !module->transport().playing.load()) ++faults;
  }
  thread.join();
  if (module->status().framesRendered.load() != static_cast<uint64_t>(limit + origin)) ++faults;
  s.tick();
  fs::remove_all(path);
  if (!error.empty()) std::fprintf(stderr, "%s\n", error.c_str());
  return faults || module->status().droppedMidi.load() ? 1 : 0;
}
