// ion — terminal tracker, recording and live MIDI.

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "audio/pipewire_out.h"
#include "core/version.h"
#include "engine/module.h"
#include "library/fm_library.h"
#include "library/syx.h"
#include "midi/alsa_seq_in.h"
#include "midi/alsa_seq_out.h"
#include "project/config.h"
#include "project/paths.h"
#include "project/session.h"
#include "ui/app.h"

namespace {

struct Args {
  bool version = false;
  bool help = false;
  bool headless = false;
  bool silent = false;
  bool play = false;
  bool loop = false;
  bool sync = false;
  bool listMidi = false;
  bool listMidiOut = false;
  bool midiOut = false;
  bool noMidiIn = false;
  std::string midiTo;
  std::string project;
  std::string syxPath;
  std::string importPath;
  int voice = 1;          // 1-based
  std::string midiMatch;  // overrides the settings for this run
  bool midiAll = false;
  bool noMidi = false;
  unsigned latency = 0;   // 0 = from settings
  int snapshotWidth = 0;  // --ui-snapshot WxH (debug)
  int snapshotHeight = 0;
  std::string snapshotScreen = "tracker";
  int snapshotTrack = 1;
  std::vector<std::string> snapshotKeys;
};

void printUsage() {
  std::puts(
      "usage: ion [options]\n"
      "\n"
      "  --project NAME    open (or create) ~/ion/projects/NAME\n"
      "  --syx FILE        add a DX7 .syx bank to the library; on an empty project, play it on track 1\n"
      "  --voice N         with --syx: which voice of the bank goes on track 1 (default 1)\n"
      "  --import PATH     add every .syx/.snd under PATH to the FM library, print a summary, exit\n"
      "  --midi NAME       connect MIDI inputs whose name contains NAME (default: from Settings)\n"
      "  --no-midi         leave ALSA MIDI disconnected\n"
      "  --no-midi-in      leave input disconnected, allow MIDI output\n"
      "  --midi-out        open the ALSA source port ion out\n"
      "  --midi-to C:P     open output and connect to a listed ALSA address\n"
      "  --list-midi-out   list writable MIDI destinations and exit\n"
      "  --midi-all        connect every hardware MIDI input\n"
      "  --latency FRAMES  requested audio buffer at 48 kHz (default: from Settings)\n"
      "  --silent          run the transport with audio devices disconnected\n"
      "  --play            start song playback immediately (headless exits after the tail)\n"
      "  --loop            play the whole song on repeat\n"
      "  --sync            follow MIDI Start, Continue, Stop and clock (loop song)\n"
      "  --headless        run without the UI, Ctrl+C to stop\n"
      "  --list-midi       list MIDI inputs and exit\n"
      "  --ui-snapshot WxH print one UI frame as text and exit (for bug reports)\n"
      "  --screen NAME     start on tracker, arrange, chords, automation, clips, master, export, tracks, instrument, mod, mixer, fx, rec, library or settings\n"
      "  --track N         with --ui-snapshot: the selected track (default 1)\n"
      "  --keys \"h / b a s s Return\"  with --ui-snapshot: keys pressed first, apart by spaces (Space, Up, ^K, F4)\n"
      "  --version         print the version and exit");
}

bool parseArgs(int argc, char** argv, Args& a) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&](const char* what) -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "ion: %s needs a value\n", what);
        return nullptr;
      }
      return argv[++i];
    };
    if (arg == "--version") a.version = true;
    else if (arg == "--help" || arg == "-h") a.help = true;
    else if (arg == "--headless") a.headless = true;
    else if (arg == "--silent") a.silent = true;
    else if (arg == "--play") a.play = true;
    else if (arg == "--sync") a.sync = true;
    else if (arg == "--loop") a.play = a.loop = true;
    else if (arg == "--list-midi") a.listMidi = true;
    else if (arg == "--list-midi-out") a.listMidiOut = true;
    else if (arg == "--no-midi-in") a.noMidiIn = true;
    else if (arg == "--midi-out") a.midiOut = true;
    else if (arg == "--midi-to") {
      const char* valueText=value("--midi-to");
      if (!valueText || !*valueText || !a.midiTo.empty())return false;
      a.midiOut=true;
      a.midiTo=valueText;
    }
    else if (arg == "--no-midi") a.noMidi = true;
    else if (arg == "--midi-all") a.midiAll = true;
    else if (arg == "--project") { const char* v = value("--project"); if (!v) return false; a.project = v; }
    else if (arg == "--syx") { const char* v = value("--syx"); if (!v) return false; a.syxPath = v; }
    else if (arg == "--import") { const char* v = value("--import"); if (!v) return false; a.importPath = v; }
    else if (arg == "--voice") { const char* v = value("--voice"); if (!v) return false; a.voice = std::atoi(v); }
    else if (arg == "--midi") { const char* v = value("--midi"); if (!v) return false; a.midiMatch = v; }
    else if (arg == "--screen") { const char* v = value("--screen"); if (!v) return false; a.snapshotScreen = v; }
    else if (arg == "--keys") {
      const char* v = value("--keys");
      if (!v) return false;
      std::istringstream in(v);
      for (std::string key; in >> key;) a.snapshotKeys.push_back(key == "Space" ? " " : key);
    }
    else if (arg == "--track") { const char* v = value("--track"); if (!v) return false; a.snapshotTrack = std::atoi(v); }
    else if (arg == "--latency") {
      const char* v = value("--latency");
      if (!v) return false;
      a.latency = static_cast<unsigned>(std::atoi(v));
    } else if (arg == "--ui-snapshot") {
      const char* v = value("--ui-snapshot");
      if (!v || std::sscanf(v, "%dx%d", &a.snapshotWidth, &a.snapshotHeight) != 2) return false;
    } else {
      std::fprintf(stderr, "ion: unknown option %s (try --help)\n", arg.c_str());
      return false;
    }
  }
  return true;
}

bool loadBank(const std::string& path, std::vector<ion::syx::Voice>& voices) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "ion: can't open %s\n", path.c_str());
    return false;
  }
  const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
  const auto parsed = ion::syx::parse(bytes);
  for (const auto& w : parsed.warnings) std::fprintf(stderr, "ion: %s: %s\n", path.c_str(), w.c_str());
  for (const auto& d : parsed.dumps) {
    const auto v = ion::syx::voices(d);
    voices.insert(voices.end(), v.begin(), v.end());
  }
  if (voices.empty()) {
    std::fprintf(stderr, "ion: no DX7 voices in %s\n", path.c_str());
    return false;
  }
  return true;
}

std::string baseName(const std::string& path) {
  const auto slash = path.find_last_of('/');
  std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  const auto dot = name.find_last_of('.');
  return dot == std::string::npos ? name : name.substr(0, dot);
}

ion::ui::ScreenId screenFromName(const std::string& n) {
  if (n == "tracker") return ion::ui::ScreenId::Tracker;
  if (n == "arrange") return ion::ui::ScreenId::Arrange;
  if (n == "automation") return ion::ui::ScreenId::Automation;
  if (n == "chords") return ion::ui::ScreenId::Chords;
  if (n == "clips") return ion::ui::ScreenId::Clips;
  if (n == "master") return ion::ui::ScreenId::Master;
  if (n == "export") return ion::ui::ScreenId::Export;
  if (n == "mixer") return ion::ui::ScreenId::Mixer;
  if (n == "instrument") return ion::ui::ScreenId::Instrument;
  if (n == "library") return ion::ui::ScreenId::Library;
  if (n == "settings") return ion::ui::ScreenId::Settings;
  if (n == "fx") return ion::ui::ScreenId::Fx;
  if (n == "rec") return ion::ui::ScreenId::Rec;
  if (n == "mod") return ion::ui::ScreenId::Mod;
  return ion::ui::ScreenId::Tracks;
}

volatile std::sig_atomic_t g_stop = 0;

}  // namespace

int main(int argc, char** argv) {
#if defined(__x86_64__) && defined(__AVX2__)
  // Built for AVX2/FMA CPUs (D-62): say so plainly on an older one instead of crashing.
  __builtin_cpu_init();
  if (!__builtin_cpu_supports("avx2") || !__builtin_cpu_supports("fma")) {
    std::fprintf(stderr, "ion: this build needs a CPU with AVX2 and FMA (Intel 2013 / AMD 2015 or newer).\n"
                         "Build it with -DION_PORTABLE=ON for older machines.\n");
    return 1;
  }
#endif
  Args args;
  if (!parseArgs(argc, argv, args)) return 2;
  if (args.noMidi && args.midiOut) {
    std::fprintf(stderr, "ion: use --no-midi-in to disable input while using MIDI output\n");
    return 2;
  }
  if (args.sync && (args.play || args.noMidi || args.noMidiIn)) {
    std::fprintf(stderr, "ion: --sync needs MIDI and cannot be combined with --play or --loop\n");
    return 2;
  }
  if (args.help) {
    printUsage();
    return 0;
  }
  if (args.version) {
    std::puts(ion::versionLine().c_str());
    return 0;
  }
  if(args.listMidiOut){
    std::string error;
    const auto ports=ion::AlsaSeqOutput::listOutputs(error);
    if(!error.empty()){
      std::fprintf(stderr,"ion: %s\n",error.c_str());
      return 1;
    }
    for (const auto& p : ports) std::printf("%3d:%-2d  %s\n", p.client, p.port, p.name.c_str());
    return 0;
  }
  if (args.listMidi) {
    std::string error;
    const auto ports = ion::AlsaSeqInput::listInputs(error);
    if (!error.empty()) {
      std::fprintf(stderr, "ion: %s\n", error.c_str());
      return 1;
    }
    for (const auto& p : ports) std::printf("%3d:%-2d  %s\n", p.client, p.port, p.name.c_str());
    return 0;
  }

  // ---- settings ----
  const ion::Paths paths = ion::Paths::defaults();
  std::vector<std::string> warnings;
  ion::Config config = ion::Config::load(paths.configFile, warnings);
  for (const auto& w : warnings) std::fprintf(stderr, "ion: %s\n", w.c_str());
  if (args.latency) config.latencyFrames = args.latency;

  if (!args.importPath.empty()) {
    const ion::ImportReport r = ion::FmLibrary::import(paths.libraryFile(), args.importPath, paths.importLog());
    if (!r.error.empty()) {
      std::fprintf(stderr, "ion: import: %s\n", r.error.c_str());
      return 1;
    }
    std::printf("%d files · %d banks · %d voices · %d new to the library\n", r.files, r.banks, r.voices, r.added);
    if (r.corrupt || r.unreadable)
      std::printf("%d corrupt dumps skipped, %d files without voice data: see %s\n", r.corrupt, r.unreadable,
                  paths.importLog().c_str());
    return 0;
  }

  std::vector<ion::syx::Voice> bank;
  if (!args.syxPath.empty()) {
    if (!loadBank(args.syxPath, bank)) return 1;
    const ion::ImportReport r = ion::FmLibrary::import(paths.libraryFile(), args.syxPath, paths.importLog());
    if (!r.error.empty()) std::fprintf(stderr, "ion: library: %s\n", r.error.c_str());
  }

  auto module = std::make_unique<ion::Module>();
  ion::Session session(*module, paths, config);
  std::string libraryError;
  if (!session.openLibrary(libraryError)) std::fprintf(stderr, "ion: FM library: %s (browsing disabled)\n", libraryError.c_str());

  // ---- project: --project, else the last one, else a new sketch ----
  std::string name = args.project;
  if (name.empty() && config.openLastProject) name = session.lastProject();
  if (!name.empty() && !ion::validProjectName(name)) {
    std::fprintf(stderr, "ion: \"%s\" isn't a valid project name\n", name.c_str());
    return 2;
  }
  std::string notice;
  std::string error;
  if (!name.empty() && std::filesystem::exists(paths.projectFile(name))) {
    if (!session.load(name, error)) {
      std::fprintf(stderr, "ion: can't open project \"%s\": %s\n", name.c_str(), error.c_str());
      std::fprintf(stderr, "To check earlier saves, use ion-song history \"%s\"\n", name.c_str());
      return 1;
    }
    notice = "opened " + name;
  } else {
    session.newProject(name.empty() ? session.freshName() : name);
    notice = "new project: " + session.name() + " (w saves it)";
  }
  bool offerRecovery = false;
  if (session.hasRecovery(session.name())) {
    if (args.headless)
      std::fprintf(stderr, "ion: \"%s\" has unsaved changes in an autosave; run ion with the UI to recover them\n",
                   session.name().c_str());
    else
      offerRecovery = true;
  }

  // Quick start: a bank given to an empty project puts a voice on track 1.
  bool emptyProject = true;
  for (int t = 0; t < session.trackCount(); ++t) emptyProject &= session.track(t).engine == ion::EngineType::None;
  if (!bank.empty() && emptyProject) {
    session.setEngine(0, ion::EngineType::Fm);
    const int v = std::clamp(args.voice - 1, 0, static_cast<int>(bank.size()) - 1);
    session.setVoice(0, bank[static_cast<std::size_t>(v)], baseName(args.syxPath));
  }

  // ---- snapshot (debug aid, no audio) ----
  if (args.snapshotWidth > 0) {
    std::vector<float> buf(2 * 256);
    module->process(buf.data(), 256);  // apply the project
    session.waitForSamples(5000);
    session.tick();
    const bool piano = args.snapshotScreen == "piano", help = args.snapshotScreen == "help";
    std::fputs(ion::ui::snapshot(session, *module, screenFromName(args.snapshotScreen), args.snapshotWidth,
                                 args.snapshotHeight, piano, help, std::clamp(args.snapshotTrack, 1, ion::kMaxTracks) - 1, args.snapshotKeys)
                   .c_str(),
               stdout);
    return 0;
  }

  // ---- audio + MIDI ----
  if ((args.play || args.sync) && !session.waitForSamples(60000)) {
    std::fprintf(stderr, "ion: timed out waiting for project media\n");
    return 1;
  }
  ion::AlsaSeqOutput midiOut(module->midiOutput());
  if (args.midiOut && !midiOut.start(args.midiTo,error)){
    std::fprintf(stderr,"ion: %s\n",error.c_str());
    return 1;
  }
  ion::PipeWireOutput audio(*module, {config.latencyFrames, config.audioThreads});
  const bool audioOk = !args.silent && audio.start(error);
  if (!audioOk && !args.silent) {
    audio.stop();  // Never allow two consumers of the command queue.
    std::fprintf(stderr, "ion: audio: %s\n", error.c_str());
    if (args.headless) return 1;
    notice = "no audio: " + error;
  }
  // Keep playback, MIDI capture, controls and the meters running when editing
  // away from the studio. Ignore long OS suspends rather than racing to catch up.
  std::jthread silentDriver;
  if (!audioOk) {
    silentDriver = std::jthread([&module](std::stop_token stop) {
      using Clock = std::chrono::steady_clock;
      float discard[2 * 240];
      auto next = Clock::now();
      while (!stop.stop_requested()) {
        const auto now = Clock::now();
        if (now - next > std::chrono::milliseconds(100)) next = now;
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(next.time_since_epoch()).count();
        module->process(discard, 240, ns);
        next += std::chrono::milliseconds(5);
        std::this_thread::sleep_until(next);
      }
    });
  }
  std::string match = args.midiMatch.empty() ? config.midiInput : args.midiMatch;
  if (args.midiAll || (args.midiMatch.empty() && config.midiAcceptAll)) match.clear();
  ion::AlsaSeqInput midi(*module, {match});
  const bool inputRequested = !args.noMidi && !args.noMidiIn;
  const bool midiOk = inputRequested && midi.start(error);
  if (!midiOk && inputRequested) std::fprintf(stderr, "ion: midi: %s (continuing without MIDI input)\n", error.c_str());

  if (args.sync && !offerRecovery) session.followClock(true);
  if (args.play && !offerRecovery) session.play({0, args.loop ? ion::LoopMode::Song : ion::LoopMode::Once});

  if (args.headless) {
    if(midiOut.open())std::printf("MIDI out %s  %s\n",midiOut.address().c_str(),midiOut.destination().c_str());
    std::signal(SIGINT, [](int) { g_stop = 1; });
    std::signal(SIGTERM, [](int) { g_stop = 1; });
    std::printf("%s · headless · project \"%s\" · Ctrl+C to stop\n", ion::versionLine().c_str(), session.name().c_str());
    const auto& st = module->status();
    int ticks = 0, tail = 0;
    bool started = false;
    while (!g_stop) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      session.tick();
      if (args.play && !args.loop) {
        started |= module->caughtUp();
        if (started && !module->transport().playing.load() && ++tail >= 20) break;
      }
      if (std::string m = session.takeMessage(); !m.empty()) std::printf("\n%s\n", m.c_str());
      if (++ticks % 10) continue;
      const auto names = midiOk ? midi.connected() : std::vector<std::string>{};
      char clock[64] = "no clock";
      if (module->transport().playing.load()) {
        const auto& play = module->transport();
        std::snprintf(clock, sizeof clock, "row %d · %.2f BPM ▶", play.global.load(), play.bpm.load());
      } else if (st.clockPresent.load())
        std::snprintf(clock, sizeof clock, "%.1f BPM%s", static_cast<double>(st.bpm.load()), st.running.load() ? " ▶" : "");
      std::printf("\rcpu %4.1f%% (peak %4.1f%%) · %u frames · %u dropouts · %s · %s · midi %u · %s      ",
                  static_cast<double>(st.dspLoad.load() * 100), static_cast<double>(st.dspLoadPeak.load() * 100),
                  st.callbackFrames.load(), audio.dropouts(), !audioOk ? "silent" : audio.realtime() ? "RT" : "no RT", clock,
                  st.midiReceived.load(), names.empty() ? "no OXI" : names.front().c_str());
      std::fflush(stdout);
    }
    std::puts("");
  } else {
    // A closed terminal or a shutdown ends the UI, then comes here instead of
    // killing the process, so the work below is still kept.
    for (int signal : {SIGHUP, SIGTERM, SIGINT, SIGQUIT}) std::signal(signal, [](int) {});
    std::signal(SIGPIPE, SIG_IGN);
    ion::ui::run(session, *module, {audioOk ? &audio : nullptr, midiOk ? &midi : nullptr, offerRecovery, screenFromName(args.snapshotScreen), notice, args.noMidi?nullptr:&midiOut});
  }

  // A clean exit keeps unsaved work as an autosave; the next start offers it back.
  midi.stop();
  midiOut.stop();
  if(args.headless && args.midiOut)
    std::printf("MIDI packets %llu · device errors %llu · queue overflows %u · out of range %u\n",
      static_cast<unsigned long long>(midiOut.sent()),static_cast<unsigned long long>(midiOut.errors()),
      module->midiOutput().overflows(),module->midiOutput().clipped());
  audio.stop();
  if (silentDriver.joinable()) {
    silentDriver.request_stop();
    silentDriver.join();
  }
  session.tick();
  std::string result;
  const bool saved = session.autosaveIfNeeded(&result);
  if (!result.empty()) std::fprintf(stderr, "ion: %s%s\n", saved ? "" : "could not autosave: ", result.c_str());
  return saved ? 0 : 1;
}
