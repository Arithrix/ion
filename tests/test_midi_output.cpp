#include <alsa/asoundlib.h>
#include <doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>
#include <thread>

#include "midi/alsa_seq_out.h"
#include "midi/midi_delivery.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/timeline.h"
#include "ui/app.h"

using namespace ion;
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;
constexpr int64_t origin = 4'000'000'000;
struct OutRig {
  fs::path root = fs::temp_directory_path() / ("ion-hardware-" + std::to_string(std::random_device{}()));
  Config config;
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(root), config};
  MidiOutput& bus = module->midiOutput();
  int64_t frame = 0;
  Song song;
  MidiRoute& route = song.midiOut.tracks[0];
  OutRig() {
    s.newProject("External");
    REQUIRE(s.track(0).engine == EngineType::None);
    route.channel = 6;
    song.patterns[0].rows = 4;
  }
  ~OutRig() { fs::remove_all(root); }
  void set() {
    std::string error;
    REQUIRE(s.setSong(song, "Output test", error));
    s.commitEdit();
    s.tick();
  }
  void start(bool arm = true, PlayRequest request = {}) {
    set();
    if (arm) bus.arm();
    s.play(request);
  }
  void advance(int n, int quantum = 257) {
    float silent[2048]{};
    while (n > 0) {
      auto chunk = std::min(n, quantum);
      module->process(silent, chunk, origin + frame * 1'000'000'000LL / kSampleRate);
      n -= chunk;
      frame += chunk;
    }
  }
  void receive(MidiMessage m, int64_t at = 0) { REQUIRE(module->pushMidi({m, MidiEvent::Timing::Frame, at})); }
  std::vector<OutgoingMidi> take() {
    std::vector<OutgoingMidi> all;
    while (auto event = bus.pop())
      if (event->generation == bus.generation()) all.push_back(*event);
    return all;
  }
};
struct FakeReceiver {
  std::vector<MidiMessage> received;
  int failures = 0;
  static bool send(void* self, MidiMessage m) {
    auto& sink = *static_cast<FakeReceiver*>(self);
    if (sink.failures) {
      --sink.failures;
      return false;
    }
    sink.received.push_back(m);
    return true;
  }
};
}  // namespace
TEST_CASE("studio MIDI output: old projects stay disconnected and settings survive save, undo and partial patches") {
  OutRig r;
  auto original = writeSong(Song{});
  original.erase("midi_out");
  CHECK(readSong(original).midiOut == MidiRouting{});
  json edit = {{"song",
                {{"midi_out",
                  {{"clock", "transport"},
                   {"audition", true},
                   {"delay_ms", 14},
                   {"track1",
                    {{"channel", 8},
                     {"program", 128},
                     {"thru", true},
                     {"expression", false},
                     {"transpose", -11},
                     {"cc", {74, 65}}}},
                   {"track8", {{"channel", 1}}}}}}},
               {"params", {{"track1.midi.out2", 91}}}};
  applyEdit(r.s, edit);
  r.s.commitEdit();
  const auto actual = r.s.song().midiOut;
  CHECK(actual.tracks[0].notesOnly);
  CHECK(actual.tracks[0].cc[1] == 65);
  CHECK(actual.tracks[0].program == 128);
  CHECK(actual.tracks[7].channel == 1);
  CHECK(actual.clock == ClockSend::Transport);
  CHECK(r.s.param(midiOutputRef(0, 1)) == 91);
  r.s.undo();
  CHECK(r.s.song().midiOut == MidiRouting{});
  r.s.redo();
  applyEdit(r.s, {{"song", {{"midi_out", {{"track1", {{"cc", {31}}}}}}}}});
  CHECK(r.s.song().midiOut.tracks[0].cc[1] == 0);
  CHECK(r.s.song().midiOut.tracks[0].channel == 8);
  CHECK(r.s.song().midiOut.tracks[7].channel == 1);
  std::string error;
  REQUIRE(r.s.save(error));
  r.s.newProject("New");
  REQUIRE(r.s.load("External", error));
  CHECK(r.s.song().midiOut.tracks[0].cc[0] == 31);
  CHECK(r.s.param(midiOutputRef(0, 1)) == 91);
  CHECK_FALSE(r.bus.armed());
  json before = writeSong(r.s.song());
  for (const json& bad : std::vector<json>{{{"channel", 1}},
                                           {{"channel", -1}},
                                           {{"channel", 3.0}},
                                           {{"channel", 17}},
                                           {{"channel", 258}},
                                           {{"cc", {1}}},
                                           {{"cc", {64}}},
                                           {{"cc", {255}}},
                                           {{"cc", {2, 2}}},
                                           {{"cc", {4.2}}},
                                           {{"cc", json::array({0, 0, 0, 0, 0, 0, 0, 0, 0})}},
                                           {{"program", 129}},
                                           {{"transpose", -49}},
                                           {{"send", true}}}) {
    json copy = before;
    copy["midi_out"]["track1"] = bad;
    CHECK_THROWS(readSong(copy));
  }
}

TEST_CASE("studio MIDI output: no output without explicit enable, playback timestamps and compensated gate length") {
  OutRig r;
  r.song.midiOut.delayMs = 15;
  r.route.program = 128;
  r.route.transpose = -2;
  r.song.patterns[0].notes = {{0, 0, 60, 101, .5, .125}};
  r.start(false);
  r.advance(24128);
  CHECK(r.take().empty());
  auto base = r.frame;
  r.bus.arm();
  r.s.play();
  r.advance(24192, 197);
  auto list = r.take();
  REQUIRE(list.size() == 3);
  CHECK(list[0].message.status == 0xc5);
  CHECK(list[0].message.data1 == 127);
  CHECK(list[0].frame == base);
  CHECK(list[1].message.status == 0x95);
  CHECK(list[1].message.data1 == 58);
  CHECK(list[1].message.data2 == 101);
  CHECK(list[1].frame == base + 750);
  CHECK(list[2].message.status == 0x85);
  CHECK(list[2].frame == base + 3750);
  for (auto& event : list)
    CHECK(std::abs(event.dueNs - (origin + event.frame * 1'000'000'000LL / 48000 + 15'000'000LL)) <= 1);
}

TEST_CASE("studio MIDI output: clock, transport and song position use exact pulse boundaries without an end pulse") {
  OutRig r;
  r.song.midiOut.clock = ClockSend::Transport;
  r.song.swing = .375;
  r.song.patterns[0].rows = 8;
  r.song.order.push_back({"01", "", 1, 0, 240});
  r.start();
  r.advance(72192);
  auto events = r.take();
  REQUIRE(events.size() == 98);
  CHECK(events[0].message.status == 0xfa);
  for (int i = 0; i < 96; ++i) {
    CHECK(events[i + 1].message.status == 0xf8);
    CHECK(events[i + 1].frame == (i < 48 ? i * 1000 : 48000 + (i - 48) * 500));
  }
  CHECK(events.back().frame == 72000);
  CHECK(events.back().message.status == 0xfc);
  r.s.play({4});
  r.advance(128);
  auto seek = r.take();
  REQUIRE(seek.size() == 3);
  CHECK(seek[0].message.status == 0xf2);
  CHECK(seek[0].message.data1 == 4);
  CHECK(seek[1].message.status == 0xfb);
  CHECK(seek[2].message.status == 0xf8);
}

TEST_CASE("studio MIDI output: fractional row clock loops keep phase on hundreds of passes") {
  OutRig r;
  r.song.midiOut.clock = ClockSend::Pulse;
  r.song.rowsPerBeat = 7;
  r.song.bpm = 125;
  PlayRequest loop{0, LoopMode::Range, 0, 1};
  loop.cycles = 350;
  auto pass = std::llround(60. * 48000 / 125 / 7);
  r.start(true, loop);
  r.advance(static_cast<int>(pass * 350 + 200), 239);
  auto list = r.take();
  REQUIRE(list.size() == 1200);
  for (int i = 0; i < 1200; ++i) {
    CHECK(list[i].message.status == 0xf8);
    CHECK(std::abs(list[i].frame - std::llround(static_cast<double>(i) * static_cast<double>(pass) * 7 / 24)) <= 1);
  }
}

TEST_CASE("studio MIDI output: controller thru and tracker retrigger independently without local voices") {
  OutRig r;
  r.route.thru = true;
  r.song.patterns[0].notes = {{0, 0, 60, 101, .25}};
  r.start();
  r.receive({0x90, 60, 100}, 201);
  r.receive({0xb0, 64, 127}, 211);
  r.receive({0xe0, 0, 94}, 222);
  r.receive({0x80, 60, 0}, 2840);
  r.receive({0xb0, 64, 0}, 3114);
  r.advance(3328);
  auto list = r.take();
  REQUIRE(list.size() == 7);
  CHECK(list[0].message.status == 0x95);
  CHECK(list[1].message.status == 0x85);
  CHECK(list[1].frame == 201);
  CHECK(list[2].frame == 201);
  CHECK(list[3].message.status == 0xb5);
  CHECK(list[3].frame == 211);
  CHECK(list[4].message.status == 0xe5);
  CHECK(list[4].frame == 222);
  CHECK(list[5].frame == 2840);
  CHECK(list[6].frame == 3114);
  r.s.setChannel(0, 2);
  r.advance(64);
  auto neutral = r.take();
  REQUIRE(neutral.size() == 1);
  CHECK(neutral[0].message.status == 0xe5);
  CHECK(neutral[0].message.data2 == 64);
}

TEST_CASE("studio MIDI output: external sync consumes clock and keeps absolute triggers aligned") {
  OutRig r;
  r.song.midiOut.clock = ClockSend::Transport;
  r.song.patterns[0].notes = {{0, 0, 60, 82, .5}};
  r.set();
  r.bus.arm();
  r.s.followClock(true);
  r.receive({0xfa}, 5);
  for (int i = 0; i < 8; i++) r.receive({0xf8}, 110 + i * 1000);
  r.receive({0xfc}, 7300);
  r.advance(8192);
  auto packet = r.take();
  REQUIRE(packet.size() == 2);
  CHECK(packet[0].frame == 110);
  CHECK(packet[1].frame == 3110);
  CHECK(packet[0].message.status == 0x95);
  CHECK(packet[1].message.status == 0x85);
}

TEST_CASE("studio MIDI output: project controls, bend and CC bound to the routed channel, never controller leakage") {
  OutRig r;
  r.route.cc[0] = 74;
  r.route.cc[7] = 37;
  r.s.setParam(midiOutputRef(0, 7), 70);
  auto& p = r.song.patterns[0];
  p.lanes = {{"track1.midi.bend", {{0, -8192, Shape::Hold}, {.25, 8191}}}, {"track1.midi.out1", {{0, 0}, {.5, 127}}}};
  r.start();
  r.receive({0x90, 60, 80}, 4);
  r.receive({0xb0, 1, 43}, 6);
  r.receive({0xd0, 100}, 8);
  r.receive({0xe0, 0, 0}, 1502);
  r.advance(24064);
  auto stream = r.take();
  std::vector<int> cc, other, bend;
  for (auto event : stream) {
    auto m = event.message;
    CHECK(m.channel() == 5);
    if (m.type() == 0xb0 && m.data1 == 74)
      cc.push_back(m.data2);
    else if (m.type() == 0xb0 && m.data1 == 37)
      other.push_back(m.data2);
    else if (m.type() == 0xe0)
      bend.push_back(m.data2 * 128 + m.data1);
    else
      FAIL("unexpected live message");
  }
  CHECK(bend == std::vector<int>{0, 16383, 8192});
  CHECK(other == std::vector<int>{70});
  REQUIRE(cc.size() >= 5);
  CHECK(cc.front() == 0);
  CHECK(cc.back() == 0);
  CHECK(cc[cc.size() - 2] == 127);
  CHECK(std::is_sorted(cc.begin(), cc.end() - 1));
}

TEST_CASE("studio MIDI output: mute, group mute, solo exclusion and changing routes release the old channel") {
  for (int mode = 0; mode < 5; ++mode) {
    CAPTURE(mode);
    OutRig r;
    r.song.patterns[0].notes = {{0, 0, 60, 80, 4}};
    r.s.setParam(ParamRef{0, kOutput}, 1);
    r.start();
    r.advance(64);
    REQUIRE(r.take().size() == 1);
    if (mode == 0) r.s.setParam(ParamRef{0, kMute}, 1);
    if (mode == 1) r.s.setParam(ParamRef{kFirstGroup, kMute}, 1);
    if (mode == 2) r.s.setParam(ParamRef{2, kSolo}, 1);
    if (mode == 3) {
      r.route.channel = 9;
      r.set();
    }
    if (mode == 4) {
      r.song.patterns[0].notes.clear();
      r.set();
    }
    r.advance(64);
    auto end = r.take();
    REQUIRE(end.size() == 1);
    CHECK(end[0].message.status == 0x85);
    CHECK(end[0].frame == 64);
    r.advance(24256);
    CHECK(r.take().empty());
  }
}

TEST_CASE("studio MIDI output: delivery deadlines, missed writes and panic do not reissue queued attacks") {
  OutRig r;
  r.route.thru = true;
  r.song.midiOut.delayMs = 12;
  r.set();
  r.bus.arm();
  FakeReceiver device;
  MidiDelivery scheduler(r.bus, FakeReceiver::send, &device);
  r.receive({0x90, 60, 104}, 0);
  r.receive({0xb0, 64, 127}, 2);
  r.receive({0x80, 60, 0}, 480);
  r.receive({0x90, 60, 1}, 490);
  r.advance(512);
  scheduler.pump(origin + 11'999'999);
  CHECK(device.received.empty());
  scheduler.pump(origin + 12'000'000);
  REQUIRE(device.received.size() == 1);
  CHECK(device.received[0].status == 0x95);
  scheduler.pump(origin + 13'000'000);
  REQUIRE(device.received.size() == 2);
  auto generation = r.bus.generation();
  device.failures = 2;
  scheduler.pump(origin + 30'000'000);
  CHECK(generation != r.bus.generation());
  scheduler.pump(origin + 33'000'000);
  scheduler.pump(origin + 36'000'000);
  REQUIRE(device.received.size() == 5);
  CHECK(device.received[2].data1 == 64);
  CHECK(device.received[2].data2 == 0);
  CHECK(device.received[3].status == 0x85);
  CHECK(device.received[4].data1 == 123);
  r.receive({0x90, 60, 104}, 550);
  r.advance(64);
  r.s.panic();
  r.advance(64);
  scheduler.pump(origin + 50'000'000);
  CHECK(device.received.size() == 5);
}

TEST_CASE("studio MIDI output: overflow releases a received note and rejects the stale queue on reconnect") {
  OutRig r;
  r.set();
  r.bus.arm();
  FakeReceiver device;
  MidiDelivery scheduler(r.bus, FakeReceiver::send, &device);
  r.song.midiOut.audition = true;
  r.set();
  r.s.trackMidi(0, {0x90, 60, 80});
  r.advance(64);
  scheduler.pump(origin + 5'000'000);
  REQUIRE(device.received.size() == 1);
  for (int i = 0; i < 2200; ++i) {
    r.s.trackMidi(0, {0x90, 60, 80});
    r.s.trackMidi(0, {0x80, 60, 0});
  }
  r.advance(64);
  CHECK(r.bus.overflows() > 0);
  for (int i = 0; i < 20; i++) scheduler.pump(origin + 50'000'000);
  REQUIRE(device.received.size() == 3);
  CHECK(device.received[1].status == 0x85);
  r.s.trackMidi(0, {0x90, 60, 80});
  r.advance(64);
  r.bus.disarm();
  r.bus.arm();
  r.advance(64);
  scheduler.pump(origin + 50'000'000);
  CHECK(device.received.size() == 3);
}

TEST_CASE("studio MIDI output: channel, signed pitch, song position and transport encode to ALSA events") {
  snd_seq_event_t event{};
  auto check = [&](MidiMessage m, int type) {
    REQUIRE(AlsaSeqOutput::encode(event, m, 6));
    CHECK(event.type == type);
    CHECK(event.source.port == 6);
    CHECK(event.dest.client == SND_SEQ_ADDRESS_SUBSCRIBERS);
    CHECK(event.queue == SND_SEQ_QUEUE_DIRECT);
  };
  check({0x9f, 60, 80}, SND_SEQ_EVENT_NOTEON);
  CHECK(event.data.note.channel == 15);
  CHECK(event.data.note.note == 60);
  CHECK(event.data.note.velocity == 80);
  check({0x86, 60, 0}, SND_SEQ_EVENT_NOTEOFF);
  CHECK(event.data.note.channel == 6);
  check({0xbc, 74, 97}, SND_SEQ_EVENT_CONTROLLER);
  CHECK(event.data.control.channel == 12);
  CHECK(event.data.control.param == 74);
  CHECK(event.data.control.value == 97);
  check({0xd9, 97}, SND_SEQ_EVENT_CHANPRESS);
  CHECK(event.data.control.value == 97);
  check({0xc4, 127}, SND_SEQ_EVENT_PGMCHANGE);
  CHECK(event.data.control.value == 127);
  check({0xf2, 3, 120}, SND_SEQ_EVENT_SONGPOS);
  CHECK(event.data.control.value == 15363);
  check({0xf8}, SND_SEQ_EVENT_CLOCK);
  check({0xfa}, SND_SEQ_EVENT_START);
  check({0xfb}, SND_SEQ_EVENT_CONTINUE);
  check({0xfc}, SND_SEQ_EVENT_STOP);
  for (int n = 0; n < 16384; ++n) {
    REQUIRE(AlsaSeqOutput::encode(event, {0xe8, static_cast<uint8_t>(n & 127), static_cast<uint8_t>(n >> 7)}, 0));
    CHECK(event.type == SND_SEQ_EVENT_PITCHBEND);
    CHECK(event.data.control.channel == 8);
    CHECK(event.data.control.value == n - 8192);
  }
  CHECK_FALSE(AlsaSeqOutput::encode(event, {0x90, 128, 90}, 0));
  CHECK_FALSE(AlsaSeqOutput::encode(event, {0xf0}, 0));
  CHECK_FALSE(AlsaSeqOutput::encode(event, {0xfe}, 0));
  CHECK_FALSE(AlsaSeqOutput::encode(event, {0xff}, 0));
}

TEST_CASE("studio MIDI output: explicit auditions, hardware-only note chase and out-of-range rejection") {
  OutRig r;
  r.route.transpose = 12;
  r.song.patterns[0].notes = {{0, 0, 60, 80, 3}, {3, 0, 122, 72, 1}};
  r.set();
  r.bus.arm();
  r.s.trackMidi(0, {0x90, 60, 80});
  r.s.previewSong(r.song, {});
  r.advance(1000);
  CHECK(r.take().empty());
  r.s.stop();
  r.advance(128);
  r.song.midiOut.audition = true;
  r.set();
  r.s.trackMidi(0, {0x90, 60, 80});
  r.s.trackMidi(0, {0x80, 60, 0});
  r.advance(128);
  CHECK(r.take().size() == 2);
  r.s.play({2});
  r.advance(13000);
  auto notes = r.take();
  REQUIRE(notes.size() == 2);
  CHECK(notes[0].message.data1 == 72);
  CHECK(notes[1].frame - notes[0].frame == 6000);
  CHECK(r.bus.clipped() == 1);
}

TEST_CASE("studio MIDI output: the optional real ALSA loopback only connects to our private test receiver") {
  snd_seq_t* handle = nullptr;
  if (snd_seq_open(&handle, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) {
    MESSAGE("ALSA sequencer not present, device loopback skipped");
    return;
  }
  std::unique_ptr<snd_seq_t, decltype(&snd_seq_close)> owner(handle, snd_seq_close);
  snd_seq_set_client_name(handle, "Studio output test");
  auto port =
      snd_seq_create_simple_port(handle, "Isolated receiver", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                 SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
  REQUIRE(port >= 0);
  auto address = std::to_string(snd_seq_client_id(handle)) + ":" + std::to_string(port);
  OutRig r;
  AlsaSeqOutput sender(r.bus);
  std::string error;
  auto found = AlsaSeqOutput::listOutputs(error);
  REQUIRE(std::any_of(found.begin(), found.end(), [&](const auto& item) { return item.address() == address; }));
  REQUIRE(sender.start(address, error));
  r.song.midiOut.clock = ClockSend::Transport;
  r.song.patterns[0].notes = {{0, 0, 60, 1, .5}};
  r.start();
  const auto now = std::chrono::steady_clock::now();
  std::array<float, 256> empty{};
  r.module->process(empty.data(), 128,
                    std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
  while (sender.sent() < 3 && std::chrono::steady_clock::now() < now + std::chrono::seconds(2))
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  sender.stop();
  CHECK(sender.errors() == 0);
  std::vector<int> types;
  snd_seq_event_t* event = nullptr;
  while (snd_seq_event_input(handle, &event) >= 0 && event) types.push_back(event->type);
  CHECK(std::count(types.begin(), types.end(), SND_SEQ_EVENT_NOTEON) == 1);
  CHECK(std::count(types.begin(), types.end(), SND_SEQ_EVENT_NOTEOFF) == 1);
  CHECK(std::count(types.begin(), types.end(), SND_SEQ_EVENT_START) == 1);
  CHECK(std::count(types.begin(), types.end(), SND_SEQ_EVENT_STOP) == 1);
}
