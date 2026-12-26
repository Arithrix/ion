#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "audio/input_queue.h"
#include "core/param_store.h"
#include "studio/sequencer.h"
#include "studio/beat_guide.h"
#include "studio/pads.h"
#include "studio/meter.h"
#include "studio/mix.h"
#include "studio/sound_audition.h"
#include "studio/monitor.h"
#include "studio/insert_monitor.h"
#include "studio/spectrum.h"
#include "studio/groups.h"
#include "studio/strip.h"
#include "core/params.h"
#include "core/spsc_queue.h"
#include "engine/channel_eq.h"
#include "engine/clock.h"
#include "engine/crew.h"
#include "engine/modulation.h"
#include "engine/engine.h"
#include "engine/fx/effects.h"
#include "engine/midi_types.h"
#include "engine/midi_output.h"
#include "engine/sample.h"
#include "engine/take.h"
#include "library/syx.h"

namespace ion {

inline constexpr uint8_t kAnyChannel = 0xFF;
inline constexpr int kMaxCcMappings = 64;

// A CC mapped to a parameter. lo/hi are the normalized range the CC sweeps
// (hi < lo inverts).
struct PlaitsBank;

struct CcMapping {
  bool used = false;
  uint8_t channel = kAnyChannel;  // 0-15, or kAnyChannel
  uint8_t cc = 0;
  ParamRef target{};
  float lo = 0.0f;
  float hi = 1.0f;
  bool operator==(const CcMapping&) const = default;
};

// How live MIDI is timed (HANDOFF §5, DECISIONS D-19).
enum class MidiTiming : uint8_t {
  Tight,      // each event at its exact arrival offset, one buffer later: no jitter
  Immediate,  // at the start of the next block: lowest latency, up to one buffer of jitter
};

// The project's program-change list (HANDOFF §6.3): program N loads voice N
// onto the FM tracks listening on that channel. Built on the control thread,
// handed to the audio thread whole, and handed back to be freed.
inline constexpr int kMaxPrograms = 128;
struct ProgramTable {
  int count = 0;
  std::array<syx::Voice, kMaxPrograms> voices{};
};

// Control thread → audio thread. One producer (the UI thread, or main in headless).
struct Command {
  enum class Type : uint8_t {
    Midi,          // `midi`, dispatched like live input (piano mode, audition)
    SetTracks,     // the song has `slot` tracks now
    MidiRouting,   // `midiRouting`; the old one comes back as RoutingRetired
    Panic,
    SetTimeline, Play, Stop, TrackMidi, Capture, SetChordPads, ResetMeter, FollowClock, MixPreview,
    SoundPreview,
    LoadVoice,     // FM voice onto `track`
    SetParam,      // `param` = `value`
    SetEngine,     // `engine` onto `track` (may be null); the old one comes back as a Notification
    SetChannel,    // `track` listens on MIDI channel `value` (0-15)
    SetCcMapping,  // `mapping` into `slot`
    LearnCc,       // next incoming CC is reported for `param`
    CancelLearn,
    SetTiming,     // `value`: MidiTiming
    SetPrograms,   // `programs` (may be null: program change off); the old table comes back as a Notification
    SetSample,     // `sample` (may be null) onto pad or zone `slot` of `track`, a zone's root + 1 in `value`; the old one comes back as SampleReleased
    Preview,       // play `sample` once at gain `value`, straight to the master (null stops); comes back as SampleReleased
    SetInsert,     // `effect` (may be null) into insert `slot` of `scope`; the old one comes back as EffectRetired
    Record,        // start `take` (armed until the next downbeat if it's synced); comes back as TakeDone
    StopRecord,    // armed: disarm; synced: stop on the next downbeat; otherwise stop now
    CancelRecord,  // drop the take (it comes back as TakeDone, Cancelled)
    SetPlaitsBank, // `plaitsBank` (may be null: Plaits' own) for the Plaits engine on `track`; the old one comes back as BankRetired
    SetModTarget,  // route `slot` of `track` now moves the value at index `value` in that track (−1: nothing; D-58)
  };
  Type type = Type::Panic;
  Timeline* timeline = nullptr;
  ion::MixPreview* mix = nullptr;
  ion::SoundPreview* sound = nullptr;
  PlayRequest play{};
  AutomationSink automation{};
  uint32_t token = 0;
  uint16_t track = 0;
  MidiMessage midi{};
  ParamRef param{};
  float value = 0;
  Engine* engine = nullptr;
  int slot = 0;
  CcMapping mapping{};
  // Both payloads are trivially copyable. Share space in the bounded queue.
  union {
    syx::Voice voice{};
    ChordPads pads;
  };
  ProgramTable* programs = nullptr;
  const Sample* sample = nullptr;
  ion::MidiRouting* midiRouting = nullptr;
  uint16_t scope = 0;  // SetInsert: any scope, returns and master included
  Effect* effect = nullptr;
  Take* take = nullptr;
  PlaitsBank* plaitsBank = nullptr;
};

// Audio thread → control thread.
struct Notification {
  enum class Type : uint8_t {
    EngineRetired,    // delete `engine` (it's no longer used)
    CcLearned,        // `channel`/`cc` moved while learning `param`
    ProgramsRetired,  // delete `programs`
    ProgramChanged,   // program `program` was loaded onto `track`
    SampleReleased,   // the audio thread no longer uses `sample` (one per SetSample/Preview that sent it)
    EffectRetired,    // delete `effect`
    TakeDone,         // the audio thread has finished with `take` (Done or Cancelled)
    BankRetired,      // delete `plaitsBank`
    RoutingRetired,   // delete `midiRouting`
  };
  Type type = Type::EngineRetired;
  Engine* engine = nullptr;
  uint8_t channel = 0;
  uint8_t cc = 0;
  ParamRef param{};
  ProgramTable* programs = nullptr;
  uint16_t track = 0;
  uint8_t program = 0;
  const Sample* sample = nullptr;
  Effect* effect = nullptr;
  Take* take = nullptr;
  PlaitsBank* plaitsBank = nullptr;
  ion::MidiRouting* midiRouting = nullptr;
};

struct MeterStatus {
  std::atomic<float> peakLeft{0}, peakRight{0};  // decaying peak, linear
  std::atomic<float> rmsLeft{0}, rmsRight{0};    // ~300 ms RMS, linear
};

// Written by the audio thread, read by anyone.
struct ModuleStatus {
  std::atomic<float> dspLoad{0};      // smoothed fraction of the callback period
  std::atomic<float> dspLoadPeak{0};  // worst single callback since start
  std::atomic<uint32_t> callbackFrames{0};
  std::atomic<uint64_t> framesRendered{0};
  std::atomic<int> voices{0};
  std::atomic<uint32_t> midiReceived{0};
  std::atomic<uint32_t> lastMidi{0};  // status | data1 << 8 | data2 << 16 (excluding clock)
  std::atomic<uint32_t> droppedMidi{0};
  std::atomic<uint32_t> clippedBlocks{0};
  std::atomic<uint32_t> healed{0};  // blocks dropped because a sound or effect produced NaN or infinity
  std::array<MeterStatus, kMaxTracks> track{};
  MeterStatus master{};
  MasterReadings programme;
  std::array<std::atomic<float>, kScopeCount> duck{};
  std::array<MeterStatus, kGroupCount> groups{};
  std::array<std::atomic<int>, kMaxTracks> outputs{};
  std::array<MeterStatus, 2> returns{};  // delay, reverb
  // Gain reduction in dB of each insert (compressors), and of the master limiter.
  std::array<std::array<std::atomic<float>, kInsertSlots>, kScopeCount> reduction{};
  std::array<std::array<DynamicsMeter, kInsertSlots>, kScopeCount> dynamics{};
  std::atomic<float> limiter{0}, limiterPeak{0};
  std::atomic<int> limiterPeakOffset{0};
  std::array<std::atomic<uint32_t>, kMaxTracks> trackNotes{};  // note-on counter, for activity lights
  std::array<std::atomic<int>, kMaxTracks> trackVoices{};
  std::array<std::atomic<uint8_t>, kMaxTracks> trackEngine{};  // EngineType
  std::array<std::array<std::atomic<uint32_t>, 16>, kMaxTracks> padHits{};  // drum pad trigger counters
  // Modulation, for the UI: each route's target as modulation has it now
  // (0…1 of its range; −1 when the route isn't moving anything), and the
  // LFOs' and envelopes' outputs (LFOs −1…1, envelopes 0…1).
  std::array<std::array<std::atomic<float>, kModRoutes>, kMaxTracks> modLive{};
  std::array<std::array<std::atomic<float>, kLfos + kModEnvs>, kMaxTracks> modSources{};
  std::atomic<bool> previewing{false};
  std::atomic<float> bpm{0};
  std::atomic<bool> clockPresent{false};
  std::atomic<bool> running{false};
  std::atomic<int> bar{0};
  std::atomic<int> beat{0};
  std::atomic<bool> learning{false};
};

// The sound module: the tracks, MIDI dispatch, mixer, master.
//
// Threads: exactly one MIDI producer (pushMidi), one control thread
// (pushCommand / popNotification) and the audio thread (process).
class Module {
 public:
  Module();
  ~Module();
  Module(const Module&) = delete;
  Module& operator=(const Module&) = delete;

  // Threads that help render the tracks. Set up on the control thread before
  // audio runs. Auto uses them only when there's enough work to share;
  // Offline does too, but keeps them awake from one call to the next.
  enum class Share : uint8_t { Auto, Always, Never, Offline };
  Crew& crew() { return crew_; }
  void share(Share how) { share_ = how; }
  // Renders faster than real time with every spare processor while it lives.
  class Offline {
   public:
    explicit Offline(Module& module) : module_(module) {
      if (module.crew_.helpers()) return;
      module.share_ = Share::Offline;
      module.crew_.start(Crew::suggested(7));
      started_ = true;
    }
    ~Offline() {
      if (!started_) return;
      module_.crew_.stop();
      module_.share_ = Share::Auto;
    }
    Offline(const Offline&) = delete;
    Offline& operator=(const Offline&) = delete;

   private:
    Module& module_;
    bool started_ = false;
  };

  // ---- producers ----
  uint32_t primeInput(uint32_t quantum) noexcept { return input_.prime(quantum); }
  bool inputReady(uint32_t generation) const noexcept { return input_.ready(generation); }
  void pushInput(const float* stereo, std::size_t frames) noexcept { input_.push(stereo,frames); }
  bool pushMidi(const MidiEvent& e);    // MIDI thread (or offline driver) only
  bool pushCommand(const Command& c);   // control thread only; false when full (retry)
  std::optional<Notification> popNotification();  // control thread only
  // On the control thread, read back CC moves only after our own edits have
  // reached the render thread. A stale value could otherwise overwrite an edit.
  bool caughtUp() const noexcept { return applied_.load(std::memory_order_acquire) == submitted_; }
  // A session can end with a recording command still in flight.
  void keepTake(std::unique_ptr<Take> take) { abandonedTakes_.push_back(std::move(take)); }

  // ---- audio thread ----
  // Fills `frames` interleaved stereo frames. `cycleNs` is the CLOCK_MONOTONIC
  // time of this cycle's start (0 if unknown) and is used to place live MIDI.
  void process(float* interleaved, std::size_t frames, int64_t cycleNs = 0) noexcept;
  // Audio consumer only. A single-threaded offline editor can also drain a
  // full control queue without advancing time before its first audio block.
  void drainCommands() noexcept;

  // Installed only on an isolated renderer. Each process() of one block
  // fills the selected interleaved input before trim, EQ and inserts.
  struct DryTap {
    int track;
    bool instrumentOnly;
    std::array<float, 2 * kBlockSize> stereo{};
  };
  void offlineInput(DryTap* tap) noexcept {
    offlineInput_ = tap && tap->track >= 0 && tap->track < kMaxTracks ? tap : nullptr;
  }
  // Offline consumer only, immediately after process() with exactly one block.
  void copyStem(int scope, float* interleaved) const noexcept;
  // Non-overlapping contributions to the master. Track taps exclude the
  // portion routed through a group so summing these stems is meaningful.
  void copyMixStem(int scope, float* interleaved) const noexcept;
  BeatGuide& beatGuide() { return beatGuide_; }
  const BeatGuide& beatGuide() const { return beatGuide_; }
  OutputMonitor& monitor() { return monitor_; }
  InsertMonitor& insertMonitor() { return insertMonitor_; }
  SpectrumTap& spectrum() { return spectrum_; }
  const PlayStatus& transport() const { return seq_.status(); }
  MidiOutput& midiOutput() noexcept {return midiOut_;}
  const MidiOutput& midiOutput()const noexcept{return midiOut_;}
  std::optional<InputEcho> popInput() { return seq_.popInput(); }
  void reclaimTimelines() { seq_.reclaim(); audition_.reclaim(); sounds_.reclaim(); }
  const ModuleStatus& status() const { return status_; }
  const ParamStore& params() const { return store_; }

 private:
  friend class Sequencer;
  friend struct FrameBoundaryFixture;  // offline boundary tests initialize the clock before first use
  friend class MidiOutput;
  MidiOutput midiOut_;
  Sequencer seq_{*this};
  using Source = GateSource;
  struct LivePads {
    int track=-1, channel=-1;
    bool pedal=false;
    ChordPads bank{};
    std::array<PadVoicing,128> held{};
    std::array<bool,128> latched{};
    std::array<uint8_t,128> owners{};
  } pads_;
  void setChordPads(const Command& c) noexcept;
  void releasePad(uint8_t key) noexcept;
  void releasePads() noexcept;
  void padKey(const MidiMessage& m) noexcept;
  void padPedal(bool down) noexcept;
  void dispatchTrack(int t, const MidiMessage& m, Source source = Source::Tracker) noexcept;
  // Gate ownership is the union of independent inputs to this pitch. A late
  // note-off from one input must never release a key held by another.
  std::array<std::array<uint8_t,128>,kMaxTracks> gateSources_{};
  std::array<std::array<uint8_t,128>,kMaxTracks> gateVelocity_{};
  std::array<bool,kMaxTracks> sustained_{};
  // A hand on a controller is live input, separate from the project's
  // saved settings. Keep it available when a lane ends or playback stops.
  struct LiveExpression {
    std::optional<int> value;
    int64_t until = 0;
    uint32_t run = 0;
  };
  std::array<std::array<LiveExpression, kExpressionCount>, kMaxTracks> expression_{};
  void heal(int scope, float* left, float* right) noexcept;
  void resetExpression(int track) noexcept;
  struct Pending {
    MidiMessage msg;
    int64_t frame;  // -1 = as soon as possible
  };

  template <class F>
  void eachScope(F&& f) noexcept {  // the tracks in use, then the master, returns and groups
    for (int s = 0; s < tracks_; ++s) f(s);
    for (int s = kMasterScope; s < kScopeCount; ++s) f(s);
  }
  void renderBlock() noexcept;
  void renderEngines(std::size_t from, std::size_t to) noexcept;
  void mix() noexcept;
  void dispatch(const MidiMessage& m, int64_t frame) noexcept;
  void handleCommand(const Command& c) noexcept;
  void applyParam(ParamRef ref, float value) noexcept;
  // Modulation (D-58): puts track t's routes onto their targets, over the values set.
  void modulate(int t) noexcept;
  // Sets the value the DSP uses without touching the value set (the ParamStore's).
  void applyEffective(ParamRef ref, float value) noexcept;
  float liveValue(ParamRef ref) const noexcept;
  void auditionMix(MixPreview* next) noexcept;
  MixAudition audition_;
  SoundAudition sounds_;
  void auditionSound(SoundPreview* next) noexcept;
  const ParamInfo* info(ParamRef ref) const noexcept;
  void notify(const Notification& n) noexcept;
  void releaseSample(const Sample* s) noexcept;
  void renderPreview() noexcept;
  // Runs scope's insert chain over l/r (kBlockSize), with bypass crossfades.
  void runInserts(int scope, float* l, float* r) noexcept;
  // EQ, then fader and pan into the master sum, for a return or a track.
  void strip(int scope, float* l, float* r, float gainScale, float* outL, float* outR) noexcept;
  // Recording (HANDOFF §7.6, DECISIONS D-51).
  void startTake(Take* t) noexcept;
  void takeTick(int64_t frame, int64_t tick, bool tracker, double bpm) noexcept;
  void downbeat(int bar) noexcept;
  void takeClockStopped(bool tracker = false, int64_t frame = -1) noexcept;
  void captureTake(const float* l, const float* r, int64_t delay) noexcept;
  void endTake(Take::State state) noexcept;
  bool capturing() const noexcept { return take_ && take_->state.load(std::memory_order_relaxed) == Take::State::Recording; }

  // ---- audio-thread state ----
  int tracks_ = kNewTracks;  // how many the song has
  Crew crew_;
  Share share_ = Share::Auto;
  std::array<Engine*, kMaxTracks> engines_{};
  std::array<int, kMaxTracks> channels_{};  // −1: listens to none
  GroupRouting::Controls values_{};
  GroupRouting routing_;
  std::array<CcMapping, kMaxCcMappings> ccMap_{};
  std::optional<ParamRef> learn_;
  MidiTiming timing_ = MidiTiming::Tight;
  ProgramTable* programs_ = nullptr;
  std::array<TrackModulation, kMaxTracks> mod_{};
  std::array<std::array<int16_t, kModRoutes>, kMaxTracks> modTarget_{};  // −1: none
  std::array<std::array<int16_t, kModRoutes>, kMaxTracks> modApplied_{};  // targets moved last block (to put back)

  // The sample browser's preview: plays once into the master. A new preview
  // fades the previous one out over 5 ms instead of cutting it.
  struct PreviewVoice {
    const Sample* sample = nullptr;
    int64_t pos = 0;
    float gain = 0;
    float fade = 1;      // 1 = full; falls to 0 when fading
    bool fading = false;
  };
  std::array<PreviewVoice, 2> preview_{};

  std::array<ChannelEq, kScopeCount> eq_;
  struct StripState {
    float gainLeft = 0, gainRight = 0;  // current, ramped per block
    float peakLeft = 0, peakRight = 0, msLeft = 0, msRight = 0;
    float sendA = 0, sendB = 0;         // current send gains, ramped
  };
  std::array<StripState, kScopeCount> strips_{};  // master_ is strips_[kMasterScope]
  StripState& master_ = strips_[kMasterScope];

  // Inserts, per scope. The returns' slot 0 is their own effect (the delay,
  // the reverb), made with the module and never swapped.
  std::array<std::array<Effect*, kInsertSlots>, kScopeCount> fx_{};
  std::array<std::array<float, kInsertSlots>, kScopeCount> fxMix_{};  // bypass crossfade, 1 = in
  Limiter limiter_;
  ProgrammeMeter programme_;
  BeatGuide beatGuide_;
  OutputMonitor monitor_;
  InsertMonitor insertMonitor_;
  SpectrumTap spectrum_;
  std::array<StudioStrip, kScopeCount> stereo_{};
  float keyPeaks_[kMaxTracks][kBlockSize]{};
  float keyLeft_[kMaxTracks][kBlockSize]{},keyRight_[kMaxTracks][kBlockSize]{};
  // Blocks each scope's EQ and inserts have had silence in and (near) silence
  // out: past a few, they're skipped until sound arrives (an idle reverb costs nothing).
  std::array<int, kScopeCount> quiet_{};
  bool asleep(int scope, const float* l, const float* r) noexcept;
  void settle(int scope, const float* l, const float* r) noexcept;
  float busLeft_[2][kBlockSize]{}, busRight_[2][kBlockSize]{};
  ClockFollower clock_;

  InputQueue input_;
  float inputL_[kBlockSize]{},inputR_[kBlockSize]{};
  uint32_t inputDropped_=0;
  Take* take_ = nullptr;
  int64_t takeStart_ = 0;  // module frame of the take's first sample
  int64_t takeEnd_ = -1;   // capture stops here (exclusive) once known
  int takeTicks_ = 0;      // clock ticks since the start tick
  float recLeft_[kBlockSize]{}, recRight_[kBlockSize]{};  // the tracks being recorded, summed
  std::array<float, kMaxTracks> recGainLeft_{}, recGainRight_{};  // post-fx tap: fader and pan, ramped

  DryTap* offlineInput_ = nullptr;
  float trackLeft_[kMaxTracks][kBlockSize]{};
  float trackRight_[kMaxTracks][kBlockSize]{};
  float left_[kBlockSize]{};
  float right_[kBlockSize]{};

  std::array<Pending, 2048> pending_{};
  std::size_t pendingHead_ = 0, pendingCount_ = 0;

  std::size_t blockPos_ = kBlockSize;  // kBlockSize = "need a new block"
  int64_t frames_ = 0;                 // first frame of the next block to render
  int64_t outFrame_ = 0;               // frames handed to the device so far
  float load_ = 0;

  // ---- shared ----
  SpscQueue<MidiEvent, 1024> midiQueue_;
  uint64_t submitted_ = 0;  // control thread only
  std::atomic<uint64_t> applied_{0};
  std::vector<std::unique_ptr<Take>> abandonedTakes_;
  SpscQueue<Command, 8192> commandQueue_;  // a project load sends a few hundred
  SpscQueue<Notification, 2048> notifications_;
  ModuleStatus status_;
  ParamStore store_;
};

}  // namespace ion
