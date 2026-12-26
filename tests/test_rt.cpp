// The audio thread must never allocate or free (HANDOFF §4). This replaces
// operator new and delete for the test binary and counts any made while
// Module::process runs, with every engine, effect and feature busy.
//
// AddressSanitizer replaces these operators itself, so under it the guard
// is off and the test only exercises the paths.

#include <doctest.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <new>
#include <random>
#include <vector>

#include "audio/wav.h"
#include "engine/acid/acid_engine.h"
#include "engine/chip/chip_engine.h"
#include "engine/fx/effects.h"
#include "engine/module.h"
#include "studio/sounds.h"
#include "studio/kits.h"
#include "engine/plaits/plaits_engine.h"
#include "project/config.h"
#include "project/session.h"

#if defined(__SANITIZE_ADDRESS__)
#define ION_RT_GUARD 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ION_RT_GUARD 0
#endif
#endif
#ifndef ION_RT_GUARD
#define ION_RT_GUARD 1
#endif

namespace {
thread_local bool g_audio = false;
std::atomic<long> g_audioAllocs{0}, g_audioFrees{0};
}  // namespace

#if ION_RT_GUARD
void* operator new(std::size_t n) {
  if (g_audio) ++g_audioAllocs;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (g_audio) ++g_audioAllocs;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n, std::align_val_t a) {
  if (g_audio) ++g_audioAllocs;
  const std::size_t al = static_cast<std::size_t>(a);
  if (void* p = std::aligned_alloc(al, (n + al - 1) / al * al)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n, std::align_val_t a) { return operator new(n, a); }
void operator delete(void* p) noexcept {
  if (g_audio && p) ++g_audioFrees;
  std::free(p);
}
namespace {
void release(void* p) noexcept {
  if (g_audio && p) ++g_audioFrees;
  std::free(p);
}
}  // namespace
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }
void operator delete(void* p, std::align_val_t) noexcept { release(p); }
void operator delete[](void* p, std::align_val_t) noexcept { release(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { release(p); }
#endif

using namespace ion;
namespace fs = std::filesystem;

TEST_CASE("real time: the guard itself counts what it should") {
  if (!ION_RT_GUARD) return;
  g_audio = true;
  auto* volatile p = new int(1);
  delete p;
  g_audio = false;
  CHECK(g_audioAllocs.load() == 1);
  CHECK(g_audioFrees.load() == 1);
  g_audioAllocs = 0;
  g_audioFrees = 0;
}

TEST_CASE("real time: the audio thread never allocates or frees, with everything busy") {
  const fs::path root = fs::temp_directory_path() / ("ion-rt-" + std::to_string(std::random_device{}()));
  fs::create_directories(root);
  {
    auto module = std::make_unique<Module>();
    Config config;
    config.autosaveMinutes = 0;
    Session s(*module, Paths::under(root), config);
    s.newProject("rt");
    // A sample for the drum pads and the sampler.
    wav::Audio a;
    a.channels = 2;
    a.samples.assign(2 * 9600, 0.0f);
    for (std::size_t i = 0; i < a.samples.size(); ++i) a.samples[i] = 0.4f * std::sin(0.02f * static_cast<float>(i));
    std::string error;
    REQUIRE(wav::write(root / "tone.wav", a, error));

    const EngineType engines[] = {EngineType::Fm, EngineType::Drum, EngineType::Sampler, EngineType::Plaits,
                                  EngineType::Acid, EngineType::Chip, EngineType::Plaits, EngineType::Fm};
    for (int t = 0; t < kNewTracks; ++t) {
      s.setEngine(t, engines[t]);
      s.setChannel(t, t);
      s.setParam({static_cast<uint16_t>(t), kOutput}, static_cast<float>(1 + t % kGroupCount));
      s.setInsert(t, 0, static_cast<EffectType>(1 + t % (kEffectTypes - 1)));
      s.setParam({static_cast<uint16_t>(t), static_cast<uint16_t>(kSendA)}, -10);
      s.setParam({static_cast<uint16_t>(t), static_cast<uint16_t>(kSendB)}, -10);
      // Modulation on every track: an LFO on the fader, an envelope on pan.
      s.setModTarget(t, 0, ParamRef{static_cast<uint16_t>(t), static_cast<uint16_t>(kFader)});
      s.setParam(routeRef(t, 0, kRouteSource), kSrcLfo1);
      s.setParam(routeRef(t, 0, kRouteDepth), 0.2f);
      s.setModTarget(t, 1, ParamRef{static_cast<uint16_t>(t), static_cast<uint16_t>(kPan)});
      s.setParam(routeRef(t, 1, kRouteSource), kSrcEnv1);
      s.setParam(routeRef(t, 1, kRouteDepth), 0.5f);
      s.setParam(lfoRef(t, 0, kLfoSync), 1);
    }
    for (int pad = 0; pad < 16; ++pad) s.setPadSample(1, pad, (root / "tone.wav").string());
    s.setPadSample(2, 0, (root / "tone.wav").string());
    s.setPlaitsPatches(3, {syx::initVoice()});
    s.setInsert(kMasterScope, 1, EffectType::Drive);
    s.setInsert(kFirstGroup, 0, EffectType::Drive);
    s.addMapping(0, 74, engineParamRef(4, AcidEngine::kCutoff));
    s.addMapping(0, 71, engineParamRef(5, ChipEngine::kWarp));  // rebuilds CHIP's table on the audio thread
    s.toggleProgram(syx::initVoice(), "rt");
    s.setProgramChange(true);
    REQUIRE(s.waitForSamples());

    std::vector<float> out(2 * 256);
    auto process = [&](int blocks) {
      for (int i = 0; i < blocks; ++i) {
        g_audio = true;
        module->process(out.data(), 256);
        g_audio = false;
      }
      s.tick();  // the control thread's side: hand-backs, notifications
    };
    process(8);  // engines handed over, defaults applied
    for (const auto& sound : factorySounds()) {
      s.auditionSound(prepareSound(sound, 2, std::array{60}));
      process(2);
    }
    s.auditionSound(nullptr);
    process(4);
    for (int k = 0; k < static_cast<int>(kDrumKits.size()); ++k) {
      auto kit = planKit(s, 2, {k});
      for (int i = 0; i < DrumEngine::kPads; ++i) {
        s.auditionSound(previewKit(kit, i));
        process(2);
      }
    }
    s.auditionSound(nullptr);
    process(4);
    auto pair = std::make_shared<Comparison>();
    pair->side[0].stereo.resize(1024);
    pair->side[1].stereo.resize(1024);
    auto& compare = module->monitor().comparison();
    compare.play(pair, false, false);
    process(3);
    compare.select(true);
    compare.match(true);
    process(1);
    compare.play(std::move(pair), true, true);
    process(1);
    compare.stop();
    process(2);
    s.storeMix(captureMix(s, "Live"));
    s.setParam({0,kFader}, -11);
    s.setParam({1,kB1Freq}, 1300);

    // A take of the master running through it all.
    s.recSetup().source = RecSource::Master;
    s.recSetup().synced = true;
    s.recSetup().bars = 2;
    REQUIRE(s.arm(error));

    std::mt19937 rng(61);
    for (int round = 0; round < 400; ++round) {
      if (round % 5 == 0)
        module->spectrum().listen((round / 5) % kScopeCount, static_cast<SpectrumPoint>((round / 5) % 3));
      if (round % 7 == 1) s.previewMix("Live", {-1, MixPart::All, static_cast<float>(round % 11) * .1f});
      if (round % 7 == 4) s.stopMixPreview();
      for (int k = 0; k < 6; ++k) {
        const auto ch = static_cast<uint8_t>(rng() % 8);
        const auto note = static_cast<uint8_t>(30 + rng() % 60);
        s.sendMidi({static_cast<uint8_t>(0x90 | ch), note, static_cast<uint8_t>(40 + rng() % 88)});
        if (rng() % 2) s.sendMidi({static_cast<uint8_t>(0x80 | ch), static_cast<uint8_t>(30 + rng() % 60), 0});
      }
      s.sendMidi({0xB0, 74, static_cast<uint8_t>(rng() % 128)});
      s.sendMidi({0xB0, 71, static_cast<uint8_t>(rng() % 128)});
      s.sendMidi({static_cast<uint8_t>(0xE0 | rng() % 8), 0, static_cast<uint8_t>(rng() % 128)});
      if (round % 50 == 0) s.sendMidi({0xC0, 0, 0});  // a program change on track 1
      if (round == 10) s.sendMidi({0xFA, 0, 0});      // the transport starts…
      for (int tick = 0; tick < 6; ++tick) s.sendMidi({0xF8, 0, 0});  // …with clock
      // Edits from the UI, every few rounds: values, a model, an effect's settings.
      if (round % 5 == 0) {
        s.setParam(engineParamRef(3, PlaitsEngine::kModel), static_cast<float>(rng() % 24));
        s.setParam(engineParamRef(5, ChipEngine::kShape), static_cast<float>(rng() % 9));
        s.setParam(insertParamRef(kMasterScope, 1, Drive::kShape), static_cast<float>(rng() % 3));
        s.setParam(lfoRef(0, 0, kLfoRate), static_cast<float>(1 + rng() % 20));
      }
      process(2);
    }
    process(40);
    // Live chord pad assignment, sustain and release while rendering.
    auto map = makeChordPads(Harmony{}, Chord{});
    auto token = s.captureInput(true, s.track(0).channel);
    s.setChordPads(token, 0, map);
    const uint8_t channel = static_cast<uint8_t>(s.track(0).channel);
    s.sendMidi({static_cast<uint8_t>(0x90 | channel), 60, 56});
    s.sendMidi({static_cast<uint8_t>(0xb0 | channel), 64, 127});
    s.sendMidi({static_cast<uint8_t>(0x80 | channel), 60, 0});
    process(1);
    s.sendMidi({static_cast<uint8_t>(0xb0 | channel), 64, 0});
    Harmony harmony;
    harmony.padThru=true;
    auto page=padPage(harmony);
    page[15].chord=Chord{};
    assignTrigger(page,16,61);
    s.setChordPads(token,0,mappedPads(harmony,page));
    s.sendMidi({static_cast<uint8_t>(0x90 | channel),61,100});
    s.sendMidi({static_cast<uint8_t>(0x90 | channel),103,100});
    process(1);
    assignTrigger(page,16,58);
    s.setChordPads(token,0,mappedPads(harmony,page));
    s.sendMidi({static_cast<uint8_t>(0x80 | channel),61,0});
    s.sendMidi({static_cast<uint8_t>(0x80 | channel),103,0});
    process(1);
    s.captureInput(false);
    process(1);
    const ParamRef control{0,kPan};
    s.addMapping(0, 73, control);
    s.captureInput(true, -1, {control, -1, s.paramInfo(control)});
    s.play();
    process(1);
    s.sendMidi({0xb0,73,119});
    process(4);
    s.captureInput(false);
    s.stop();
    process(1);
    // Range starts and loop boundaries must find notes that were already
    // held at that row without allocating temporary event lists.
    const auto beforeSeek = s.song();
    auto seek = beforeSeek;
    seek.chase = ChaseMode::All;
    module->midiOutput().arm();
    seek.midiOut.clock=ClockSend::Transport;
    seek.midiOut.audition=true;
    for (int i=0;i<kNewTracks;i++) {
      auto& dest=seek.midiOut.tracks[i];
      dest.channel=static_cast<uint8_t>(i+1);
      dest.thru=true;
      dest.cc[0]=74;
    }
    seek.lanes = {{"track1.midi.wheel", {{1, 0}, {2, 127}}},
                  {"track3.midi.pressure", {{1, 127}, {2, 0}}},
                  {"track4.midi.bend", {{1, -8192}, {2, 8191}}}};
    for (int i = 0; i < kNewTracks; ++i)
      seek.patterns.front().notes.push_back({0, i, 60, 40, 1.5});
    REQUIRE(s.setSong(seek, "Seek", error));
    s.play({1, LoopMode::Range, 1, 2});
    const auto bend = expressionRef(3, kMidiBend);
    s.captureInput(true, -1, {bend, -1, s.paramInfo(bend)});
    s.sendMidi({0xe3, 120, 69});
    s.sendMidi({0xb0, 1, 96});
    s.sendMidi({0xd2, 57, 0});
    process(50);
    s.captureInput(false);
    CHECK(module->transport().loops.load() >= 2);
    REQUIRE(module->midiOutput().pop().has_value());
    CHECK(module->midiOutput().overflows()==0);
    module->midiOutput().disarm();
    s.stop();
    REQUIRE(s.setSong(beforeSeek, "Restore", error));
    process(1);
    // Switch from internal playback to a clocked Fit clip, vary its
    // speed, and publish a new plan mid-way through. The controller must
    // never cause kernel preparation or release sample ownership here.
    auto clips = s.song();
    clips.patterns.front().rows = 4;
    auto& items = clips.patterns.front().clips;
    items.push_back({(root / "tone.wav").string(), 7, 0, 1});
    items.back().mode = ClipMode::Fit;
    items.push_back({(root / "tone.wav").string(), 5, 0, 4});
    items.back().mode = ClipMode::Loop;
    items.back().pitch = 6.f;
    REQUIRE(s.setSong(clips, "Clock clips", error));
    REQUIRE(s.waitForSamples());
    s.play();
    process(8);
    s.followClock(true);
    s.sendMidi({0xFA, 0, 0});
    for (int tick = 0; tick < 50; ++tick) {
      if (tick == 4) {
        clips.patterns.front().clips[0].reverse = true;
        REQUIRE(s.setSong(clips, "Reverse", error));
      }
      s.sendMidi({0xF8, 0, 0});
      process(2 + tick % 3);
    }
    REQUIRE(module->transport().external.load());
    CHECK(module->transport().loops.load() >= 2);
    s.sendMidi({0xFC, 0, 0});
    process(1);
    s.followClock(false);
    s.cancelTake();
    process(4);
    REQUIRE(s.armPasses(0, 1, 3, 2, 1, error));
    s.setParam({5, kOutput}, 4);
    process(160);
    REQUIRE(s.lastPasses());
    CHECK(s.lastPasses()->count == 2);
    CHECK(g_audioAllocs.load() == 0);
    CHECK(g_audioFrees.load() == 0);
  }
  fs::remove_all(root);
}
