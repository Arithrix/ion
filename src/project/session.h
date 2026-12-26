#pragma once

#include <array>
#include <bitset>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "engine/drum/drum_engine.h"
#include "engine/fm/dx7_voice.h"
#include "engine/fx/effects.h"
#include "engine/module.h"
#include "engine/take.h"
#include "library/fm_library.h"
#include "library/recording.h"
#include "library/slicer.h"
#include "library/sample_loader.h"
#include "library/syx.h"
#include "project/config.h"
#include "project/history.h"
#include "project/paths.h"
#include "studio/mix.h"
#include "studio/comp.h"
#include "studio/stretch.h"

namespace ion {
struct Proposal;
struct EffectPreset;
struct SynthSound;
struct KitSelection;
struct SetupSelection;
struct MediaLink;

// 1: Phase 1. 2: FM macros, the program list, library ids (v0.2.0). 3: drum kits (v0.3.0).
// 4: inserts, sends, the returns and the master chain (v0.4.0). 5: sampler tracks (v0.5.0).
// 6: the Rec screen's setup (v0.6.0). 7: Plaits tracks (v0.7.0). 8: modulation (v0.8.0).
// 9: ACID tracks and Drive inserts (v0.9.0). 10: CHIP tracks (v0.10.0).
// 11: tracker, arrangement, automation, audio clips and chord draft.
// 12: any number of tracks, tracks without a MIDI channel.
inline constexpr int kProjectFormat = 12;

struct PadState {
  // As saved: an absolute path, or one relative to the project folder
  // ("samples/bd.wav", after collect), or a versioned ion:drum reference.
  // An empty string means no sample.
  std::string sample;
  int root = -1;  // the note of a zone in a sampler with several samples
  bool operator==(const PadState&) const = default;
};

// A recording a track can play instead of its instrument and clips (session_freeze.cpp).
struct FrozenAudio {
  std::string file;  // in the project folder; empty when the track isn't frozen
  std::string key;   // stands for everything that shaped the sound
  bool operator==(const FrozenAudio&) const = default;
};

struct TrackState {
  EngineType engine = EngineType::None;
  int channel = 0;  // 0-15, −1 listens to none
  // FM. The voice is kept in the project too, so a project plays the same
  // even on a machine whose library doesn't have it.
  bool hasVoice = false;
  syx::Voice voice{};       // as stored, without macros
  std::string voiceSource;  // bank it came from, e.g. "rom1a", or "saved"
  int64_t libraryId = 0;    // in this machine's library, or 0
  // Drum: 16 pads; Sampler: its sample is pads[0], or up to 16 zones with their
  // roots, low to high. Their settings are
  // engine parameters, like FM's macros.
  std::array<PadState, DrumEngine::kPads> pads{};
  std::string kit;  // the kit's name, if it was loaded from or saved as one
  // Plaits: the patches "6-op FM a" plays, up to 32 (D-57). Harmonics picks among them.
  std::vector<syx::Voice> plaitsPatches;
  // Modulation routes' targets (D-58): an index within this track's values, or −1.
  std::array<int16_t, kModRoutes> modTargets = [] {
    std::array<int16_t, kModRoutes> a{};
    a.fill(-1);
    return a;
  }();
  FrozenAudio frozen;
  bool operator==(const TrackState&) const = default;
};

// How the next take is recorded and where it goes (the Rec screen's Setup).
struct RecSetup {
  RecSource source = RecSource::Master;
  std::bitset<kMaxTracks> tracks;  // RecSource::Tracks
  RecTap tap = RecTap::Post;
  int bars = 4;            // 1, 2, 4, 8 or 16; 0 = until stopped
  bool synced = true;      // start on the next tracker or MIDI bar, else at once
  enum class Dest : uint8_t { Library, Sampler, Drum, Clip, SongClip };
  std::string clipPattern;  // captured at arm time
  int clipRow=0, clipAbsolute=0;
  Dest dest = Dest::Library;
  int destTrack = 0;
  int firstPad = 0;        // Drum: slices go onto this pad and up
  SliceMode slice = SliceMode::Chords;
  int sliceCount = 8;      // SliceMode::Equal
  bool muteSources = true; // after the take, mute the tracks it recorded
  bool operator==(const RecSetup& r) const {
    // The current punch-in positions are never saved.
    return source == r.source && tracks == r.tracks && tap == r.tap && bars == r.bars &&
      synced == r.synced && dest == r.dest && destTrack == r.destTrack && firstPad == r.firstPad &&
      slice == r.slice && sliceCount == r.sliceCount && muteSources == r.muteSources;
  }
};

// One entry in the project's program-change list.
struct ProgramEntry {
  syx::Voice voice{};
  std::string source;
  bool operator==(const ProgramEntry&) const = default;
};

// The project document and everything that changes it.
//
// Session is the only thing that sends commands to the Module, from a single
// control thread: the UI thread, or main() in headless mode. It keeps what the
// audio thread can't be asked for (engine types, voices, channel map, CC map);
// parameter values live in the Module's ParamStore.
class Session {
 public:
  Session(Module& module, Paths paths, Config& config);
  ~Session();

  // ---- project files ----
  void newProject(const std::string& name);  // empty tracks, defaults
  bool load(const std::string& name, std::string& error);
  bool save(std::string& error);
  // Takes on `next`, an edit made elsewhere to `base`, as one undo step. Only
  // what differs changes, so playback and held notes carry on. Edits made here
  // since `base` are kept; if both changed the same thing, nothing happens.
  bool adopt(const std::string& base, const std::string& next, const std::string& label, std::string& error);
  // The project as it is now, saved or not. The text stays the same (and so
  // does its revision) until something changes.
  const std::string& liveDocument();
  // ion-song on a project that's open in the program: start from `document`
  // and give finished work to `save` instead of the disk.
  using Saver = std::function<bool(std::string& document, std::string& error)>;
  bool attach(const std::string& name, const std::string& document, Saver save, std::string& error);
  bool attached() const { return static_cast<bool>(saver_); }
  // Leave samples on disk: for reading and comparing documents.
  void setDocumentOnly(bool on) { documentOnly_ = on; }
  // Single-threaded offline editor. Must never run alongside an audio worker.
  void setBackground(bool enabled) { background_ = enabled; }
  std::string revision() const;
  // Read the exact saved bytes associated with revision(), even when a
  // collaborator publishes a new version during a paged inspection.
  const std::string& savedDocument() const { return diskText_; }
  const std::string& historyWarning() const { return historyWarning_; }
  bool changedOnDisk() const;
  struct ExternalReview {
    std::vector<std::string> changes, conflicts;
    std::string error;
    bool merging = false;
    bool ready() const { return error.empty() && conflicts.empty() && !candidate.empty(); }
    const Proposal* proposal() const { return packet.get(); }
    const ProjectVersion* version() const { return snapshot.get(); }
    // Full documents for a read-only A/B audition on an isolated renderer.
    const std::string& previewDocument(bool after) const { return after ? candidate : local; }
   private:
    friend class Session;
    std::shared_ptr<const Proposal> packet;
    std::shared_ptr<const ProjectVersion> snapshot;
    std::string disk, local, candidate, revision;
    uint64_t generation = 0;
  };
  ExternalReview reviewExternal() const;
  ExternalReview reviewProposal(const std::string& id) const;
  ExternalReview reviewVersion(const std::string& id, Recall selection = {}, bool includeConflicts = false) const;
  bool acceptExternal(const ExternalReview& review, std::string& error);
  bool saveAs(const std::string& name, std::string& error);
  // An autosave newer than the saved project (or with no saved project).
  bool hasRecovery(const std::string& name) const;
  bool recover(const std::string& name, std::string& error, const std::string* offered = nullptr);
  bool discardRecovery(const std::string& offered, std::string& error);
  const std::string& name() const { return name_; }
  bool dirty() const;
  // Writes the autosave now if anything changed since the last one (clean exit).
  bool autosaveIfNeeded(std::string* notice = nullptr);
  std::vector<std::string> listProjects() const;
  // What's in a saved project, for the Library screen, without loading it.
  struct ProjectSummary {
    struct Track {
      EngineType engine = EngineType::None;
      std::string sound;
    };
    std::vector<Track> tracks;
    int programs = 0;
    std::string savedAt;  // ISO time from the file
    bool ok = false;
  };
  ProjectSummary projectSummary(const std::string& name) const;
  std::string lastProject() const;  // from state.toml
  // A fresh name like "sketch 2026-11-06" that isn't taken.
  std::string freshName() const;

  // Called ~10 times a second: handles audio-thread notifications, autosaves.
  void tick();
  // The last thing worth telling the user ("learned cc 74 …"); cleared on read.
  std::string takeMessage();

  // ---- Studio ----
  const Song& song() const { return *song_; }
  std::shared_ptr<const Song> songVersion() const { return song_; }
  bool setSong(Song next, const std::string& label, std::string& error);
  bool setCues(std::vector<Cue> cues, const std::string& label, std::string& error);
  std::unique_ptr<Timeline> timeline(const Song& song) const;
  void play(PlayRequest request = {});
  void followClock(bool enable);
  bool followsClock() const { return followClock_; }
  void previewSong(const Song& preview, PlayRequest request = {}, int backingStrip = -1);
  void previewPlan(std::unique_ptr<Timeline> plan, PlayRequest request);
  void stopSongPreview();
  void stop();
  void trackMidi(int t, const MidiMessage& msg);
  uint32_t captureInput(bool enabled, int consumeChannel = -1, AutomationSink sink = {});
  void setChordPads(uint32_t token, int track, const ChordPads& pads);
  SampleLoader::Ptr clipSample(const std::string& path) const;
  std::string clipError(const std::string& path) const;
  uint64_t projectGeneration() const { return projectGeneration_; }
  // Project-local mix versions. Audition affects the audio thread only.
  const MixBank& mixes() const { return *mixes_; }
  const SavedMix& savedMix(const std::string& name) const;
  void storeMix(SavedMix mix, bool replace = false);
  void renameMix(const std::string& name, const std::string& next);
  void removeMix(const std::string& name);
  void recallMix(const std::string& name, MixSelection range = {}, bool allowPartial = false);
  void previewMix(const std::string& name, MixSelection range = {});
  void previewEffectPreset(int scope, int slot, const EffectPreset& preset, float amount = 1.f);
  void recallEffectPreset(int scope, int slot, const EffectPreset& preset, float amount = 1.f);
  void stopMixPreview();
  void auditionSound(std::unique_ptr<SoundPreview> sound);
  void applySound(int track, const SynthSound& sound);
  void previewSetupBalance(int track, const SetupSelection& selection);
  int applySetup(const SetupSelection& selection);
  bool previewingMix() const { return previewMix_; }
  // ---- tracks ----
  int trackCount() const { return song_->trackCount(); }
  // `count` new empty tracks after the last. Returns the first, or −1 when there's no room.
  int addTracks(int count = 1);
  // Reorders, removes, copies and inserts tracks: from[i] is the track that
  // becomes track i, or −1 for a new one. Everything about a track goes along:
  // notes, clips, curves, cues, routing, sound, mix and saved mixes.
  bool arrangeTracks(const std::vector<int>& from, const std::string& label, std::string& error);
  bool removeTrack(int t, std::string& error);
  bool moveTrack(int t, int to, std::string& error);
  bool duplicateTrack(int t, std::string& error);  // the copy follows it
  const TrackState& track(int t) const { return tracks_[static_cast<std::size_t>(t)]; }
  void setEngine(int t, EngineType type);
  void setVoice(int t, const syx::Voice& voice, const std::string& source);
  void setChannel(int t, int channel);

  // ---- parameters ----
  // The value the user set (or a CC moved it to); see values_.
  float param(ParamRef ref) const { return values_[static_cast<std::size_t>(ParamStore::index(ref))]; }
  const ParamInfo* paramInfo(ParamRef ref) const;
  void setParam(ParamRef ref, float value);
  void nudgeParam(ParamRef ref, int direction, bool coarse);
  std::string paramLabel(ParamRef ref) const;  // "Track 3 · Fader"
  std::string paramKey(ParamRef ref) const;    // "track3.fader"
  std::optional<ParamRef> parseParamKey(const std::string& key) const;

  // ---- CC map ----
  struct CcEntry {
    int slot;
    CcMapping mapping;
  };
  std::vector<CcEntry> ccMappings() const;
  void learn(ParamRef ref);
  void cancelLearn();
  std::optional<ParamRef> learning() const { return learning_; }
  void removeMapping(int slot);
  // Maps a CC (channel 0-15 or kAnyChannel) to a parameter, replacing anything
  // that CC or that parameter was mapped to. Returns the slot, or -1 if full.
  int addMapping(uint8_t channel, uint8_t cc, ParamRef target, float lo = 0.0f, float hi = 1.0f);
  void setMappingRange(int slot, float lo, float hi);

  // ---- playing ----
  void sendMidi(const MidiMessage& m);  // dispatched exactly like OXI input
  void panic();
  void resetMeter();
  void setTiming(MidiTiming timing);    // also stored in the config

  // ---- the FM library ----
  // Opens ~/.local/share/ion/library.db. Without it, browsing is empty but
  // everything else works (projects carry their own voices).
  bool openLibrary(std::string& error);
  FmLibrary* library() { return library_.get(); }
  const FmLibrary* library() const { return library_.get(); }
  // Loads a library patch onto FM track t. Macros stay where they are: they
  // apply to whatever patch is loaded.
  void loadPatch(int t, const FmPatch& patch);
  dx7::Macros macros(int t) const;
  void resetMacros(int t);  // "undo edits"
  // The track's voice with its macros baked in, as a new library voice named
  // `name`, which then replaces it on the track with the macros at zero.
  // Returns the library id (an existing one if the result is a duplicate).
  int64_t savePatchAs(int t, const std::string& name, std::string& error);
  // Writes `voices` as 32-voice banks: ~/ion/exports/<name>.syx, or
  // <name> 1.syx, <name> 2.syx … when there are more than 32.
  bool exportVoices(const std::vector<syx::Voice>& voices, const std::string& name,
                    std::vector<std::filesystem::path>& written, std::string& error);

  // ---- program change (HANDOFF §6.3): a per-project list of up to 128 voices ----
  const std::vector<ProgramEntry>& programs() const { return programs_; }
  int programIndex(const syx::Voice& voice) const;  // -1 if not in the list
  // Adds the voice at the end, or removes it if it's already there. False if the list is full.
  bool toggleProgram(const syx::Voice& voice, const std::string& source);
  void moveProgram(int index, int delta);
  void setProgramChange(bool on);  // also stored in the config

  // ---- drum kits (HANDOFF §6.1) ----
  // Puts the sample at `path` on a pad of drum track t. It loads on the disk
  // thread and starts playing once tick() hands it over; the pad's old sample
  // plays until then. An empty path clears the pad.
  void setPadSample(int t, int pad, const std::string& path);
  // A sampler's samples, each played around its root. The root parameter goes
  // back to C3, where it shifts nothing.
  void setZones(int t, const std::vector<PadState>& zones, const std::string& name);
  int zoneCount(int t) const;  // 0 for a single sample
  enum class PadStatus { Empty, Loading, Ready, Failed };
  PadStatus padStatus(int t, int pad) const;
  const std::string& padError(int t, int pad) const;  // why it Failed
  SampleLoader::Ptr padSample(int t, int pad) const;   // null until loaded
  std::string padName(int t, int pad) const;           // the file name without extension, or ""
  // A saved pad path made absolute (relative ones are inside the project folder).
  std::filesystem::path resolveSample(const std::string& stored) const;
  // Copies every sample the drum tracks use from outside the project folder
  // into its samples/ folder and points the pads at the copies, so the
  // project can be moved or backed up whole. Returns the number of files copied.
  int collectSamples(std::string& error);
  // Rewrite all references to each stored path as one undoable edit.
  // The expected use counts and all new sources are checked first.
  void relinkMedia(std::span<const MediaLink> links);
  int retryUnavailableMedia();
  // Kits: ~/ion/kits/<name>.json, with each pad's sample (absolute path) and settings.
  void applyKit(int t, const KitSelection& selection);
  bool saveKit(int t, const std::string& name, std::string& error);
  bool loadKit(int t, const std::filesystem::path& file, std::string& error);
  std::vector<std::string> listKits() const;
  struct KitSummary {
    std::array<std::string, DrumEngine::kPads> samples{};  // as saved; empty = no sample
    std::string savedAt;
    bool ok = false;
  };
  KitSummary kitSummary(const std::string& name) const;

  // The sample browser's preview. Loads the file and, if `play`, plays it once
  // into the master. previewed() returns it once loaded (for the waveform).
  void preview(const std::filesystem::path& path, bool play);
  void stopPreview();
  SampleLoader::Ptr previewed(const std::filesystem::path& path) const;
  std::string previewError(const std::filesystem::path& path) const;
  // Loads queued or waiting for tick().
  int samplesLoading() const;
  // Waits until every pad sample (and preview) is loaded and handed to the engine (ion-render, tests).
  bool waitForSamples(int timeoutMs = 10000);
  int pinnedSamples() const { return static_cast<int>(pinned_.size()); }  // for tests

  // ---- modulation (D-58) ----
  // Whether a value can be modulated: a continuous value on a track (not a
  // switch, a choice, or modulation's own settings).
  bool modulatable(ParamRef ref) const;
  // Points route `route` of track t at `target` (one of that track's values), or nothing.
  void setModTarget(int t, int route, std::optional<ParamRef> target);
  std::optional<ParamRef> modTarget(int t, int route) const;
  // A new route onto `target`: the first route with nothing to move, set to
  // LFO 1 at 25% so it's heard at once. Returns the route, or −1 if all eight are in use.
  int addModRoute(ParamRef target);

  // ---- Plaits (HANDOFF §6.4, D-56, D-57) ----
  static constexpr int kMaxPlaitsPatches = 32;
  // The patch list for "6-op FM a" on Plaits track t (at most 32 kept). Empty:
  // that model plays Plaits' own first bank.
  void setPlaitsPatches(int t, std::vector<syx::Voice> patches);
  // Presets: ~/ion/presets/plaits/<name>.json, every setting and the patch list.
  bool savePlaitsPreset(int t, const std::string& name, std::string& error);
  bool loadPlaitsPreset(int t, const std::string& name, std::string& error);
  std::vector<std::string> listPlaitsPresets() const;

  // ---- effects (HANDOFF §7) ----
  // Three insert slots in every scope (tracks, master, the two returns). A
  // return's slot 0 is its own delay or reverb and can't be changed.
  EffectType insert(int scope, int slot) const;
  bool insertFixed(int scope, int slot) const;
  bool insertUnused(int scope, int slot) const;  // off, with every setting as it came
  // A new effect of `type` in the slot (None empties it), at its defaults and switched in.
  void setInsert(int scope, int slot, EffectType type);
  // Swaps a slot with its neighbour (delta ±1), settings and all.
  void moveInsert(int scope, int slot, int delta);

  // ---- resampling (HANDOFF §7.6, DECISIONS D-51 to D-53) ----
  // Takes are written to the project's recordings/ folder as 48 kHz float WAV
  // with a JSON sidecar (D-49), then sent where the setup says.
  RecSetup& recSetup() { return rec_; }
  const RecSetup& recSetup() const { return rec_; }
  enum class RecState { Idle, Armed, Recording, Review };
  RecState recState() const;
  // The take in flight (armed or recording), for progress and the live waveform.
  const Take* take() const { return take_.get(); }
  // Starts a take with the current setup. False (and why) if it can't.
  bool arm(std::string& error);
  // Record count identical passes of a pattern-local [first, end) range.
  // The bounds here are expanded absolute tracker rows.
  bool armPunch(Punch selection, std::string& error);
  bool armPasses(int first, int end, int track, int count, int lead, std::string& error);
  const std::optional<PassSet>& lastPasses() const { return lastPasses_; }
  void stopTake();    // armed: disarm; synced: stop on the next downbeat; else stop now
  void cancelTake();  // throw the take away

  // A take for drum pads waits here with its slice points until it's committed.
  struct SliceReview {
    std::filesystem::path file;  // the recording
    std::string sidecar;         // only update our own unchanged metadata on commit
    SampleLoader::Ptr sample;    // its audio
    std::vector<int64_t> slices; // start frames, ascending, the first 0
    double tempo = 0;
    int bars = 0;
    int track = 0, firstPad = 0;
    int maxSlices() const { return DrumEngine::kPads - firstPad; }
  };
  const SliceReview* review() const { return review_ ? &*review_ : nullptr; }
  void moveSlice(int i, int64_t delta);  // slice 0 stays at the start
  int addSlice(int64_t at);              // returns its index, or -1 if there's no room
  void removeSlice(int i);
  void playSlice(int i);
  // Writes the slices next to the recording and puts them on the pads, in a choke group.
  bool commitSlices(std::string& error);
  void keepRecording();  // end the review: the recording stays, no pads change

  // A take is undone like any other edit (D-54): the tracks it changed come
  // back; its recording stays in recordings/.

  // This project's recordings, newest first.
  struct RecordingEntry {
    std::filesystem::path path;
    RecordingInfo info;
    double seconds = 0;
  };
  std::vector<RecordingEntry> recordings(int max = 50) const;
  std::filesystem::path recordingsDir() const;

  // ---- undo and redo (DECISIONS D-54) ----
  // Every edit to the project is a step: values, engines, sounds, pads,
  // inserts, the CC map, the program list, what a take changed. CC moves and
  // program changes from the OXI are playing, not editing, and aren't steps.
  // Recording setup is part of the document. Selection, screens and the punch position are transient.
  //
  // commitEdit() turns everything changed since it was last called into one
  // step. The UI calls it after every key or click; tick() calls it too, so
  // headless edits and takes are steps. Repeated presses on one value within
  // a second and a half are one step. Loading or starting a project clears the history.
  // A captured performance or a parameter drag can span many UI frames.
  // Group consecutive song edits or consecutive value moves as one step.
  uint64_t newEditGroup() { return ++nextGroup_; }

  // ---- frozen tracks ----
  // On: the recording plays. Changed: the track would sound different now, so it plays live.
  enum class Freeze { Off, On, Changed, Missing };
  Freeze freezeState(int track) const;
  void setFrozen(int track, FrozenAudio audio);  // {} thaws it
  std::string frozenKey(int track, const Song& song) const;
  std::string freezeProblem(int track) const;  // why it can't be frozen, or ""
  void playFrozen(bool on) { playFrozen_ = on; timelineDirty_ = true; }
  void commitEdit(uint64_t group=0);
  bool canUndo() const { return !undo_.empty() || !docUnchanged() || values_ != undoValues_; }
  bool canRedo() const { return !redo_.empty(); }
  std::string undoLabel() const;  // what undo would undo
  std::string redoLabel() const;
  // Undoes the last step (committing any edit in progress first). Returns its
  // label, or "" if there was nothing to undo.
  std::string undo();
  std::string redo();
  int undoSteps() const { return static_cast<int>(undo_.size()); }

  // ---- JSON (exposed for tests and ion-render) ----
  std::string toJson() const;
  bool fromJson(const std::string& text, std::string& error);

  const Paths& paths() const { return paths_; }
  Config& config() { return config_; }
  const Config& config() const { return config_; }

 private:
  void send(const Command& c);
  void setValue(ParamRef ref, float value);  // values_ + SetParam command
  void defaultValues();
  void reset();
  void bypassDeviceAutomation(const std::string& prefix);
  void installInsert(int scope, int slot, EffectType type);
  void installEngine(int t, EngineType type);
  void markDirty() { dirty_ = autosavedDirty_ = true; }
  void rememberLastProject() const;
  bool writeAutosave(std::string& error);
  std::filesystem::path freeConflictPath() const;
  void clearAutosave();
  bool saveLocked(std::string& error);
  void sendPrograms();
  void linkLibrary(TrackState& tr);  // finds the track's voice in the library
  void requestPad(int t, int pad);
  void sendSample(int t, int pad, const SampleLoader::Ptr& sample);
  void pin(const SampleLoader::Ptr& sample);
  void unpin(const Sample* sample);
  void handleLoads();
  nlohmann::json insertsJson(int scope) const;
  nlohmann::json trackJson(int t) const;  // as saved in project.json
  void trackFromJson(int t, const nlohmann::json& jt);
  void modFromJson(int t, const nlohmann::json& jt);
  void insertsFromJson(int scope, const nlohmann::json& arr);
  void mixerFromJson(int scope, const nlohmann::json& mixer);
  void setIfDifferent(ParamRef ref, float value);
  void finishTake(Take* take);
  bool canRecord(std::string& error) const;
  nlohmann::json recJson() const;
  void recFromJson(const nlohmann::json& j);
  void sendToSampler(int t, const std::string& stored);
  void sendPlaitsBank(int t);
  void sendModTarget(int t, int route);
  // Routes onto values that are going away (an engine or an insert changing) let go of them.
  void dropModTargets(int t, bool engine, int insertSlot);
  std::string soundSlug(int t) const;

  void syncClips();
  void syncMidiOutput();
  void blankTrack(int t);
  void syncTracks();  // tells the Module how many there are; clears those that went
  int sentTracks_ = kNewTracks;
  MidiRouting sentMidiRouting_{};
  void swapMixInserts(int scope, int a, int b);
  std::shared_ptr<const MixBank> mixes_ = std::make_shared<MixBank>();
  bool previewMix_ = false;
  void startMixPreview(std::unique_ptr<MixPreview> preview);
  void refreshTimeline();
  std::vector<FrozenTrack> frozenTracks(const Song& song) const;
  const std::string& frozenKeyNow(int track) const;
  void checkFrozen();
  bool playFrozen_ = true;
  std::vector<int> playingFrozen_;  // as the Module's timeline has it
  void publishTimeline(std::unique_ptr<Timeline> result);
  std::shared_ptr<const Song> song_ = std::make_shared<Song>();
  bool timelineDirty_ = true, previewTimeline_ = false;
  bool followClock_ = false;
  uint32_t captureToken_ = 0;
  uint64_t projectGeneration_ = 0;
  Module& module_;
  Paths paths_;
  Config& config_;
  std::string name_;
  std::string diskText_, recoveryText_;
  std::string historyWarning_;
  std::filesystem::path conflictFile_;
  std::string conflictRevision_;
  bool background_ = false, documentOnly_ = false;
  Saver saver_;
  std::string liveText_;
  std::vector<TrackState> tracks_ = std::vector<TrackState>(kMaxTracks);
  std::array<CcMapping, kMaxCcMappings> cc_{};
  std::array<std::array<EffectType, kInsertSlots>, kScopeCount> inserts_{};
  std::optional<ParamRef> learning_;
  std::unique_ptr<FmLibrary> library_;
  std::vector<ProgramEntry> programs_;
  std::string message_;

  // Samples. Every pointer sent to the audio thread is pinned here (one entry
  // per send) until the audio thread hands it back, so it's never freed in use.
  std::unique_ptr<SampleLoader> loader_;
  struct PadLoad {
    uint64_t tag = 0;         // the load in flight, or the last one
    bool loading = false;
    SampleLoader::Ptr sample; // what the pad plays
    std::string error;
  };
  std::map<std::string, PadLoad> clips_;
  // Sources remade for a tempo (Stretch clips), by StretchCopy::name.
  struct Copy {
    std::shared_ptr<StretchProgress> progress;
    SampleLoader::Ptr sample;
    std::string error;
    uint64_t used = 0;
  };
  std::map<std::string, Copy> copies_;
  uint64_t copyUse_ = 0;
  void syncCopies();
  std::unique_ptr<Stretcher> stretcher_;
  std::vector<std::array<PadLoad, DrumEngine::kPads>> padLoads_ = std::vector<std::array<PadLoad, DrumEngine::kPads>>(kMaxTracks);
  std::vector<SampleLoader::Ptr> pinned_;
  uint64_t nextTag_ = 1;
  uint64_t previewTag_ = 0;
  bool previewPlay_ = false;
  std::filesystem::path previewPath_;
  std::string previewError_;
  std::deque<SampleLoader::Ptr> recentPreviews_;  // so going back up the list is instant

  // Library "last used": a patch counts once it has stayed on a track a while,
  // so scrolling past it doesn't.
  std::array<std::chrono::steady_clock::time_point, kMaxTracks> loadedAt_{};
  std::array<int64_t, kMaxTracks> usedMarked_{};

  // Parameter values as the user intends them. Edits update this at once (so
  // repeated key presses never read a value the audio thread hasn't applied
  // yet); CC moves made on the audio thread are pulled in by tick().
  using Values = std::vector<float>;  // kValues of them: too many for the stack
  static constexpr std::size_t kValues = ParamStore::kScopes * ParamStore::kPerScope;
  Values values_ = Values(kValues);
  struct FreezeKey {
    std::shared_ptr<const Song> song;
    TrackState state;
    std::vector<float> values;
    std::string key;
  };
  mutable std::map<int, FreezeKey> freezeKeys_;
  Values lastStore_ = Values(kValues);  // ParamStore as seen at the last tick
  Values saved_ = Values(kValues);      // values at the last save/load
  Values autosaved_ = Values(kValues);  // values at the last autosave

  // Resampling.
  RecSetup rec_;
  std::unique_ptr<Take> take_;  // in flight: the audio thread may be writing it
  PassSet armedPasses_;
  std::optional<PassSet> lastPasses_;
  bool takeAbandoned_ = false;  // …but it belongs to a project that's been closed
  std::optional<SliceReview> review_;

  // Undo and redo (D-54). The document outside parameter values, as plain
  // data: cheap to copy and compare on every key press.
  struct Doc {
    std::vector<TrackState> tracks;
    std::array<std::array<EffectType, kInsertSlots>, kScopeCount> inserts{};
    std::array<CcMapping, kMaxCcMappings> cc{};
    std::vector<ProgramEntry> programs;
    std::shared_ptr<const Song> song;
    std::shared_ptr<const MixBank> mixes;
    RecSetup recording;
    bool operator==(const Doc&) const = default;
  };
  struct ValueChange {
    uint32_t index;  // into Values
    float before, after;
  };
  struct Step {
    uint64_t group=0;
    bool mergeable = false;
    std::string label;
    std::optional<Doc> before, after;  // only when more than values changed
    std::vector<ValueChange> values;
    std::chrono::steady_clock::time_point at;
  };
  static constexpr std::size_t kMaxSteps = 256;
  Doc doc() const;
  bool replaceContents(const std::string& document, std::string& error);
  bool docUnchanged() const;  // the document is still undoDoc_
  void restoreDoc(const Doc& d);
  void syncModTargets(int t, const TrackState& want);
  void applyStep(const Step& step, bool forward);
  void clearHistory();
  // Names the step being made ("Track 3 · patch BRASS 1"); the first name wins until commitEdit().
  void editLabel(std::string label);
  std::deque<Step> undo_, redo_;
  uint64_t nextGroup_=0;
  Doc undoDoc_;           // the document as of the last step
  Values undoValues_ = Values(kValues);   // …and the values
  std::string editLabel_;

  bool dirty_ = false;          // non-parameter edits since the last save
  bool autosavedDirty_ = false; // …since the last autosave
  std::chrono::steady_clock::time_point lastAutosave_ = std::chrono::steady_clock::now();
};

std::unique_ptr<Engine> createEngine(EngineType type);

}  // namespace ion
