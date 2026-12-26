#include <doctest.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <random>
#include <regex>

#include "audio/wav.h"
#include "core/version.h"
#include "studio/setup.h"
#include "engine/drum/drum_engine.h"
#include "engine/fx/effects.h"
#include "engine/acid/acid_engine.h"
#include "engine/chip/chip_engine.h"
#include "engine/plaits/plaits_engine.h"
#include "engine/sampler/sampler_engine.h"
#include "engine/fm/fm_engine.h"
#include "engine/module.h"
#include "library/fm_library.h"
#include "library/sample_index.h"
#include "project/config.h"
#include "project/pass_files.h"
#include "project/paths.h"
#include "project/proposal.h"
#include "project/session.h"
#include "ui/app.h"
#include "ui/piano.h"
#include "ui/tracker_holds.h"

using namespace ion;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// ---- piano ------------------------------------------------------------------

TEST_CASE("piano: Renoise layout, octaves, velocity") {
  ui::Piano p("zsxdcvgbhnjm,l.;/", "q2w3er5t6y7ui9o0p", 300);
  const auto t0 = Clock::now();
  auto n = p.press('z', t0);
  REQUIRE(n);
  CHECK(n->note == 60);  // C3 at the default octave
  CHECK(n->velocity == 100);
  CHECK(p.press('s', t0)->note == 61);
  CHECK(p.press('/', t0)->note == 76);  // E above the next C: 17 keys
  CHECK(p.press('q', t0)->note == 72);  // upper row starts an octave higher
  CHECK(p.press('p', t0)->note == 88);
  CHECK_FALSE(p.press('S', t0));        // capitals are shortcuts
  CHECK_FALSE(p.press('a', t0));        // not a piano key
  p.setOctave(2);
  CHECK(p.press('x', t0 + std::chrono::seconds(1))->note == 50);
  p.setOctave(20);
  CHECK(p.octave() == 8);
  CHECK_FALSE(p.press('/', t0 + std::chrono::seconds(2)));  // above 127
  p.cycleVelocity();
  CHECK(p.velocity() == 127);
  p.cycleVelocity();
  CHECK(p.velocity() == 64);
}

TEST_CASE("piano: gate length and auto-repeat") {
  ui::Piano p("zsxdcvgbhnjm,l.;/", "q2w3er5t6y7ui9o0p", 300);
  const auto t0 = Clock::now();
  REQUIRE(p.press('c', t0));
  CHECK(p.expired(t0 + std::chrono::milliseconds(299)).empty());
  const auto off = p.expired(t0 + std::chrono::milliseconds(300));
  REQUIRE(off.size() == 1);
  CHECK(off[0] == 64);
  // Holding the key: X's first repeat (~500 ms) can't be told from a second tap,
  // so it plays once more; the 20 Hz repeats after it are ignored.
  CHECK(p.press('c', t0 + std::chrono::milliseconds(500)));
  for (int i = 1; i < 10; ++i) CHECK_FALSE(p.press('c', t0 + std::chrono::milliseconds(500 + 50 * i)));
  // Fast deliberate taps (100 ms apart) all play.
  const auto t1 = t0 + std::chrono::seconds(2);
  for (int i = 0; i < 4; ++i) CHECK(p.press('v', t1 + std::chrono::milliseconds(100 * i)));
  // A fresh press later plays again.
  CHECK(p.press('c', t0 + std::chrono::seconds(3)));
  CHECK(p.releaseAll().size() == 2);  // c and v are still sounding
}

// ---- snapshots ------------------------------------------------------------------

namespace {

// Each process owns a separate fixed-width directory. Native and instrumented
// tests may exercise the sample browser at the same time.
struct SnapshotFolder {
  fs::path path;
  SnapshotFolder() {
    char folder[] = "/tmp/ion-XXXXXX";
    if (!::mkdtemp(folder)) throw std::runtime_error("could not create snapshot workspace");
    path = fs::path(folder) / "shot";
    fs::create_directory(path);
  }
  ~SnapshotFolder() {
    std::error_code ignored;
    fs::remove_all(path.parent_path(), ignored);
  }
};
const fs::path& snapshotRoot() {
  static SnapshotFolder folder;
  return folder.path;
}

std::string mask(std::string s) {
  const auto root = snapshotRoot().string();
  for (auto at = s.find(root); at != std::string::npos; at = s.find(root, at + root.size()))
    s.replace(at, root.size(), "/tmp/ion-ui-snapshot");
  // The version line changes with every commit; keep the layout, drop the text.
  const std::string v = versionLine();
  std::string placeholder = "ion VERSION";
  placeholder.resize(v.size(), ' ');
  for (auto at = s.find(v); at != std::string::npos; at = s.find(v, at)) s.replace(at, v.size(), placeholder);
  // DSP load depends on the build (sanitizers, debug): always show it as 0%.
  s = std::regex_replace(s, std::regex("cpu [0-9]%"), "cpu 0%");
  s = std::regex_replace(s, std::regex(" [0-9]% no audio"), " 0% no audio");
  return s;
}

// A small FM library of generated voices (no copyrighted data), imported the
// way a user would.
void makeLibrary(const fs::path& root) {
  const char* names[] = {"BASS 1", "SYN-BAS 4", "SLAP BASS", "SUB BASS 2", "E.PIANO 1", "RHODES MK1", "STRINGS 1", "BRASS 1",
                         "TUB BELLS", "KOTO", "FLUTE 1", "VOICE 1", "SYN-LEAD 1", "E.ORGAN 1", "WARM PAD", "TAKE OFF"};
  std::vector<syx::Voice> voices;
  for (int i = 0; i < 16; ++i) {
    syx::Voice v = syx::initVoice();
    for (std::size_t b = 0; b < 145; ++b) v[b] = static_cast<uint8_t>((b * 37 + static_cast<std::size_t>(i) * 11) % 100);
    v = syx::normalize(v);
    v[134] = static_cast<uint8_t>(i == 1 ? 4 : i * 2);  // SYN-BAS 4 on algorithm 5, as in the mockup
    char n[11];
    std::snprintf(n, sizeof n, "%-10s", names[i]);
    std::copy(n, n + 10, v.begin() + 145);
    voices.push_back(v);
  }
  const auto bank = syx::makeBanks(voices).at(0);
  fs::create_directories(root / "syx");
  std::string error;
  writeFileAtomic(root / "syx" / "cart_17.syx", std::string(bank.begin(), bank.end()), error);
  const Paths paths = Paths::under(root);
  FmLibrary::import(paths.libraryFile(), root / "syx", paths.importLog());
}

// Generated one-shots for the drum screen (no third-party audio): decaying
// sines and noise of set lengths, so the durations in the list are fixed.
void makeSamples(const fs::path& root) {
  struct File {
    const char* path;
    double seconds, hz;
    bool noise;
    unsigned rate;
  };
  const File files[] = {
      {"garage/kicks/kick_deep_01.wav", 0.61, 50, false, 44100},  {"garage/kicks/kick_garage_01.wav", 0.37, 60, false, 44100},
      {"garage/kicks/kick_sub_01.wav", 0.88, 40, false, 48000},    {"garage/kicks/kick_tight_01.wav", 0.31, 70, false, 44100},
      {"garage/kicks/kick_tight_02.wav", 0.29, 72, false, 44100},  {"garage/kicks/kick_tight_03.wav", 0.42, 65, false, 44100},
      {"garage/kicks/kick_tight_10.wav", 0.33, 68, false, 44100},  {"garage/hats/hat_closed.wav", 0.12, 0, true, 48000},
      {"garage/hats/hat_open.wav", 0.74, 0, true, 48000},          {"garage/perc/clap_room.wav", 0.35, 0, true, 44100},
      {"garage/perc/snare_rim.wav", 0.22, 180, false, 44100},      {"garage/perc/shaker.wav", 0.18, 0, true, 44100},
      {"garage/perc/rim.wav", 0.09, 400, false, 44100},            {"garage/perc/tom_low.wav", 0.55, 90, false, 44100},
      {"garage/perc/perc_wood.wav", 0.16, 700, false, 44100},
  };
  uint32_t seed = 1;
  for (const File& f : files) {
    wav::Audio a;
    a.channels = 1;
    a.sampleRate = f.rate;
    const auto n = static_cast<std::size_t>(f.seconds * f.rate);
    a.samples.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
      const double t = static_cast<double>(i) / f.rate;
      seed = seed * 1664525u + 1013904223u;
      const double src = f.noise ? (static_cast<double>(seed >> 8) / 8388608.0 - 1.0) : std::sin(2 * 3.14159265 * f.hz * t);
      a.samples[i] = static_cast<float>(0.8 * src * std::exp(-t * 6 / f.seconds));
    }
    fs::create_directories((root / f.path).parent_path());
    std::string error;
    wav::write(root / f.path, a, error);
  }
}

struct SnapshotRig {
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Config config;
  std::unique_ptr<Session> owned = [this] {
    for (const auto& entry : fs::directory_iterator(snapshotRoot())) fs::remove_all(entry.path());
    makeLibrary(snapshotRoot());
    return std::make_unique<Session>(*module, Paths::under(snapshotRoot()), config);
  }();
  Session& session = *owned;

  SnapshotRig() {
    config.autosaveMinutes = 0;
    std::string error;
    REQUIRE(session.openLibrary(error));
    session.newProject("snapshot");
    session.setEngine(0, EngineType::Fm);
    syx::Voice v{};
    v[5 * 21 + 16] = 99;
    v[134] = 4;
    v[135] = 6;
    v[144] = 24;
    const char name[] = "SNAP TEST ";
    std::copy(name, name + 10, v.begin() + 145);
    session.setVoice(0, v, "unit");
    session.setEngine(2, EngineType::Fm);
    // Track 3 browses the library: SYN-BAS 4, a favourite with tags and macro
    // edits, in the program list, with a CC on Bright (the FMBrowser mockup).
    FmLibrary& lib = *session.library();
    const FmPatch* synbas = nullptr;
    for (const FmPatch& p : lib.patches())
      if (p.name == "SYN-BAS 4") synbas = &p;
    REQUIRE(synbas);
    const int64_t id = synbas->id;
    lib.setFavourite(id, true);
    lib.setTags(id, {"bass", "garage"});
    for (const FmPatch& p : lib.patches())
      if (p.name == "BASS 1") lib.setFavourite(p.id, true);
    session.loadPatch(2, *lib.find(id));
    session.toggleProgram(lib.find(id)->voice, "cart_17");
    session.setParam({2, static_cast<uint16_t>(kEngineParamBase + FmEngine::kBright)}, 12.0f);
    session.setParam(engineParamRef(2, FmEngine::kAmpRelease), 800.0f);
    session.addMapping(0, 74, {2, static_cast<uint16_t>(kEngineParamBase + FmEngine::kBright)});
    session.setParam({0, kPan}, -0.3f);
    session.setParam({0, kB1Gain}, 6.0f);
    session.setParam({0, kHpOn}, 1.0f);
    session.setParam({2, kFader}, -9.0f);
    session.setParam({2, kMute}, 1.0f);

    // Track 3's inserts and sends (the FX mockup): compressor and chorus, sends to both buses.
    session.setInsert(2, 0, EffectType::Compressor);
    session.setInsert(2, 1, EffectType::Chorus);
    session.setParam({2, kSendA}, -12.0f);
    session.setParam({2, kSendB}, -8.0f);
    session.setParam({kReverbScope, kFader}, -4.5f);
    session.setParam(insertOnRef(kMasterScope, 0), 1.0f);

    // Track 4: a drum kit (the DrumKit mockup), from generated samples.
    makeSamples(snapshotRoot() / "samples");
    config.sampleRoots = {(snapshotRoot() / "samples").string()};
    session.setEngine(3, EngineType::Drum);
    const char* pads[] = {"kicks/kick_tight_03", "kicks/kick_sub_01", "perc/clap_room", "perc/snare_rim",
                          "hats/hat_closed",     "hats/hat_open",     "perc/shaker",    "perc/rim",
                          "perc/tom_low",        "perc/perc_wood",    "perc/cowbell"};  // cowbell.wav doesn't exist
    for (int i = 0; i < 11; ++i)
      session.setPadSample(3, i, (snapshotRoot() / "samples" / "garage" / (std::string(pads[i]) + ".wav")).string());
    auto pad = [&](int p, int q, float value) { session.setParam(engineParamRef(3, DrumEngine::param(p, q)), value); };
    pad(0, DrumEngine::kLevel, -3);
    pad(0, DrumEngine::kDecay, 420);
    pad(0, DrumEngine::kFilter, DrumEngine::kLowPass);
    pad(0, DrumEngine::kCutoff, 8200);
    pad(0, DrumEngine::kReso, 0.12f);
    pad(0, DrumEngine::kVelAmp, 0.8f);
    pad(0, DrumEngine::kDrive, 0.15f);
    pad(4, DrumEngine::kChoke, 1);
    pad(5, DrumEngine::kChoke, 1);
    pad(1, DrumEngine::kTune, -2);
    session.addMapping(3, 71, engineParamRef(3, DrumEngine::param(0, DrumEngine::kDecay)));
    REQUIRE(session.saveKit(3, "Garage 02", error));

    // Track 2: CHIP, a 25% pulse folded and crunched.
    session.setEngine(1, EngineType::Chip);
    session.setParam(engineParamRef(1, ChipEngine::kShape), ChipEngine::kPulse25);
    session.setParam(engineParamRef(1, ChipEngine::kSize), 24);
    session.setParam(engineParamRef(1, ChipEngine::kWarp), 0.4f);
    session.setParam(engineParamRef(1, ChipEngine::kBits), 4);
    session.setParam(engineParamRef(1, ChipEngine::kRate), 16000);

    // Track 5: ACID, squelchy, a CC on cutoff.
    session.setEngine(4, EngineType::Acid);
    session.setParam(engineParamRef(4, AcidEngine::kCutoff), 620);
    session.setParam(engineParamRef(4, AcidEngine::kResonance), 0.85f);
    session.setParam(engineParamRef(4, AcidEngine::kEnvMod), 0.7f);
    session.addMapping(4, 74, engineParamRef(4, AcidEngine::kCutoff));

    // Track 7: Plaits on String machine (the Plaits mockup), CCs 20-22 on the macros.
    session.setEngine(6, EngineType::Plaits);
    auto pl = [&](int p, float value) { session.setParam(engineParamRef(6, p), value); };
    pl(PlaitsEngine::kModel, 22);
    pl(PlaitsEngine::kHarmonics, 0.38f);
    pl(PlaitsEngine::kTimbre, 0.68f);
    pl(PlaitsEngine::kMorph, 0.40f);
    pl(PlaitsEngine::kLpgDecay, 0.55f);
    pl(PlaitsEngine::kAux, 0.3f);
    session.addMapping(6, 20, engineParamRef(6, PlaitsEngine::kHarmonics));
    session.addMapping(6, 21, engineParamRef(6, PlaitsEngine::kTimbre));
    session.addMapping(6, 22, engineParamRef(6, PlaitsEngine::kMorph));
    // …and its modulation: LFO 1 (synced triangle) on timbre, envelope 1 on morph.
    session.setModTarget(6, 0, engineParamRef(6, PlaitsEngine::kTimbre));
    session.setParam(routeRef(6, 0, kRouteSource), kSrcLfo1);
    session.setParam(routeRef(6, 0, kRouteDepth), 0.3f);
    session.setParam(lfoRef(6, 0, kLfoShape), kLfoTriangle);
    session.setParam(lfoRef(6, 0, kLfoSync), 1);
    session.setModTarget(6, 1, engineParamRef(6, PlaitsEngine::kMorph));
    session.setParam(routeRef(6, 1, kRouteSource), kSrcEnv1);
    session.setParam(routeRef(6, 1, kRouteDepth), -0.4f);
    session.setParam(modEnvRef(6, 0, kMEnvAttack), 40);
    session.setParam(modEnvRef(6, 0, kMEnvDecay), 800);
    session.setParam(modEnvRef(6, 0, kMEnvSustain), 0.3f);

    // Track 6: a sampler with a 4-bar resampled loop that knows its tempo (the Sampler mockup).
    {
      wav::Audio loop;
      loop.channels = 2;
      const int frames = static_cast<int>(4 * 4 * 60.0 / 124.0 * 48000);
      loop.samples.resize(2 * static_cast<std::size_t>(frames));
      for (int i = 0; i < frames; ++i) {
        const double tm = i / 48000.0, beat = std::fmod(tm * 124.0 / 60.0, 4.0);
        const double env = beat < 0.05 ? beat / 0.05 : std::max(0.35, 1 - (beat - 0.05) * 0.2);
        const float x = static_cast<float>(0.6 * env * std::sin(2 * 3.14159265 * 220 * tm));
        loop.samples[2 * static_cast<std::size_t>(i)] = x;
        loop.samples[2 * static_cast<std::size_t>(i) + 1] = x;
      }
      // Outside the sample root, so the drum screen's scripted keys never walk into it.
      const fs::path f = snapshotRoot() / "recordings" / "chords_124bpm_4bar.wav";
      fs::create_directories(f.parent_path());
      REQUIRE(wav::write(f, loop, error));
      REQUIRE(writeFileAtomic(snapshotRoot() / "recordings" / "chords_124bpm_4bar.json",
                              R"({"ion_recording": 1, "tempo": 124.0, "bars": 4, "sources": "tracks 3 + 6"})", error));
      session.setEngine(5, EngineType::Sampler);
      session.setPadSample(5, 0, f.string());
      auto sp = [&](int p, float value) { session.setParam(engineParamRef(5, p), value); };
      sp(SamplerEngine::kLoop, SamplerEngine::kLoopForward);
      sp(SamplerEngine::kAmpAttack, 4);
      sp(SamplerEngine::kAmpDecay, 300);
      sp(SamplerEngine::kAmpSustain, 0.8f);
      sp(SamplerEngine::kAmpRelease, 220);
      sp(SamplerEngine::kFilter, SamplerEngine::kLp24);
      sp(SamplerEngine::kCutoff, 6400);
      sp(SamplerEngine::kReso, 0.18f);
      sp(SamplerEngine::kEnvAmount, 0.2f);
      sp(SamplerEngine::kLfoSync, 1);
      sp(SamplerEngine::kLfoCutoff, 0.15f);
      session.addMapping(5, 74, engineParamRef(5, SamplerEngine::kCutoff));
      session.addMapping(5, 71, engineParamRef(5, SamplerEngine::kReso));
    }
    REQUIRE(session.waitForSamples());
    std::vector<float> buf(2 * 256);
    module->process(buf.data(), 256);
    session.tick();
  }
};

// The help page shows ion's version, which changes with every release.
std::string withoutVersion(const std::string& frame) {
  static const std::regex version(R"(ion \d+\.\d+\.\d+(-dev\.\d+)? *)");
  return std::regex_replace(frame, version, "ion VERSION ");
}

void checkSnapshot(const std::string& name, const std::string& shown) {
  const std::string frame = withoutVersion(shown);
  const fs::path golden = fs::path(ION_TEST_DATA_DIR) / "ui" / (name + ".txt");
  const char* update = std::getenv("ION_UPDATE_GOLDEN");
  if ((update && *update == '1') || !fs::exists(golden)) {
    std::string error;
    REQUIRE(writeFileAtomic(golden, frame, error));
    WARN_MESSAGE(false, "wrote " << golden.string() << " — review and commit it");
    return;
  }
  std::string expected;
  REQUIRE(readFile(golden, expected));
  INFO("snapshot " << name << " changed (ION_UPDATE_GOLDEN=1 to accept):\n" << frame);
  CHECK(frame == expected);
}

}  // namespace

TEST_CASE("ui snapshots: every screen at the handoff's sizes") {
  SnapshotRig r;
  struct Case {
    const char* name;
    ui::ScreenId screen;
    int w, h;
    bool piano = false, help = false;
    int track = 0;
    std::vector<std::string> keys = {};
  };
  // Into garage/kicks/ and down to kick_tight_03 (which previews).
  const std::vector<std::string> kIntoKicks = {"Return", "Down", "Return", "Down", "Return", "Down", "Down", "Down", "Down", "Down"};
  // Rec: tracks 3 and 6, four bars, sliced on chord changes onto pads 13-16 of track 4.
  std::vector<std::string> kRecSetup = {"Right", "Down", "Right", "Right", "Return", "Right", "Right", "Right", "Return",
                                        "Down", "Down", "Down", "Down", "Right", "Right", "Down", "Right", "Right", "Right", "Down"};
  for (int i = 0; i < 12; ++i) kRecSetup.push_back("Right");
  const Case cases[] = {
      {"studio_tracker_80x24", ui::ScreenId::Tracker, 80, 24},
      {"studio_tracker_140x40", ui::ScreenId::Tracker, 140, 40},
      {"studio_chords_80x24", ui::ScreenId::Chords, 80, 24},
      {"studio_pads_80x24", ui::ScreenId::Chords, 80,24,false,false,6,{"y","r","Right","J","Dbmaj9(#11)/Ab","Return"}},
      {"studio_pads_136x36", ui::ScreenId::Chords, 136,36,false,false,6,{"y","Right","k"}},
      {"studio_cues_80x24", ui::ScreenId::Tracker, 80, 24, false, false, 2,
        {"^N","n","Reference","Return","a","Listen again","Return","g","4 12","Return","o","Mix","Return","y","Check the tail","Return"}},
      {"studio_cues_120x35", ui::ScreenId::Tracker, 120, 35, false, false, 2,
        {"^N","n","Reference","Return","i","Check peaks","Return","a","Listen again","Return","g","4 12","Return",
         "o","Mix","Return","e","Compare the return with and without the extra insert.","Return","y","Check the tail","Return"}},
      {"studio_play_80x24", ui::ScreenId::Chords, 80, 24, false, false, 6, {"t","t","t","G","3","f","Right","t"}},
      {"studio_play_120x35", ui::ScreenId::Chords, 120, 35, false, false, 6, {"t","t","t","t","G","6","f","J","Right","t","Right","Up","a"}},
      {"studio_take_80x24", ui::ScreenId::Chords, 80, 24, false, false, 6, {"F3", "Tab", "t"}},
      {"studio_builder_80x24", ui::ScreenId::Chords, 80, 24, false, false, 0, {"u", "4", "5"}},
      {"studio_builder_120x35", ui::ScreenId::Chords, 120, 35, false, false, 6, {"u", "4", "5", "6", "ShiftRight", "7"}},
      {"studio_automation_100x30", ui::ScreenId::Automation, 100, 30},
      {"studio_bend_80x24", ui::ScreenId::Automation, 80, 24, false, false, 6, {"Y","a","Down","+"}},
      {"studio_pressure_100x30", ui::ScreenId::Automation, 100, 30, false, false, 6, {"f","Y","Y","Y","F9"}},
      {"studio_overdub_80x24", ui::ScreenId::Tracker, 80, 24, false, false, 6, {"J","Q","Y","F9"}},
      {"studio_controls_80x24", ui::ScreenId::Automation, 80, 24, false, false, 6, {"n","p","l","a","i","t","s"}},
      {"studio_controls_110x32", ui::ScreenId::Automation, 110, 32, false, false, 6, {"n","b","e","l","l"}},
      {"studio_clips_100x30", ui::ScreenId::Clips, 100, 30},
      {"studio_arrange_100x30", ui::ScreenId::Arrange, 100, 30},
      {"studio_overview_80x24", ui::ScreenId::Arrange, 80,24,false,false,2,{"H","z","Right","ShiftRight"}},
      {"studio_overview_132x38", ui::ScreenId::Arrange,132,38,false,false,2,{"H"}},
      {"studio_punch_80x24", ui::ScreenId::Arrange, 80,24,false,false,2,{"H","z","Right","ShiftRight","P"}},
      {"studio_master_100x30", ui::ScreenId::Master, 100, 30},
      {"studio_monitor_80x24", ui::ScreenId::Master, 80, 24, false, false, 0, {"a","a","i","h","+"}},
      {"studio_export_80x24", ui::ScreenId::Export, 80, 24},
      {"tracks_130x36", ui::ScreenId::Tracks, 130, 36},
      {"tracks_80x24", ui::ScreenId::Tracks, 80, 24},
      {"tracks_60x35", ui::ScreenId::Tracks, 60, 35},
      {"tracks_200x50", ui::ScreenId::Tracks, 200, 50},
      {"mixer_130x36", ui::ScreenId::Mixer, 130, 36},
      {"mixer_80x24", ui::ScreenId::Mixer, 80, 24},
      {"mixer_60x35", ui::ScreenId::Mixer, 60, 35},
      {"studio_routing_80x24", ui::ScreenId::Mixer, 80, 24, false, false, 0, {"o","x","Down","x","Right"}},
      {"studio_groups_100x29", ui::ScreenId::Mixer, 100, 29, false, false, 0, {"g","Right"}},
      {"studio_return_fx_80x24", ui::ScreenId::Fx, 80, 24, false, false, 0, {"G","Down"}},
      {"instrument_130x36", ui::ScreenId::Instrument, 130, 36},
      {"fm_browser_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 2},
      {"fm_browser_80x24", ui::ScreenId::Instrument, 80, 24, false, false, 2},
      {"fm_browser_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 2},
      {"tracks_fm_130x36", ui::ScreenId::Tracks, 130, 36, false, false, 2},
      {"settings_130x36", ui::ScreenId::Settings, 130, 36},
      {"settings_60x35", ui::ScreenId::Settings, 60, 35},
      {"library_130x36", ui::ScreenId::Library, 130, 36},
      {"guide_80x24", ui::ScreenId::Chords, 80, 24, false, true},
      {"help_130x36", ui::ScreenId::Tracks, 130, 36, false, true},
      {"piano_60x35", ui::ScreenId::Tracks, 60, 35, true, false},
      {"tracks_drum_130x36", ui::ScreenId::Tracks, 130, 36, false, false, 3},
      {"drum_roots_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 3},
      {"drum_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 3, kIntoKicks},
      {"drum_80x24", ui::ScreenId::Instrument, 80, 24, false, false, 3, kIntoKicks},
      {"drum_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 3, {"Tab"}},
      {"drum_params_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 3, {"Tab", "Tab", "Down", "Down"}},
      {"drum_params_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 3, {"Tab", "Tab", "Down", "Down"}},
      {"piano_drum_130x36", ui::ScreenId::Instrument, 130, 36, true, false, 3},
      {"fx_130x36", ui::ScreenId::Fx, 130, 36, false, false, 2, {"Down", "Down", "Down", "Down", "Down", "Down", "Down", "Tab", "Down"}},
      {"fx_80x24", ui::ScreenId::Fx, 80, 24, false, false, 2},
      {"fx_60x35", ui::ScreenId::Fx, 60, 35, false, false, 2},
      {"fx_picker_130x36", ui::ScreenId::Fx, 130, 36, false, false, 2, {"Down", "Down", "Return"}},
      {"sampler_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 5},
      {"sampler_80x24", ui::ScreenId::Instrument, 80, 24, false, false, 5},
      {"sampler_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 5},
      {"sampler_loop_zoom_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 5, {"Down", "Down", "Down", "Down", "z"}},
      {"sampler_browse_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 5, {"o"}},
      {"tracks_sampler_130x36", ui::ScreenId::Tracks, 130, 36, false, false, 5},
      {"plaits_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 6},
      {"plaits_80x24", ui::ScreenId::Instrument, 80, 24, false, false, 6, {"Tab", "Down", "Down", "Down", "Down"}},
      {"plaits_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 6},
      {"plaits_params_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 6, {"Tab", "Down"}},
      {"plaits_6op_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 6, {"Up", "Up", "Up", "Up"}},
      {"tracks_plaits_130x36", ui::ScreenId::Tracks, 130, 36, false, false, 6},
      {"acid_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 4},
      {"chip_130x36", ui::ScreenId::Instrument, 130, 36, false, false, 1},
      {"chip_80x24", ui::ScreenId::Instrument, 80, 24, false, false, 1, {"Up", "Up"}},
      {"chip_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 1},
      {"acid_80x24", ui::ScreenId::Instrument, 80, 24, false, false, 4, {"Down", "Down", "Down", "Down", "Down", "Down", "Down", "Down"}},
      {"acid_60x35", ui::ScreenId::Instrument, 60, 35, false, false, 4},
      {"mod_130x36", ui::ScreenId::Mod, 130, 36, false, false, 6},
      {"mod_80x24", ui::ScreenId::Mod, 80, 24, false, false, 6},
      {"mod_60x35", ui::ScreenId::Mod, 60, 35, false, false, 6, {"Tab", "Down", "Down"}},
      {"mod_picker_130x36", ui::ScreenId::Mod, 130, 36, false, false, 6, {"Down", "Down", "Return", "e", "n", "v"}},
      {"library_kits_130x36", ui::ScreenId::Library, 130, 36, false, false, 3, {"Tab", "Down", "Down", "Right"}},
      {"rec_130x36", ui::ScreenId::Rec, 130, 36, false, false, 0, kRecSetup},
      {"rec_80x24", ui::ScreenId::Rec, 80, 24, false, false, 0, kRecSetup},
      {"rec_60x35", ui::ScreenId::Rec, 60, 35, false, false, 0, kRecSetup},
      {"rec_master_130x36", ui::ScreenId::Rec, 130, 36},
      {"studio_wave_80x24", ui::ScreenId::Clips, 80, 24, false, false, 5, {"k","z","K","Q","+"}},
      {"studio_wave_132x36", ui::ScreenId::Clips, 132, 36, false, false, 5, {"drag:26,6,91,6","r","f","f"}},
  };
  for (const Case& c : cases) {
    if (std::string_view(c.name).starts_with("studio_wave_")) {
      auto song=r.session.song();
      auto& clips=song.patterns.front().clips;
      clips.clear();
      clips.push_back({(snapshotRoot() / "recordings" / "chords_124bpm_4bar.wav").string(),5,0,64});
      std::string error;
      REQUIRE(r.session.setSong(song,"test clips",error));
      REQUIRE(r.session.waitForSamples());
    }
    if (c.screen == ui::ScreenId::Rec) r.session.recSetup() = RecSetup{};  // each case from the defaults
    r.session.setParam(engineParamRef(6, PlaitsEngine::kModel), 22);       // the Plaits cases move the model
    const std::string frame = mask(ui::snapshot(r.session, *r.module, c.screen, c.w, c.h, c.piano, c.help, c.track, c.keys));
    // Never wider than the terminal.
    std::size_t start = 0;
    for (std::size_t nl = frame.find('\n'); nl != std::string::npos; nl = frame.find('\n', start)) {
      int cells = 0;
      for (std::size_t i = start; i < nl; ++i) cells += (static_cast<unsigned char>(frame[i]) & 0xC0) != 0x80;
      CHECK_MESSAGE(cells <= c.w, c.name << " line too wide");
      start = nl + 1;
    }
    checkSnapshot(c.name, frame);
  }
}

// ---- the import prompt (0.2.1: a wrong folder used to fail quietly) ----

#include "ui/screens.h"

TEST_CASE("import prompt: a folder that doesn't exist asks again; a real one starts the import") {
  const fs::path root = fs::temp_directory_path() / "ion-import-prompt";
  fs::remove_all(root);
  fs::create_directories(root / "banks" / "dx7");
  auto module = std::make_unique<Module>();
  Config config;
  Session session(*module, Paths::under(root), config);
  ui::Context ctx(session, *module, nullptr, nullptr);

  ui::requestImport(ctx);
  REQUIRE(ctx.request == ui::Context::Request::Prompt);
  CHECK(ctx.promptPath);
  REQUIRE(ctx.promptDone);

  auto submit = [&](const std::string& text) {
    auto done = std::move(ctx.promptDone);
    ctx.request = ui::Context::Request::None;
    done(ctx, text);
  };
  submit((root / "nope").string());
  CHECK(ctx.request == ui::Context::Request::Prompt);  // asked again…
  CHECK(ctx.promptTitle.rfind("Not found", 0) == 0);  // …saying why
  CHECK(ctx.promptInitial == (root / "nope").string());  // with the text kept to fix
  REQUIRE(ctx.promptDone);

  submit((root / "banks").string() + "  ");  // trailing spaces are forgiven
  CHECK(ctx.request == ui::Context::Request::Import);
  CHECK(ctx.importPath == (root / "banks").string());
  fs::remove_all(root);
}

TEST_CASE("import: a failed or empty import is still written to the log") {
  const fs::path root = fs::temp_directory_path() / "ion-import-log";
  fs::remove_all(root);
  fs::create_directories(root / "empty");
  const Paths paths = Paths::under(root);
  const ImportReport missing = FmLibrary::import(paths.libraryFile(), root / "missing", paths.importLog());
  CHECK_FALSE(missing.error.empty());
  const ImportReport empty = FmLibrary::import(paths.libraryFile(), root / "empty", paths.importLog());
  CHECK(empty.error.empty());
  CHECK(empty.files == 0);
  std::string log;
  REQUIRE(readFile(paths.importLog(), log));
  CHECK(log.find("failed: no such file or folder") != std::string::npos);
  CHECK(log.find("no .syx or .snd files") != std::string::npos);
  fs::remove_all(root);
}

TEST_CASE("mixer: m and s act on the selected strip; returns mute but don't solo") {
  SnapshotRig r;
  // Strips: 8 tracks, then D, R, M. From track 1, eight steps right is D.
  const std::vector<std::string> toDelay = {"Right", "Right", "Right", "Right", "Right", "Right", "Right", "Right"};
  auto keys = toDelay;
  keys.push_back("m");
  keys.push_back("s");
  ui::snapshot(r.session, *r.module, ui::ScreenId::Mixer, 130, 36, false, false, 0, keys);
  CHECK(r.session.param({kDelayScope, kMute}) == 1.0f);
  CHECK(r.session.param({kDelayScope, kSolo}) == 0.0f);
  CHECK(r.session.param({0, kMute}) == 0.0f);
  CHECK(r.session.param({7, kSolo}) == 0.0f);
  // On a track, m mutes that track.
  ui::snapshot(r.session, *r.module, ui::ScreenId::Mixer, 130, 36, false, false, 0, {"Right", "m"});
  CHECK(r.session.param({1, kMute}) == 1.0f);
}

// ---- the mouse (D-55) and undo (D-54) ----

// Where `needle` is drawn in a frame: its first cell (column, row).
std::pair<int, int> cellOf(const std::string& frame, const std::string& needle) {
  int y = 0;
  std::size_t start = 0;
  while (start < frame.size()) {
    const std::size_t nl = frame.find('\n', start);
    const std::string line = frame.substr(start, nl - start);
    if (const std::size_t at = line.find(needle); at != std::string::npos) {
      int x = 0;
      for (std::size_t i = 0; i < at; ++i) x += (static_cast<unsigned char>(line[i]) & 0xC0) != 0x80;
      return {x, y};
    }
    if (nl == std::string::npos) break;
    start = nl + 1;
    ++y;
  }
  FAIL("not on screen: " << needle);
  return {-1, -1};
}

std::string at(const char* what, std::pair<int, int> c, int dx = 0) {
  return std::string(what) + ":" + std::to_string(c.first + dx) + "," + std::to_string(c.second);
}

TEST_CASE("studio groups: mouse navigation and confirmation are separate in the matrix") {
  SnapshotRig r;
  auto& s=r.session;
  auto screen=[&](const std::vector<std::string>& keys) {
    return ui::snapshot(s, *r.module, ui::ScreenId::Mixer, 112, 32, false, false, 0, keys);
  };
  const auto open=at("click",cellOf(screen({}),"Routing"));
  const auto grid=screen({open});
  const auto group=cellOf(grid,"Group 2");
  const auto row=cellOf(grid," 3 M FM");
  auto cell=std::pair{group.first,row.second};
  auto cursor=screen({open,at("click",cell)});
  CHECK(cursor.find("Track 3 → Group 2")!=std::string::npos);
  CHECK(s.param({2,kOutput})==0);
  auto route=screen({open,at("dclick",cell)});
  CHECK(s.param({2,kOutput})==2);
  CHECK(s.param({0,kOutput})==0);
  CHECK(route.find("Group 2")!=std::string::npos);
  screen({"^Z"});
  CHECK(s.param({2,kOutput})==0);
}

TEST_CASE("mouse: tabs, rows, double-click, wheel and drag do what their keys do") {
  SnapshotRig r;
  Session& s = r.session;
  const std::string tracks = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36);

  // The header's workspaces and pages are buttons.
  const std::string mixer = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("click", cellOf(tracks, " Mix "), 1)});
  CHECK(mixer.find("EQ · Track 1") != std::string::npos);
  const std::string bus = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0,
                                       {at("click", cellOf(tracks, " Mix "), 1), at("click", cellOf(mixer, "Bus"))});
  CHECK(bus.find("Input trim") != std::string::npos);

  // A click on a track row selects it (the mixer's EQ follows the selected track).
  const auto row3 = cellOf(tracks, " 3  03");
  const std::string sel = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("click", row3)});
  CHECK(sel.find("Track 3 · FM") != std::string::npos);

  // Dragging sideways on a row moves its fader one step per cell; the wheel on a value changes it.
  const float before = s.param({2, kFader});
  ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("drag", row3, 0) + "," + std::to_string(row3.first + 3)});
  CHECK(s.param({2, kFader}) > before);
  const float dragged = s.param({2, kFader});
  CHECK(s.undo() == "Track 3 · Fader");  // one drag, one step
  CHECK(s.param({2, kFader}) == before);
  (void)dragged;

  // Double-click on an empty track opens the list of sounds.
  const auto row8 = cellOf(tracks, " 8  08");
  const std::string picker = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("dclick", row8)});
  CHECK(picker.find("SOUNDS   Track 8 Empty") != std::string::npos);

  // A hint is a button: "^K Find".
  const std::string help = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("click", cellOf(tracks, " ^K "))});
  CHECK(help.find("╭ Help") != std::string::npos);
  CHECK(help.find("Ctrl+K search") != std::string::npos);
  auto input = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, true, 0, {"Left"});
  CHECK(input.find("double-click") != std::string::npos);

  // The wheel over a value in the detail pane changes it.
  const std::string detail = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {"Tab"});
  const float pan = s.param({0, kPan});
  ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("wheelup", cellOf(detail, "pan "))});
  CHECK(s.param({0, kPan}) > pan);
}

TEST_CASE("pages: a tab works whatever is open, and Alt with the arrows turns pages") {
  SnapshotRig r;
  const auto view = [&](const std::vector<std::string>& keys) {
    return ui::snapshot(r.session, *r.module, ui::ScreenId::Tracker, 130, 36, false, false, 0, keys);
  };
  // From inside a panel with a search field that takes letters.
  const auto pool = view({"F2", "/", "x"});
  CHECK(pool.find("PATTERN POOL") != std::string::npos);
  CHECK(view({"F2", "/", "x", at("click", cellOf(pool, "Chords"))}).find("CHORDS") != std::string::npos);
  CHECK(view({"AltRight"}).find("AUDIO CLIPS") != std::string::npos);
  CHECK(view({"AltRight", "AltLeft"}).find("TRACKER") != std::string::npos);
  // The guide runs track edits and goes to tracks.
  view({"^K", "add a track", "Return"});
  CHECK(r.session.trackCount() == 9);
  view({"CtrlDown", "^K", "remove this track", "Return"});
  CHECK(r.session.trackCount() == 8);
  CHECK(r.session.undo() == "remove track 2");
  CHECK(r.session.trackCount() == 9);
}

TEST_CASE("keyboard: letters play notes, Alt or ` makes them shortcuts, Edit writes them") {
  SnapshotRig r;
  Session& s = r.session;
  const auto notes = [&] { return s.song().patterns[0].notes; };
  const auto keys = [&](const std::vector<std::string>& pressed, bool letters = true, int track = 0) {
    return ui::snapshot(s, *r.module, ui::ScreenId::Tracker, 130, 36, letters, false, track, pressed);
  };
  const auto original = notes();
  auto frame = keys({"z", "m"});
  CHECK(frame.find("♪ PLAY") != std::string::npos);
  CHECK(notes() == original);  // playing isn't writing
  CHECK(keys({"t"}).find("♪ PLAY") != std::string::npos);
  CHECK(keys({"Alt+t"}).find("♪ PLAY") == std::string::npos);  // the step text panel
  CHECK(keys({"`", "t"}).find("♪ PLAY") == std::string::npos);
  CHECK(keys({"`", "`"}).find("♪ PLAY") == std::string::npos);

  // An empty track, so what's written is all there is.
  s.addTracks();
  const int t = s.trackCount() - 1;
  s.setEngine(t, EngineType::Plaits);
  const auto mine = [&] {
    std::vector<Note> out;
    for (const auto& n : notes())
      if (n.track == t) out.push_back(n);
    return out;
  };
  frame = keys({"Escape", "z", "s", "]", "q", "a"}, true, t);
  CHECK(frame.find("♪ WRITE") != std::string::npos);
  auto written = mine();
  REQUIRE(written.size() == 4);
  CHECK(written[0].note == 60);
  CHECK(written[1].note == 61);
  CHECK(written[1].row == 1);
  CHECK(written[2].note == 84);
  CHECK(written[3].note == -1);
  // With the velocity column selected, digits are values and letters still notes.
  keys({"Escape", "Home", "Tab", "7", "3", "Down", "9", "z"}, true, t);
  written = mine();
  CHECK(written[0].velocity == 73);
  CHECK(written[1].velocity == 9);
  CHECK(written[1].note == 60);
  // Edit takes notes even where letters are otherwise shortcuts.
  keys({"Return", "End", "x"}, false, t);
  CHECK(mine().back().note == 62);
  s.undo();
}

TEST_CASE("keyboard: a note lasts as long as its key is held when that can be seen") {
  ui::Piano p("zsxdcvgbhnjm,l.;/", "q2w3er5t6y7ui9o0p", 300);
  std::string down = "z";
  p.watch([&](char key) { return down.find(key) != std::string::npos; });
  const auto t0 = Clock::now();
  const auto ms = [&](int n) { return t0 + std::chrono::milliseconds(n); };
  REQUIRE(p.press('z', t0));
  CHECK_FALSE(p.press('z', ms(500)));  // the terminal's repeats
  CHECK_FALSE(p.press('z', ms(550)));
  CHECK(p.expired(ms(5000)).empty());
  down = "x";
  REQUIRE(p.press('x', ms(5001)));
  CHECK(p.expired(ms(5002)) == std::vector<uint8_t>{60});
  down.clear();
  CHECK(p.expired(ms(5003)).empty());  // a tap still sounds for a moment
  CHECK(p.expired(ms(5030)) == std::vector<uint8_t>{62});
  CHECK_FALSE(p.holding());
}

TEST_CASE("tracks: every page draws and reaches a track past the eighth") {
  SnapshotRig r;
  Session& s = r.session;
  s.addTracks(32);
  for (ui::ScreenId id : {ui::ScreenId::Tracks, ui::ScreenId::Mixer, ui::ScreenId::Tracker, ui::ScreenId::Fx, ui::ScreenId::Settings,
                          ui::ScreenId::Rec, ui::ScreenId::Library, ui::ScreenId::Arrange, ui::ScreenId::Instrument, ui::ScreenId::Export})
    for (auto [w, h] : {std::pair{60, 24}, {80, 24}, {130, 36}}) CHECK(!ui::snapshot(s, *r.module, id, w, h, false, false, 37).empty());
  for (const std::vector<std::string>& keys : std::vector<std::vector<std::string>>{{"^O"}, {"^D"}, {"F2"}, {"^N"}, {"^B"}})
    CHECK(!ui::snapshot(s, *r.module, ui::ScreenId::Tracker, 80, 24, false, false, 37, keys).empty());
  CHECK(ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 80, 24, false, false, 37).find("38") != std::string::npos);
  CHECK(ui::snapshot(s, *r.module, ui::ScreenId::Mixer, 130, 36, false, false, 37, {"o"}).find("›") != std::string::npos);
  // Digits pick within the selected track's eight; a click on a header picks what it shows.
  CHECK(ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 37, {"1"}).find("Track 33") != std::string::npos);
  const auto tracker = ui::snapshot(s, *r.module, ui::ScreenId::Tracker, 130, 36, false, false, 20);
  CHECK(ui::snapshot(s, *r.module, ui::ScreenId::Tracker, 130, 36, false, false, 20, {at("click", cellOf(tracker, " 24 "), 2)}).find("Strip 24") !=
        std::string::npos);
  // Scrolled lists stay put under the pointer.
  const auto list = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 24, false, false, 37);
  const auto row = cellOf(list, "35  ");
  const auto picked = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 24, false, false, 37, {at("click", row)});
  CHECK(picked.find("Track 35") != std::string::npos);
  CHECK(cellOf(picked, "35  ") == row);
}

TEST_CASE("modulation: v on a value routes LFO 1 to it; the Mod screen edits it") {
  SnapshotRig r;
  Session& s = r.session;
  // Track 7's Plaits: Tab to the settings (Harmonics is first), v.
  const std::string frame = ui::snapshot(s, *r.module, ui::ScreenId::Instrument, 130, 36, false, false, 6, {"Tab", "v"});
  CHECK(frame.find("LFO 1 → Track 7 · PLTS Harmonics +25% (route 3)") != std::string::npos);
  CHECK(s.modTarget(6, 2) == engineParamRef(6, PlaitsEngine::kHarmonics));
  // A switch can't be modulated.
  const std::string no = ui::snapshot(s, *r.module, ui::ScreenId::Instrument, 130, 36, false, false, 6, {"Tab", "Down", "Down", "Down", "Down", "Down", "Down", "Down", "Down", "Down", "v"});
  CHECK(no.find("can't be modulated") != std::string::npos);
  // On the Mod screen: route 3 is selected with ↓↓; ] picks the next source, → adds depth, x clears it.
  ui::snapshot(s, *r.module, ui::ScreenId::Mod, 130, 36, false, false, 6, {"Down", "Down", "]", "Right"});
  CHECK(s.param(routeRef(6, 2, kRouteSource)) == static_cast<float>(kSrcLfo2));
  CHECK(s.param(routeRef(6, 2, kRouteDepth)) == doctest::Approx(0.26f));
  ui::snapshot(s, *r.module, ui::ScreenId::Mod, 130, 36, false, false, 6, {"Down", "Down", "x"});
  CHECK_FALSE(s.modTarget(6, 2));
  // The picker: ⏎ on an empty route, type to filter, ⏎ to choose.
  ui::snapshot(s, *r.module, ui::ScreenId::Mod, 130, 36, false, false, 6, {"Down", "Down", "Down", "Return", "f", "a", "d", "e", "r", "Return"});
  CHECK(s.modTarget(6, 3) == ParamRef{6, static_cast<uint16_t>(kFader)});
  CHECK(s.param(routeRef(6, 3, kRouteDepth)) == doctest::Approx(0.25f));
}

TEST_CASE("undo: Ctrl+Z and Ctrl+Y, and the header's buttons") {
  SnapshotRig r;
  Session& s = r.session;
  const float fader = s.param({0, kFader});
  ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {"Right", "Right", "m"});
  CHECK(s.param({0, kMute}) == 1.0f);
  CHECK(s.undoSteps() >= 2);
  std::string frame = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {"^Z"});
  CHECK(frame.find("undid Track 1 · Mute") != std::string::npos);
  CHECK(s.param({0, kMute}) == 0.0f);
  frame = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("click", cellOf(frame, "↶ undo"))});
  CHECK(frame.find("undid Track 1 · Fader") != std::string::npos);
  CHECK(s.param({0, kFader}) == fader);
  frame = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {at("click", cellOf(frame, "↷ redo"))});
  CHECK(frame.find("redid Track 1 · Fader") != std::string::npos);
  CHECK(s.param({0, kFader}) != fader);
  frame = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {"^Y"});
  CHECK(s.param({0, kMute}) == 1.0f);
  frame = ui::snapshot(s, *r.module, ui::ScreenId::Tracks, 130, 36, false, false, 0, {"^Y"});
  CHECK(frame.find("nothing to redo") != std::string::npos);
}

// ---- the Rec screen with a take running, and its slices ----

// This test runs real audio first, so the DSP load in the header can reach two
// digits (sanitizer builds): mask it and squeeze the header's spacing.
std::string steadyHeader(std::string frame) {
  frame = mask(frame);
  const std::size_t nl = frame.find('\n');
  std::string head = std::regex_replace(frame.substr(0, nl), std::regex("cpu [0-9]+%"), "cpu 0%");
  head = std::regex_replace(head, std::regex(" [0-9]+% no audio"), " 0% no audio");
  head = std::regex_replace(head, std::regex("  +"), "  ");
  return head + frame.substr(nl);
}

TEST_CASE("ui snapshots: a take recording, then its slices waiting for review") {
  const fs::path root = fs::temp_directory_path() / ("ion-ui-rec-" + std::to_string(std::random_device{}()));
  fs::create_directories(root);
  {
    auto module = std::make_unique<Module>();
    Config config;
    Session session(*module, Paths::under(root), config);
    session.newProject("resample");
    // Track 1: a sampler playing four bars of chords (C, A minor, F, G), each struck on the beat.
    wav::Audio a;
    a.channels = 1;
    a.samples.assign(4 * 96000, 0.0f);
    const int chords[4][3] = {{60, 64, 67}, {57, 60, 64}, {53, 57, 60}, {55, 59, 62}};
    for (int b = 0; b < 4; ++b)
      for (int n : chords[b])
        for (int i = 0; i < 96000; ++i) {
          const double beat = (i % 24000) / 48000.0, env = std::min(1.0, beat / 0.01) * std::exp(-beat * 1.5);
          const double f = 440.0 * std::pow(2.0, (n - 69) / 12.0);
          a.samples[static_cast<std::size_t>(b * 96000 + i)] += static_cast<float>(0.08 * env * std::sin(2 * 3.14159265358979 * f * (b * 96000 + i) / 48000.0));
        }
    std::string error;
    REQUIRE(wav::write(root / "chords.wav", a, error));
    session.setEngine(0, EngineType::Sampler);
    session.setPadSample(0, 0, (root / "chords.wav").string());
    session.setEngine(1, EngineType::Drum);
    REQUIRE(session.waitForSamples());
    RecSetup& rs = session.recSetup();
    rs.source = RecSource::Tracks;
    rs.tracks = 1;
    rs.dest = RecSetup::Dest::Drum;
    rs.destTrack = 1;
    rs.firstPad = 12;
    REQUIRE(session.arm(error));

    std::vector<float> buf(2 * 256);
    int64_t frame = 0, tick = 0;
    auto run = [&](int64_t frames) {
      for (const int64_t end = frame + frames; frame < end; frame += 256) {
        for (; tick < frame + 256; tick += 1000) module->pushMidi({{0xF8}, MidiEvent::Timing::Frame, tick});
        module->process(buf.data(), 256);
        session.tick();
      }
    };
    run(20000);
    module->pushMidi({{0xFA}, MidiEvent::Timing::Frame, tick});
    module->pushMidi({{0x90, 60, 127}, MidiEvent::Timing::Frame, tick});
    run(2 * 96000 + 48000);  // two and a half bars in
    checkSnapshot("rec_recording_130x36", steadyHeader(ui::snapshot(session, *module, ui::ScreenId::Rec, 130, 36)));
    run(2 * 96000);
    REQUIRE(session.recState() == Session::RecState::Review);
    checkSnapshot("rec_review_130x36", steadyHeader(ui::snapshot(session, *module, ui::ScreenId::Rec, 130, 36, false, false, 0, {"Down", "Down"})));
    checkSnapshot("rec_review_60x35", steadyHeader(ui::snapshot(session, *module, ui::ScreenId::Rec, 60, 35)));
  }
  fs::remove_all(root);
}

TEST_CASE("studio guide: search works in write mode, references stay inert and commands use the current screen") {
  SnapshotRig rig;
  auto view = [&](ui::ScreenId screen, const std::vector<std::string>& input) {
    return ui::snapshot(rig.session, *rig.module, screen, 80, 24, false, false, 0, input);
  };
  using ui::ScreenId;
  const auto original = rig.session.song();
  CHECK(view(ScreenId::Tracker, {"Return", "^K", "c", "h", "o", "r", "d", "Return"}).find("CHORDS") !=
        std::string::npos);
  CHECK(rig.session.song() == original);
  CHECK(view(ScreenId::Chords, {"F1", "End"}).find("Enter custom semitone intervals") != std::string::npos);
  CHECK(view(ScreenId::Chords, {"?", "Return"}).find("Reference") != std::string::npos);
  CHECK(view(ScreenId::Chords, {"^K", "b", "a", "c", "k", "i", "n", "g", "Return"}).find("b +Song") != std::string::npos);
  CHECK(view(ScreenId::Chords, {"^K", "zzzz", "Return"}).find("No matches") != std::string::npos);
  CHECK(view(ScreenId::Chords, {"^K", "♯", "Backspace", "z", "^U", "t", "e", "m", "p", "o", "Return"}).find("ARRANGE") !=
        std::string::npos);
  CHECK(view(ScreenId::Chords, {"^K", "monitor", "Return"}).find("MIDI monitor") != std::string::npos);
  CHECK(view(ScreenId::Chords, {"^K", "midi", " ", "import", "Escape"}).find("CHORDS") != std::string::npos);
  CHECK(rig.session.song() == original);
}

TEST_CASE("ui snapshots: mix versions keep the current desk intact while comparing") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.storeMix(captureMix(s,"Session"));
  s.setParam({0,kFader},-11.5f);
  s.setParam({1,kPan},.5f);
  s.setParam({0,kSendA},-14);
  s.setParam({0,kB1Gain},2);
  s.setParam({2,kWidth},1.4f);
  s.setParam({kMasterScope,kLimitCeiling},-2);
  s.storeMix(captureMix(s,"Wide room"));
  s.commitEdit();
  checkSnapshot("studio_mixes_80x24",mask(ui::snapshot(s,*rig.module,ui::ScreenId::Mixer,80,24,false,false,0,
                                                       {"V"," ","ShiftLeft"})));
  checkSnapshot("studio_mixes_60x24",mask(ui::snapshot(s,*rig.module,ui::ScreenId::Master,60,24,false,false,0,
                                                       {"V","1","f"})));
  CHECK_FALSE(s.previewingMix());
  CHECK(s.param({0,kFader})==-11.5f);
}

TEST_CASE("ui snapshots: filter synth sounds for a held draft chord") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.harmony.draft={chordFromSymbol(song.harmony,"Dbmaj9(#11)/Ab")};
  std::string error;
  REQUIRE(s.setSong(song,"One chord",error));
  s.commitEdit();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Instrument,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_sounds_80x24",view(80,24,{"h","v","Down"}));
  checkSnapshot("studio_sounds_128x36",view(128,36,{"h","Right","Tab","Tab","Down"}));
  CHECK(s.song()==song);
}

TEST_CASE("ui snapshots: the instrument list names and opens both sampler editors") {
  SnapshotRig rig;
  auto& s = rig.session;
  auto view = [&](int w, int h, int track, const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s, *rig.module, ui::ScreenId::Tracker, w, h, false, false, track, keys));
  };
  auto picker = view(60, 22, 7, {"e"});
  checkSnapshot("studio_instrument_picker_60x22", picker);
  CHECK(picker.find("Drum Sampler") != std::string::npos);
  CHECK(picker.find("Felt Tines") != std::string::npos);
  for (const int width : {60, 80, 120}) {
    auto tracks = view(width, 24, 7, {"T"});
    CHECK(tracks.find("Drum Sampler") != std::string::npos);
    CHECK(tracks.find(width == 80 ? "06 Sampler " : "06  Sampler ") != std::string::npos);
    CHECK(tracks.find("SMPL") == std::string::npos);
  }
  const auto empty = view(80, 24, 7, {"I"});
  checkSnapshot("studio_instrument_empty_80x24", empty);
  const auto sounds = view(80, 24, 7, {"I", "h", "/", "sampler", "Return"});
  checkSnapshot("studio_sounds_sampler_80x24", sounds);
  CHECK(sounds.find("Drum Sampler") != std::string::npos);
  CHECK(sounds.find("1 / 2 of 98") != std::string::npos);
  CHECK(sounds.find("No matches") == std::string::npos);
  CHECK(s.track(7).engine == EngineType::None);

  // All of these open an existing instrument without resetting its controls.
  const auto kick = s.track(3).pads[0].sample;
  const auto sample = s.track(5).pads[0].sample;
  view(80, 24, 3, {"e", "Return"});
  view(80, 24, 5, {"I", "h", "Return"});
  CHECK(s.track(3).pads[0].sample == kick);
  CHECK(s.param(engineParamRef(3, DrumEngine::param(1, DrumEngine::kTune))) == -2);
  CHECK(s.track(5).pads[0].sample == sample);
  CHECK(s.param(engineParamRef(5, SamplerEngine::kCutoff)) == 6400);
  CHECK(s.param(engineParamRef(5, SamplerEngine::kLoop)) == SamplerEngine::kLoopForward);
  const auto question = view(80, 24, 3, {"e", "Home", "Return"});
  CHECK(question.find("Replace instrument") != std::string::npos);
  view(80, 24, 3, {"e", "Home", "Return", "Escape"});
  CHECK(s.track(3).engine == EngineType::Drum);
  CHECK(s.track(3).pads[0].sample == kick);

  // A mouse selection on the empty page opens the same picker as the keys.
  view(80, 24, 7, {"I", at("click", cellOf(empty, "e s  Sampler")), "Return"});
  CHECK(s.track(7).engine == EngineType::Sampler);
  s.newProject("Both");
  auto list = view(80, 24, 1, {"I", "h"});
  view(80, 24, 1, {"I", "h", at("dclick", cellOf(list, "Drum Sampler"))});
  CHECK(s.track(1).engine == EngineType::Drum);
  const auto setup = view(80, 24, 0, {"i", "6"});
  view(80, 24, 0, {"i", "6", at("click", cellOf(setup, "S Sampler")), "Return"});
  CHECK(s.track(5).engine == EngineType::Sampler);
  CHECK(s.track(0).engine == EngineType::None);
  CHECK(s.track(1).engine == EngineType::Drum);
  const auto restored = view(80, 24, 0, {"i", "4", "D", "Escape"});
  CHECK(restored.find("Track 4 only") != std::string::npos);
  CHECK(s.track(3).engine == EngineType::None);
}

TEST_CASE("ui snapshots: edit automation shapes with protected endpoints") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.patterns[0].lanes={{"track1.pan",{{0,-.8f},{16,1}}}};
  std::string error;
  REQUIRE(s.setSong(song,"Pan",error));
  s.commitEdit();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Automation,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_shapes_80x24",view(80,24,{"d","4","Down","ShiftRight","ShiftRight","Down","Right","Right"}));
  checkSnapshot("studio_shapes_124x34",view(124,34,{"d","9","Down","ShiftRight","Down","Right","Right","r"}));
  CHECK(s.song()==song);
}

TEST_CASE("ui snapshots: voice leading between registers of one complex chord") {
  SnapshotRig rig;
  auto song=rig.session.song();
  auto& h=song.harmony;
  auto ch=chordFromSymbol(h,"Dbmaj9(#11)/Ab");
  for(int i=0;i<6;++i){ch.inversion=i%4;h.draft.push_back(ch);}
  std::string error;
  REQUIRE(rig.session.setSong(song,"Voices",error));
  rig.session.commitEdit();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Chords,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_lead_80x24",view(80,24,{"v","m","Up"}));
  checkSnapshot("studio_lead_128x36",view(128,36,{"v","m","Up","Tab","g","Right","l"}));
  CHECK(rig.session.song().harmony==h);
}

TEST_CASE("ui snapshots: find chord tones from the palette, small and large terminals") {
  SnapshotRig rig;
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Chords,w,h,false,false,0,keys));
  };
  checkSnapshot("studio_find_80x24",view(80,24,{"/","Tab","Tab","Tab","x"}));
  checkSnapshot("studio_find_128x36",view(128,36,{"/","k","1","Tab","Tab","Tab","/","maj13#11","Return"}));
  checkSnapshot("studio_find_60x24",view(60,24,{"/","Right","x"}));
}

TEST_CASE("ui snapshots: proposal inbox, compact review and conflict") {
  SnapshotRig rig;
  auto& s=rig.session;
  std::string error;
  s.newProject("Review");
  REQUIRE(s.save(error));
  auto module=std::make_unique<Module>();
  Session agent(*module,s.paths(),rig.config);
  agent.setBackground(true);
  REQUIRE(agent.load(s.name(),error));
  const auto before=nlohmann::json::parse(agent.toJson());
  auto song=agent.song();
  song.bpm=108;
  song.patterns[0].notes.push_back({7,0,-1});
  song.names[0]="Input";
  song.lanes.push_back({"track1.fader",{{0,-6},{32,-3}}});
  REQUIRE(agent.setSong(song,"proposal",error));
  agent.setParam({0,kPan},.15f);
  const auto packet=submitProposal(agent,before,{{"song",writeSong(song)}},"Take levels","Try lower input levels before recording.");
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    auto text=mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,0,keys));
    text=std::regex_replace(text,std::regex(packet.info.createdAt),"2000-01-01T00:00:00Z");
    text=std::regex_replace(text,std::regex(packet.info.createdAt.substr(0,16)),"2000-01-01T00:00");
    text=std::regex_replace(text,std::regex(packet.info.id),"aaaaaaaaaaaaaaaa");
    text=std::regex_replace(text,std::regex(packet.info.revision.substr(0,8)),"bbbbbbbb");
    return text;
  };
  checkSnapshot("studio_proposal_80x24",view(80,24,{"^P"}));
  checkSnapshot("studio_proposal_128x36",view(128,36,{"^P","d"}));
  auto local=s.song();
  local.bpm=117;
  REQUIRE(s.setSong(local,"local",error));
  s.commitEdit();
  checkSnapshot("studio_proposal_60x24",view(60,24,{"^P"}));
  CHECK(s.song()==local);
}

TEST_CASE("ui snapshots: live EQ spectrum at compact and wide sizes") {
  SnapshotRig rig;
  rig.session.setParam({kMasterScope,kB1Gain},6);
  rig.session.setParam({kMasterScope,kHpOn},1);
  rig.session.setParam({kMasterScope,kHsGain},-3);
  rig.session.commitEdit();
  const auto before = rig.session.undoSteps();
  checkSnapshot("studio_timing_80x24",mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Tracker,80,24,
                                                         false,false,0,{"^E","2","s","s","a"})));
  checkSnapshot("studio_reference_80x24",mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Master,80,24,
                                                            false,false,0,{"j"})));
  checkSnapshot("studio_spectrum_80x24",mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Master,80,24,
                                                          false,false,0,{"z"})));
  checkSnapshot("studio_spectrum_126x34",mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Mixer,126,34,
                                                         false,false,0,{"z","0","t","c","h","]"})));
  CHECK(rig.session.undoSteps()==before);
  CHECK_FALSE(rig.module->spectrum().request().id);
}

TEST_CASE("studio spectrum: graph clicks probe levels, drags edit a band, global shortcuts follow the scope") {
  SnapshotRig rig;
  const auto original = rig.session.param({kMasterScope,kB1Freq});
  rig.session.commitEdit();
  const int steps = rig.session.undoSteps();
  auto view = [&](const std::vector<std::string>& keys) {
    return ui::snapshot(rig.session,*rig.module,ui::ScreenId::Master,100,30,false,false,0,keys);
  };
  const auto graph = view({"z"});
  const auto node = cellOf(graph,"◆");
  auto probe = at("click",{node.first+10,node.second-4});
  CHECK(view({"z",probe}).find("Probe") != std::string::npos);
  CHECK(rig.session.undoSteps() == steps);
  std::string gesture = at("drag",node) + "," + std::to_string(node.first+6) + "," + std::to_string(node.second-3);
  view({"z",gesture});
  CHECK(rig.session.undoSteps()==steps+1);
  CHECK(rig.session.param({kMasterScope,kB1Freq})>original);
  CHECK(rig.session.param({kMasterScope,kB1Gain})>1);
  rig.session.undo();
  CHECK(rig.session.param({kMasterScope,kB1Freq})==original);
  CHECK(rig.session.param({kMasterScope,kB1Gain})==0);
  const auto moved = view({"z","2","Up","ShiftRight","=","b","m","t","c","h"});
  CHECK(moved.find("Pre EQ") != std::string::npos);
  CHECK(moved.find("Mid") != std::string::npos);
  CHECK(rig.session.param({1,kEqBypass})==1);
  CHECK(rig.session.param({1,kMute})==1);
  CHECK(rig.session.param({1,kB1Freq})>original);
  CHECK(rig.session.param({1,kB1Gain})>0);
  CHECK(rig.session.param({1,kB1Q})>1);
  CHECK(view({"z","8","Tab","Tab","e"}).find("Delay return") != std::string::npos);
  CHECK(rig.session.param({kDelayScope,kB1On})==0);
  CHECK(view({"z","0","]","Up","U"}).find("Bell 2") != std::string::npos);
  CHECK(view({"z","Escape"}).find("BUS")!=std::string::npos);
  CHECK_FALSE(rig.module->spectrum().request().id);
}

TEST_CASE("ui snapshots: multi-pass setup, selection, waveform drag and placement") {
  SnapshotRig rig;
  auto& s=rig.session;
  std::string error;
  PassSet set{"recordings/input_7takes_12rows.wav","01",2,3,12,7,24000};
  const auto path=s.resolveSample(set.file);
  fs::create_directories(path.parent_path());
  wav::Audio fixture;
  for(int pass=0;pass<set.count;++pass)
    for(int64_t i=0;i<set.framesPerPass;++i) {
      const auto a=1.f/static_cast<float>(1+((i/500+pass)%11));
      fixture.samples.push_back(a);
      fixture.samples.push_back(-a);
    }
  REQUIRE(wav::write(path,fixture,error));
  nlohmann::json meta={{"passes",passMetadata(set)},{"ion_recording",1},{"sample_rate",kSampleRate},
                       {"frames",fixture.frames()}};
  REQUIRE(writeFileAtomic(sidecarPath(path),meta.dump(),error));
  s.preview(path,false);
  REQUIRE(s.waitForSamples());
  REQUIRE(s.previewed(path));
  auto snap=[&](int w,int h, std::vector<std::string> actions){
    std::vector<std::string> keys{"t","b","Return"};
    keys.insert(keys.end(),actions.begin(),actions.end());
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Rec,w,h,false,false,0,keys));
  };
  checkSnapshot("studio_pass_setup_80x24",mask(ui::snapshot(s,*rig.module,ui::ScreenId::Rec,80,24,false,false,0,{"t","Down","Down","Down"})));
  auto edit=snap(80,24,{"Up","ShiftRight","ShiftRight","Return","Right","Up","z","Right","Right","Return","Right","ShiftRight"});
  REQUIRE(edit.find("COMP")!=std::string::npos);
  checkSnapshot("studio_comp_80x24",edit);
  const auto larger=snap(122,36,{"Up","End","ShiftLeft","Return","Home","Up","ShiftRight","Return"});
  checkSnapshot("studio_comp_122x36",larger);
  auto cell=cellOf(larger," › 05");
  auto action=at("drag",cell,10)+","+std::to_string(cell.first+26);
  auto result=snap(122,36,{action,"Return","K"});
  CHECK(result.find("TRACKER")!=std::string::npos);
  const auto& clips=s.song().patterns[0].clips;
  REQUIRE(clips.size()==2);
  CHECK(clips[0].file==set.file);
  CHECK(clips[0].offset==2.);
  CHECK(clips[1].offset==3.);
  CHECK(clips[0].length>3.);
  CHECK(clips[0].length<3.1);
}

TEST_CASE("ui snapshots: history and selective versions with working edits") {
  SnapshotRig rig;
  auto& s = rig.session;
  std::string error;
  s.newProject("Versions");
  REQUIRE(s.save(error));
  auto view = [&](int w,int h,const std::vector<std::string>& keys) {
    auto frame = mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,0,keys));
    frame = std::regex_replace(frame,std::regex("[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}"),
                               "2000-01-01 00:00:00");
    for (const auto& row : listVersions(s))
      frame = std::regex_replace(frame,std::regex(row.revision.substr(0,8)),"abcd1234");
    return frame;
  };
  checkSnapshot("studio_history_empty_80x24",view(80,24,{"^T"}));
  auto bookmark = checkpoint(s,"Before tracking");
  auto song = s.song();
  song.patterns[0].rows = 12;
  song.patterns[0].notes.push_back({4,1,-1});
  song.harmony.key = 8;
  song.bpm = 89;
  REQUIRE(s.setSong(song,"Edited",error));
  s.setParam({2,kFader},-15);
  s.commitEdit();
  REQUIRE(s.save(error));
  checkSnapshot("studio_history_80x24",view(80,24,{"^T","Right"}));
  checkSnapshot("studio_history_128x36",view(128,36,{"^T","Right","d"}));
  checkSnapshot("studio_history_60x24",view(60,24,{"^T","Right","4"}));
  CHECK(s.song() == song);
  auto text = view(80,24,{"^T","Right","3","Return"});
  CHECK(s.song().harmony.key == 0);
  CHECK(s.song().bpm == 89);
  CHECK(s.param({2,kFader}) == -15);
  CHECK(s.undo() == "restore version");
  CHECK(s.song() == song);
  text = view(80,24,{"^T","n","a","^U","A","b","c","Backspace","Return"});
  CHECK(text.find("Ab") != std::string::npos);
  CHECK(listVersions(s).front().title == "Ab");
  CHECK_FALSE(bookmark.id.empty());
}

TEST_CASE("ui snapshots: doctor, severity, search and fit voices") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.newProject("Project check");
  std::string error;
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,0,keys));
  };
  checkSnapshot("studio_doctor_empty_80x24",view(80,24,{"^D"}));
  s.setEngine(0,EngineType::Plaits);
  s.setParam(engineParamRef(0,PlaitsEngine::kPoly),2);
  auto song=s.song();
  auto chord=chordFromSymbol(song.harmony,"Dbmaj9(#11,13)/Ab");
  for (int n:voiceChord(song.harmony,chord).pitches) song.patterns[0].notes.push_back({9,0,n});
  song.patterns[0].lanes={{"track3.pan",{{0,0}},false},{"master.trim",{}}};
  song.lanes={{"track3.retired",{{1.5,0}}},{"track2.fader",{{2,120},{3,100}}},{"master.trim",{{64,0}}}};
  REQUIRE(s.setSong(song,"Test",error));
  s.commitEdit();
  checkSnapshot("studio_doctor_80x24",view(80,24,{"^D","Down","Down"}));
  checkSnapshot("studio_doctor_60x24",view(60,24,{"^D","Tab","End"}));
  checkSnapshot("studio_doctor_128x34",view(128,34,{"^D","/","a","u","t","o"}));
}

TEST_CASE("ui snapshots: pattern pool, per-track marks and guarded replacement") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.newProject("Patterns");
  s.setEngine(0,EngineType::Plaits);
  auto song=s.song();
  song.names[0]="Controller";
  song.names[1]="Cuts";
  song.patterns[0].rows=16;
  song.patterns[0].name="Working";
  auto alt=song.patterns[0];
  alt.id="Alt";
  alt.name="Alternate";
  alt.rows=12;
  auto chord=chordFromSymbol(song.harmony,"Dbmaj9(#11,13)/Ab");
  for (int key:voiceChord(song.harmony,chord).pitches) alt.notes.push_back({3,0,key});
  alt.notes.push_back({8,1,-1});
  alt.lanes={{"track1.fader",{{0,-12},{10,-5}}}};
  alt.clips={{"recordings/room.wav",4,2,8}};
  song.patterns.push_back(alt);
  Pattern longer;
  longer.id="03";
  longer.name="Controller take";
  song.patterns.push_back(longer);
  song.order={{"01","First",3},{"03","Tail",1}};
  std::string error;
  REQUIRE(s.setSong(song,"Test",error));
  REQUIRE(s.waitForSamples(3000));
  s.commitEdit();
  const auto before=s.song();
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Arrange,w,h,false,false,0,keys));
  };
  checkSnapshot("studio_pool_80x24",view(80,24,{"F2","Down"}));
  checkSnapshot("studio_pool_60x24",view(60,24,{"F2","Tab","1","5","f"}));
  checkSnapshot("studio_pool_128x34",view(128,34,{"]","F2","Down","1","5","r"}));
  checkSnapshot("studio_pool_links_100x32",view(100,32,{"F2","Right"}));
  CHECK(s.song()==before);
}

TEST_CASE("ui snapshots: read a tracker chord and inspect the differences before keeping it") {
  SnapshotRig rig;
  auto& s = rig.session;
  s.newProject("Tracker chords");
  s.setEngine(0, EngineType::Plaits);
  auto song = s.song();
  song.names[0] = "Controller";
  auto chord = chordFromSymbol(song.harmony, "Dbmaj9(#11,13)/Ab");
  chord.strum = -.45;
  song.harmony.draft.push_back(chord);
  writeDraft(song,0,0,3,false);
  song.harmony.draft.clear();
  std::string error;
  REQUIRE(s.setSong(song,"Test",error));
  s.commitEdit();
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Chords,w,h,false,false,0,keys));
  };
  checkSnapshot("studio_reader_80x24",view(80,24,{"Z"}));
  checkSnapshot("studio_reader_empty_60x24",view(60,24,{"Z","]"}));
  checkSnapshot("studio_reader_124x34",view(124,34,{"Z","z","Tab"}));
  song.patterns[0].notes[0].velocity=87;
  song.patterns[0].notes[0].chance=84;
  song.patterns[0].notes[1].gate=1.2;
  REQUIRE(s.setSong(song,"Test",error));
  s.commitEdit();
  checkSnapshot("studio_reader_changes_80x24",view(80,24,{"Z","Return"}));
  CHECK(s.song().harmony.draft.empty());
}

TEST_CASE("ui snapshots: keyboard roll, folded chord voices and a mapped drum kit") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  auto shape=chordFromSymbol(song.harmony, "Dbmaj9(#11,13)/Ab");
  shape.strum=-.46;
  song.harmony.draft={shape};
  writeDraft(song,0,0,3,false);
  song.harmony.draft.clear();
  song.names[0]="Keys";
  song.names[3]="Kit";
  std::string error;
  REQUIRE(s.setSong(song,"Test",error));
  s.commitEdit();
  auto view=[&](int w,int h,int track,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,track,keys));
  };
  checkSnapshot("studio_roll_80x24",view(80,24,0,{"G","Right","Right","Right"}));
  checkSnapshot("studio_roll_128x36",view(128,36,0,{"G","h","h","Right","Right","Right","Tab","b","Down","Down","Down"}));
  checkSnapshot("studio_kit_80x24",view(80,24,3,{"G"}));
  checkSnapshot("studio_kit_120x34",view(120,34,3,{"G","Down","Down","Down","["}));
  checkSnapshot("studio_roll_60x22",view(60,22,0,{"G","h","i"}));
}

TEST_CASE("ui snapshots: processors and temporary detector listening at compact sizes") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.newProject("Dynamics");
  s.setInsert(0,0,EffectType::DynamicEq);
  s.setInsert(1,0,EffectType::Multiband);
  s.setInsert(2,0,EffectType::Transient);
  s.commitEdit();
  auto view=[&](int w,int h,int track,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Fx,w,h,false,false,track,keys));
  };
  checkSnapshot("studio_dyneq_80x24",view(80,24,0,{"Return","PageDown","t"}));
  checkSnapshot("studio_multiband_80x24",view(80,24,1,{"Return","End","t","t"}));
  checkSnapshot("studio_multiband_128x34",view(128,34,1,{"Return","PageDown"}));
  checkSnapshot("studio_shaper_60x22",view(60,22,2,{"Return","Down"}));
  checkSnapshot("studio_fx_picker_80x24",view(80,24,1,{"a"}));
  checkSnapshot("studio_fx_presets_80x24",view(80,24,0,{"h","Down","b"}));
  checkSnapshot("studio_fx_presets_60x22",view(60,22,1,{"h","Down","Left","Left"}));
  checkSnapshot("studio_fx_presets_118x30",view(118,30,2,{"h","End","b","Left"}));
}

TEST_CASE("ui snapshots: searchable sample index, marks and compact filters") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.commitEdit();
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,3,keys));
  };
  checkSnapshot("studio_samples_empty_80x24",view(80,24,{"^B"}));
  const auto pack=snapshotRoot()/"samples";
  ScanProgress scan;
  auto count=scanSamples(s.paths(),std::array{pack},scan);
  REQUIRE(count.added>=15);
  labelSample(s.paths(),pack/"garage"/"kicks"/"kick_tight_02.wav",true,"punchy tight");
  checkSnapshot("studio_samples_80x24",view(80,24,{"^B","Tab","Down","Down","Down","Down"}));
  checkSnapshot("studio_samples_128x34",view(128,34,{"^B","m","m","Down","Down","m","m"}));
  checkSnapshot("studio_samples_60x22",view(60,22,{"^B","/","rim","Return"}));
  checkSnapshot("studio_samples_help_80x24",view(80,24,{"^B","?"}));
  auto song=s.song();
  song.patterns[0].clips={{"moved/garage/kicks/kick_tight_02.wav",1,0,3},{"offline/remote.wav",4,1.5,4}};
  std::string error;
  REQUIRE(s.setSong(song,"Import",error));
  REQUIRE(s.waitForSamples());
  s.commitEdit();
  checkSnapshot("studio_relink_80x24",view(80,24,{"^B","l","Down","a"}));
  checkSnapshot("studio_relink_60x22",view(60,22,{"^B","l","Down","/","rim","Return"}));
  checkSnapshot("studio_relink_review_90x24",view(90,24,{"^B","l","a","W"}));
}

TEST_CASE("ui snapshots: hardware MIDI routes, port status and exact control assignment") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.midiOut.clock=ClockSend::Transport;
  song.midiOut.audition=true;
  song.midiOut.tracks[0].channel=1;
  auto& out=song.midiOut.tracks[3];
  out.channel=14;out.transpose=-12;out.thru=true;out.program=45;
  out.cc[0]=74;out.cc[1]=88;
  std::string error;
  REQUIRE(s.setSong(song,"MIDI output",error));
  s.setParam(midiOutputRef(3,0),89);
  s.addMapping(4,34,midiOutputRef(3,0));
  s.commitEdit();
  auto view=[&](int w,int h,const std::vector<std::string>& keys) {
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,3,keys));
  };
  checkSnapshot("studio_midi_out_80x24",view(80,24,{"^O"}));
  checkSnapshot("studio_midi_out_60x22",view(60,22,{"^O","Tab","n","-","8"}));
  checkSnapshot("studio_midi_out_118x30",view(118,30,{"^O","o","Tab"}));
  checkSnapshot("studio_midi_knobs_60x22",view(60,22,{"^O","o"}));
  checkSnapshot("studio_midi_help_80x24",view(80,24,{"^O","?"}));
}

TEST_CASE("ui snapshots: groove and source controls") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  auto& p=song.patterns[0];
  for(int i=0;i<16;++i){
    p.notes.push_back({i,0,60,90,1,.02*((7*i+1)%13)});
    p.notes.push_back({i,1,60,100-i,.75,.03*((11*i+1)%9)});
  }
  song.order.front().repeat=2;
  std::string error;
  REQUIRE(s.setSong(song,"Timing probes",error));
  s.commitEdit();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_groove_60x22",view(60,22,{"k","7","End","Down","Down","Down","Down","Down"}));
  checkSnapshot("studio_groove_80x24",view(80,24,{"k","7","Down","Down"}));
  checkSnapshot("studio_groove_126x34",view(126,34,{"k","6","Right","Down","Right",">"}));
  CHECK(s.song()==song);
}

TEST_CASE("ui snapshots: hear a possible next chord in context") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  auto& h=song.harmony;
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Chords,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_next_80x24",view(80,24,{"w"}));
  h.draft={chordFromSymbol(h,"Dbmaj9(#11)/Ab")};
  h.smooth=true;
  std::string error;
  REQUIRE(s.setSong(song,"A chord",error));
  s.commitEdit();
  checkSnapshot("studio_next_60x22",view(60,22,{"w","t","u","k"}));
  checkSnapshot("studio_next_128x36",view(128,36,{"w","Right","Right","k","t","t","t","l","]"}));
  CHECK(s.song()==song);
}

TEST_CASE("ui snapshots: print and resample in the tracker") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.patterns[0].notes.push_back({0,0,60,94,4});
  std::string error;
  REQUIRE(s.setSong(song,"Print probe",error));
  s.commitEdit();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_print_60x22",view(60,22,{"P","d","Down","Right"}));
  checkSnapshot("studio_print_80x24",view(80,24,{"P","m"}));
  checkSnapshot("studio_print_128x36",view(128,36,{"b","Down","Down","P","4","f","r"}));
  CHECK(s.song()==song);
}

TEST_CASE("ui snapshots: type tracker steps and review note details") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.harmony.draft={chordFromSymbol(song.harmony,"Dbmaj9(#11)/Ab")};
  song.order[0].repeat=2;
  song.patterns[0].notes.push_back({3,0,60,100,3,.354});
  std::string error;
  REQUIRE(s.setSong(song,"Steps",error));
  s.commitEdit();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_step_text_60x22",view(60,22,{"t"}));
  checkSnapshot("studio_step_text_80x24",view(80,24,{"t","@","0"," ","-"," ",".","!","Return"}));
  checkSnapshot("studio_step_text_96x28",view(96,28,{"t","^L","Return"}));
  checkSnapshot("studio_step_text_128x36",view(128,36,{"t","@","0",":","v","9","4"," ","-"," ",".","!","Return","2"}));
  CHECK(s.song()==song);
}

TEST_CASE("ui snapshots: drum kit browser and single-pad changes") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  auto view=[&](int w,int height,const std::vector<std::string>& keys,ui::ScreenId id=ui::ScreenId::Tracker){
    return mask(ui::snapshot(s,*rig.module,id,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_kits_60x22",view(60,22,{"K","Right","i",",","Down"}));
  checkSnapshot("studio_kits_80x24",view(80,24,{"K","Right","Right","Down","Down","Return"}));
  checkSnapshot("studio_kits_120x35",view(120,35,{"K","Left","Down","Down"},ui::ScreenId::Instrument));
  CHECK(s.song()==song);
  CHECK(s.track(0).engine==EngineType::Fm);
}

TEST_CASE("ui snapshots: starting instrument setups keep occupied strips and allow variants") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto initial=s.song();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_setup_keep_80x24",view(80,24,{"i","Right","3","."}));
  s.newProject("Studio");
  initial=s.song();
  checkSnapshot("studio_setup_60x22",view(60,22,{"i","Right","3","."}));
  checkSnapshot("studio_setup_80x24",view(80,24,{"i","Left","4","x","b"}));
  checkSnapshot("studio_setup_120x35",view(120,35,{"i","5",".","Right","Right"}));
  CHECK(s.song()==initial);
  CHECK(s.track(0).engine==EngineType::None);
}

TEST_CASE("ui snapshots: hearing and distributing a rich chord across strips") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.newProject("Chord parts");
  auto song=s.song();
  auto ch=chordFromSymbol(song.harmony,"Dbmaj9(#11,13)/Ab");
  ch.rows=16;
  ch.strum=-.4;
  song.harmony.draft={ch};
  std::string error;
  REQUIRE(s.setSong(song,"Chord",error));
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Chords,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_parts_blank_80x24",view(80,24,{"Q","Return"}));
  CHECK(s.track(0).engine==EngineType::None);
  s.applySetup({});
  auto before=s.song();
  checkSnapshot("studio_parts_60x22",view(60,22,{"Q","3","Down","Tab"}));
  checkSnapshot("studio_parts_80x24",view(80,24,{"Q","5","i","v","3","6"}));
  checkSnapshot("studio_parts_124x36",view(124,36,{"Q","6","Tab","Tab","Down","Right"}));
  CHECK(s.song()==before);
}

TEST_CASE("ui snapshots: chord sheet entry and review keep the original intact") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.newProject("Chord sheet");
  auto song=s.song();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Chords,w,height,false,false,0,keys));
  };
  checkSnapshot("studio_chart_60x22",view(60,22,{":"}));
  checkSnapshot("studio_chart_80x24",view(80,24,{":","|","1",".","9","|","Tab"}));
  checkSnapshot("studio_chart_124x36",view(124,36,{";","D","b","m","a","j","9","(","#","1","1",")","/","A","b","Return"}));
  checkSnapshot("studio_chart_bad_80x24",view(80,24,{":","|","7",".","1"}));
  CHECK(s.song()==song);
  CHECK(s.track(0).engine==EngineType::None);
}

TEST_CASE("ui snapshots: handoff prompts cover a task and the current row") {
  SnapshotRig rig;
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(rig.session,*rig.module,ui::ScreenId::Tracker,w,height,false,false,2,keys));
  };
  rig.session.newProject("Wide  Spaces");
  checkSnapshot("studio_handoff_60x22",view(60,22,{"^N","B"}));
  checkSnapshot("studio_handoff_80x24",view(80,24,{"^N","a","Listen again","Return","g","4 12","Return","B"}));
  CHECK(rig.session.song().cues.size()==1);
}

TEST_CASE("ui snapshots: a new song and the strip inspector") {
  SnapshotRig rig;
  auto& s=rig.session;
  s.newProject("New session");
  const auto view=[&](int w,int h,const std::vector<std::string>& keys={}){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,w,h,false,false,0,keys));
  };
  auto empty=s.song();
  checkSnapshot("studio_new_60x22",view(60,22));
  checkSnapshot("studio_new_80x24",view(80,24));
  checkSnapshot("studio_new_112x32",view(112,32));
  checkSnapshot("studio_new_info_80x24",view(80,24,{"F4"}));
  const auto start=view(112,32);
  REQUIRE(start.find("Choose instrument")!=std::string::npos);
  const auto picker=view(112,32,{at("click",cellOf(start,"Choose instrument"))});
  CHECK(picker.find("SOUNDS")!=std::string::npos);
  CHECK(picker.find("Drum Sampler")!=std::string::npos);
  REQUIRE(start.find("Studio setups")!=std::string::npos);
  const auto opened=view(112,32,{at("click",cellOf(start,"Studio setups"))});
  CHECK(opened.find("STUDIO SETUPS")!=std::string::npos);
  REQUIRE(s.song()==empty);
  s.applySetup({});
  auto song=s.song();
  auto ch=chordFromSymbol(song.harmony,"Dbmaj9(#11)/Ab");
  ch.rows=8;
  song.harmony.draft={ch};
  writeDraft(song,0,0,16,false);
  song.patterns[0].notes.push_back({45,0,-1});
  song.patterns[0].notes.push_back({62,1,56});
  std::string error;
  REQUIRE(s.setSong(song,"Inspector",error));
  auto base=s.song();
  auto heard=view(124,35,{"}"});
  checkSnapshot("studio_inspector_124x35",heard);
  checkSnapshot("studio_inspector_80x24",view(80,24,{"F4","}","a","a","a","a","a"}));
  REQUIRE(heard.find("Pattern activity")!=std::string::npos);
  CHECK(heard.find("016/64")!=std::string::npos);
  CHECK(heard.find("│││││+")!=std::string::npos);
  auto noTails=view(124,35,{"}",";"});
  CHECK(noTails.find("│││││+")==std::string::npos);
  auto jumpBack=view(124,35,{"}","Down","Down","'"});
  CHECK(jumpBack.find("016/64")!=std::string::npos);
  CHECK(jumpBack.find("Gate from")!=std::string::npos);
  auto attack=cellOf(heard,"Pattern activity");
  // Map starts two cells right of the caption. Bin five covers row 16 in a 64-row pattern.
  auto click=std::pair{attack.first+7,attack.second+1};
  auto clicked=view(124,35,{at("click",click)});
  CHECK(clicked.find("016/64")!=std::string::npos);
  CHECK(view(124,35,{"{"}).find("045/64")!=std::string::npos);
  CHECK(view(124,35,{"2","}"}).find("062/64")!=std::string::npos);
  CHECK(view(124,35,{"F4"}).find("Pattern activity")==std::string::npos);
  CHECK(view(80,24,{"F4","}","b","Down","F3"}).find("F3 Range")!=std::string::npos);
  s.stopSongPreview();
  CHECK(s.song()==base);
}

TEST_CASE("ui snapshots: build sections from layers and review new patterns") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.patterns[0].notes={{0,0,60},{1,1,60},{1,2,60},{0,4,60}};
  song.names[4]="Upper";
  std::string error;
  REQUIRE(s.setSong(song,"Scenes",error));
  auto base=s.song();
  auto view=[&](int w,int height,const std::vector<std::string>& keys){
    return mask(ui::snapshot(s,*rig.module,ui::ScreenId::Arrange,w,height,false,false,0,keys));
  };
  auto full=view(80,24,{"f"});
  checkSnapshot("studio_scenes_80x24",full);
  CHECK(full.find("SCENES")!=std::string::npos);
  auto lane=cellOf(full,"2 CHIP");
  auto viaMap=view(80,24,{"f",at("click",{lane.first+18,lane.second})});
  CHECK(viaMap.find("Track 2 · CHIP")!=std::string::npos);
  CHECK(viaMap.find("f Custom")!=std::string::npos);
  checkSnapshot("studio_scenes_120x32",view(120,32,{"f","2","Down","d","1","+","j","Return"}));
  CHECK(s.song()==base);
}

TEST_CASE("ui tracker: written gate marks track fractional holds, cuts, same-key retriggers and ratchets") {
  Song song;
  auto& p=song.patterns.front();
  p.rows=16;
  p.notes={{0,0,60,96,15.2},{0,0,64,96,4.1},{2,0,60,90,2},{3,0,67,90,6},
           {5,0,-1},{6,0,67,90,5,0,100,3},{6,1,67,90,.8,.3},{6,2,67,90,4,0,0}};
  normalizeSong(song);
  ui::TrackerHolds held{};
  ui::mapHolds(p,kNewTracks,held);
  CHECK(held[0][0].voices==0);
  CHECK(held[0][1].voices==2);
  CHECK(held[0][1].ending==1);
  CHECK(held[0][1].head==0);
  CHECK(held[0][2].head==1);
  CHECK(held[0][3].head==2);
  CHECK(held[0][4].head==3);
  CHECK(held[0][4].mark()=="╵╵");
  CHECK(held[0][5].voices==0);
  CHECK(held[0][7].voices==0);
  CHECK(held[1][7].mark()=="╵");
  CHECK(held[1][8].voices==0);
  CHECK(held[2][7].voices==0);
  p.notes.clear();
  ui::mapHolds(p,kNewTracks,held);
  CHECK(held[0][1].head==-1);
  CHECK(held[1][7].mark().empty());
}

TEST_CASE("ui tracker: compact gates stay legible at typical terminal widths") {
  SnapshotRig rig;
  auto& s=rig.session;
  auto song=s.song();
  song.patterns.front().notes={{0,0,60,96,15.2},{0,1,62,127,512},{0,2,64,67,.01},{0,3,65,96,100.3}};
  std::string error;
  REQUIRE(s.setSong(song,"Gates",error));
  auto visible=mask(ui::snapshot(s,*rig.module,ui::ScreenId::Tracker,112,32,false,false,0,{}));
  CHECK(visible.find("96 15.2")!=std::string::npos);
  CHECK(visible.find("127 512")!=std::string::npos);
  CHECK(visible.find("<.1")!=std::string::npos);
  CHECK(visible.find("100…")==std::string::npos);
}
