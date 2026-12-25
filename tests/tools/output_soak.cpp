// Exercise sustained MIDI scheduling against an in-memory receiver. Never
// open hardware, create music files, instantiate a synth or keep a project.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <thread>

#include "midi/midi_delivery.h"
#include "project/session.h"

using namespace ion;
namespace {
using namespace std::chrono;
using Clock = steady_clock;
int64_t nanos(Clock::time_point time) {
  return duration_cast<nanoseconds>(time.time_since_epoch()).count();
}
struct Receiver {
  bool running = false;
  std::array<std::array<bool, 128>, 16> keys{};
  std::atomic<uint64_t> on{0}, off{0}, clocks{0}, controls{0}, faults{0}, starts{0}, stops{0};
  static bool deliver(void* raw, MidiMessage m) {
    auto& r = *static_cast<Receiver*>(raw);
    auto& key = r.keys[m.channel()][m.data1 & 127];
    if (m.data1 > 127 || m.data2 > 127) ++r.faults;
    if (m.type() == 0x90 && m.data2) {
      if (key) ++r.faults;
      key = true;
      ++r.on;
    } else if (m.type() == 0x80) {
      if (!key) ++r.faults;
      key = false;
      ++r.off;
    } else if (m.type() == 0xb0)
      ++r.controls;
    else if (m.status == 0xf8) {
      if (!r.running) ++r.faults;
      ++r.clocks;
    } else if (m.status == 0xfa || m.status == 0xfb) {
      if (r.running) ++r.faults;
      r.running = true;
      ++r.starts;
    } else if (m.status == 0xfc) {
      if (!r.running) ++r.faults;
      r.running = false;
      ++r.stops;
    }
    return true;
  }
};
}  // namespace
int main(int argc, char** argv) {
  const int duration = argc > 1 ? std::atoi(argv[1]) : 60;
  if (duration < 5 || duration > 86400) return 2;
  char path[] = "/tmp/ion-midi-out-XXXXXX";
  if (!::mkdtemp(path)) return 2;
  Config cfg;
  cfg.autosaveMinutes = 0;
  auto m = std::make_unique<Module>();
  Session session(*m, Paths::under(path), cfg);
  session.newProject("Probe");
  auto& out = m->midiOutput();
  Receiver receiver;
  Song song;
  song.rowsPerBeat = 7;
  song.patterns[0].rows = 13;
  song.swing = .25;
  song.midiOut.delayMs = 14;
  song.midiOut.clock = ClockSend::Transport;
  for (int t = 0; t < kTrackCount; t++) {
    auto& send = song.midiOut.tracks[t];
    send.channel = static_cast<uint8_t>(t + 1);
    send.thru = true;
    // One repeated gate probe, identical for all routes.
    song.patterns[0].notes.push_back({0, t, 60, 1, 11});
    for (int index = 0; index < kMidiOutSlots; index++) {
      send.cc[index] = static_cast<uint8_t>(30 + index);
      song.lanes.push_back({session.paramKey(midiOutputRef(t, index)), {{0, 0}, {13, 127}}});
    }
  }
  std::string error;
  if (!session.setSong(song, "Setup", error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 2;
  }
  session.commitEdit();
  out.arm();
  session.play({0, LoopMode::Song});
  auto start = Clock::now();
  auto finish = start + seconds(duration);
  std::atomic<bool> done{false};
  std::thread device([&] {
    MidiDelivery delivery(out, Receiver::deliver, &receiver);
    while (!done.load()) {
      auto now = Clock::now();
      auto delay = delivery.pump(nanos(now));
      if (delay > 0) std::this_thread::sleep_until(now + nanoseconds(delay));
    }
    delivery.silence();
  });
  std::thread audio([&] {
    std::array<float, 1024> data{};
    int64_t rendered = 0;
    constexpr std::array quanta{127, 63, 249, 480, 59, 102, 256};
    unsigned cycle = 0;
    while (!done.load()) {
      auto when = start + nanoseconds(rendered * 1'000'000'000LL / kSampleRate);
      std::this_thread::sleep_until(when);
      const auto n = quanta[cycle++ % quanta.size()];
      m->process(data.data(), n, nanos(when));
      rendered += n;
      for (int i = 0; i < 2 * n; i++)
        if (data[i] != 0) ++receiver.faults;
    }
  });
  auto report = [&](int64_t elapsed) {
    auto num = [](auto& counter) { return static_cast<unsigned long long>(counter.load()); };
    std::printf(
        "elapsed=%llds frames=%llu attacks=%llu releases=%llu cc=%llu ticks=%llu runs=%llu stops=%llu errors=%llu "
        "drops=%u\n",
        static_cast<long long>(elapsed), num(m->status().framesRendered), num(receiver.on), num(receiver.off),
        num(receiver.controls), num(receiver.clocks), num(receiver.starts), num(receiver.stops), num(receiver.faults),
        out.overflows());
    std::fflush(stdout);
  };
  int64_t step = 0;
  auto next = start;
  while (next < finish) {
    std::this_thread::sleep_until(next);
    session.tick();
    auto track = static_cast<uint8_t>(step % kTrackCount);
    const auto ch = static_cast<uint8_t>((step / 4) % 8);
    if (step % 4 == 0) session.sendMidi({static_cast<uint8_t>(0x90 | ch), 60, 1});
    if (step % 4 == 3) session.sendMidi({static_cast<uint8_t>(0x80 | ch), 60, 0});
    if (step % 50 == 1) {
      song.midiOut.tracks[track].channel = static_cast<uint8_t>(track + 1 + ((step / 400) % 2) * 8);
      song.midiOut.delayMs = static_cast<uint8_t>(step / 50 % 20);
      song.bpm = static_cast<double>(110 + (step / 50) % 90);
      session.setParam({static_cast<uint8_t>((step / 50) % 8), kMute}, static_cast<float>(step / 400 % 2));
      if (!session.setSong(song, "Edit", error)) ++receiver.faults;
      session.commitEdit();
    }
    if (step % 1500 == 25) session.play({0, LoopMode::Song});
    if (step && step % 6000 == 0) report(step / 50);
    next = start + milliseconds(++step * 20);
  }
  session.stop();
  session.panic();
  std::this_thread::sleep_for(milliseconds(100));
  out.disarm();
  done = true;
  device.join();
  audio.join();
  if (receiver.on != receiver.off || receiver.starts != receiver.stops || !receiver.on || !receiver.controls ||
      !receiver.clocks || out.overflows() || receiver.running)
    ++receiver.faults;
  for (const auto& channel : receiver.keys)
    for (bool held : channel)
      if (held) ++receiver.faults;
  report(duration);
  std::filesystem::remove_all(path);
  return receiver.faults.load() ? 1 : 0;
}
