#pragma once

// Every parameter the UI, the CC map and project files can address.
//
// A parameter is identified by a ParamRef: a scope (a track or the master)
// and an index into that scope's table. Mixer parameters are the same for every
// track; engine parameters come from the engine's own table and are numbered
// from kEngineParamBase. Each parameter also has a stable text key
// ("track3.eq.b1.gain") used in project files and CC maps.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ion {

// A song has as many tracks as it needs (Song::trackCount(), 8 in a new one).
// This is only the room set aside for them: what a computer can play in time
// runs out first.
inline constexpr int kMaxTracks = 256;
inline constexpr int kNewTracks = 8;
// Scopes: the tracks, the master, the two send-bus returns, the groups.
inline constexpr uint16_t kMasterScope = kMaxTracks;
inline constexpr uint16_t kDelayScope = kMasterScope + 1;   // send A's return
inline constexpr uint16_t kReverbScope = kMasterScope + 2;  // send B's return
inline constexpr int kFirstGroup = kMasterScope + 3;
inline constexpr int kGroupCount = 4;
inline constexpr int kScopeCount = kFirstGroup + kGroupCount;
// Walks the scopes in use: a song's tracks, then the master, returns and groups.
inline constexpr int nextScope(int scope, int tracks) { return ++scope == tracks ? kMasterScope : scope; }
// The same walk as positions 0..scopeSlots-1, for lists and cycling.
inline constexpr int scopeSlots(int tracks) { return tracks + kScopeCount - kMasterScope; }
inline constexpr int scopeAt(int slot, int tracks) { return slot < tracks ? slot : slot - tracks + kMasterScope; }
inline constexpr int scopeSlot(int scope, int tracks) { return scope < kMaxTracks ? scope : scope - kMasterScope + tracks; }
inline constexpr int stepScope(int scope, int by, int tracks) {
  const int n = scopeSlots(tracks);
  return scopeAt(((scopeSlot(scope, tracks) + by) % n + n) % n, tracks);
}
inline constexpr bool isTrack(int scope) { return scope >= 0 && scope < kMaxTracks; }
inline constexpr bool isGroup(int scope) { return scope >= kFirstGroup && scope < kScopeCount; }
inline constexpr bool isReturn(int scope) { return scope == kDelayScope || scope == kReverbScope; }
inline constexpr bool canSolo(int scope) { return (scope >= 0 && scope < kMaxTracks) || isGroup(scope); }

enum class Curve : uint8_t {
  Linear,  // value = min + n * (max - min)
  Log,     // frequencies, Q: equal steps per octave
  Fader,   // dB = 6 + 40 log10(n), so gain = 2 n²; n = 0 is −∞
  Toggle,  // 0 or 1
  Choice,  // integer 0 … max
};

enum class Unit : uint8_t {
  None, Db, Hz, Pan, Percent, Semitones,
  Offset,  // signed integer: "+12", "0"
  Ms,      // a time held in milliseconds: "420 ms", "1.20 s"
  Note,    // a MIDI note: "C1" (60 = C3, as on the OXI)
  Cents,   // "+12 ct"
  Ratio,   // "3.0:1"
  Track,   // a track's number: "track 12"
};

struct ParamInfo {
  const char* key;    // "eq.b1.gain" — stable, used in files
  const char* label;  // "Bell 1 gain"
  float min;
  float max;
  float def;
  Curve curve;
  Unit unit;
  float fineStep;    // per ← → press: value units (Linear/Choice), normalized (Log/Fader)
  float coarseStep;  // with Shift
  const char* const* choices = nullptr;  // labels for Choice
  const char* maxLabel = nullptr;        // shown instead of the value at max ("full")
  const char* minLabel = nullptr;        // …and at min ("off")
};

// ---- mixer parameters (every scope has the strip; sends are used by tracks, and
// the delay return's Send B feeds the reverb) ----
enum MixerParam : uint8_t {
  kFader, kPan, kMute, kSolo,
  kEqBypass,
  kHpOn, kHpFreq, kHpSlope,
  kLsOn, kLsFreq, kLsGain, kLsQ,
  kB1On, kB1Freq, kB1Gain, kB1Q,
  kB2On, kB2Freq, kB2Gain, kB2Q,
  kHsOn, kHsFreq, kHsGain, kHsQ,
  kLpOn, kLpFreq,
  kSendA, kSendB, kSendPre,
  kTrim, kWidth, kBassMono, kBassHz, kPolarity,
  kDuckSource, kDuckThreshold, kDuckDepth, kDuckAttack, kDuckRelease,
  kOutput,  // instrument tracks only. 0 direct, 1..4 stereo groups
  kLimitCeiling, kLimitRelease,
  kMixerParamCount
};

// Insert slots (HANDOFF §7.2): three per scope, numbered from 64. Each slot
// has an on/bypass switch (index 0) and up to 19 parameters of its effect.
inline constexpr uint16_t kInsertBase = 64;
inline constexpr int kInsertSlots = 3;
inline constexpr int kInsertStride = 20;
// Engine parameters are numbered from 128. A drum kit has 16 pads × 20 parameters.
inline constexpr uint16_t kEngineParamBase = 128;
inline constexpr int kMaxEngineParams = 320;

// Modulation (DECISIONS D-58): on each track, two LFOs, two envelopes and
// eight routes, numbered from kModBase. A route's source and depth are values
// like any other (saved, undone, CC-learnable); its target is part of the
// track (Session's TrackState::modTargets).
inline constexpr uint16_t kModBase = kEngineParamBase + kMaxEngineParams;  // 448
inline constexpr int kLfos = 2, kModEnvs = 2, kModRoutes = 8;
enum LfoParam : uint8_t { kLfoShape, kLfoRate, kLfoSync, kLfoDivision, kLfoRestart, kLfoPhase, kLfoParamCount };
enum ModEnvParam : uint8_t { kMEnvAttack, kMEnvHold, kMEnvDecay, kMEnvSustain, kMEnvRelease, kMEnvTrigger, kModEnvParamCount };
enum RouteParam : uint8_t { kRouteSource, kRouteDepth, kRouteParamCount };
// Keep the original modulation indices stable. The three channel-wide
// performance controls follow route 8 and work with any instrument.
enum ExpressionParam : uint8_t { kMidiBend, kMidiWheel, kMidiPressure, kExpressionCount };
inline constexpr int kExpressionOffset = kLfos * kLfoParamCount + kModEnvs * kModEnvParamCount + kModRoutes * kRouteParamCount;
inline constexpr int kMidiOutSlots = 8;
inline constexpr int kModParamCount = kExpressionOffset + kExpressionCount + kMidiOutSlots;
inline constexpr int kExpressionBase = kModBase + kExpressionOffset;
inline constexpr int kMidiOutBase = kExpressionBase + kExpressionCount;
inline constexpr int kModRange = 64;  // room kept for more
static_assert(kModParamCount <= kModRange);
enum LfoShape : uint8_t { kLfoSine, kLfoTriangle, kLfoSawUp, kLfoSawDown, kLfoSquare, kLfoSampleHold, kLfoSmooth, kLfoShapeCount };
enum LfoRestart : uint8_t { kRestartFree, kRestartNote, kRestartBar };
// What a route reads. LFOs and the random source are bipolar (−1…1); the rest 0…1.
enum ModSource : uint8_t { kSrcNone, kSrcLfo1, kSrcLfo2, kSrcEnv1, kSrcEnv2, kSrcVelocity, kSrcModWheel, kSrcAftertouch, kSrcKey,
                           kSrcRandom, kModSourceCount };
const char* modSourceName(int source);
bool modSourceBipolar(int source);

struct ParamRef {
  uint16_t scope = 0;  // a track (0 = track 1), kMasterScope, kDelayScope, kReverbScope or a group
  uint16_t index = 0;  // MixerParam, an insert parameter, or kEngineParamBase + engine param
  bool operator==(const ParamRef&) const = default;
  bool isEngine() const { return index >= kEngineParamBase && index < kModBase; }
  bool isMod() const { return index >= kModBase && index < kModBase + kModRange; }
  bool isExpression() const { return index >= kExpressionBase && index < kExpressionBase + kExpressionCount; }
  bool isMidiOutput() const { return index >= kMidiOutBase && index < kMidiOutBase + kMidiOutSlots; }
  bool isInsert() const { return index >= kInsertBase && index < kInsertBase + kInsertSlots * kInsertStride; }
  int slot() const { return (index - kInsertBase) / kInsertStride; }       // for isInsert()
  int slotIndex() const { return (index - kInsertBase) % kInsertStride; }  // 0 = on, then the effect's
};

// Insert slot `slot`'s on switch, and its effect's parameter `index`.
constexpr ParamRef insertOnRef(int scope, int slot) {
  return {static_cast<uint16_t>(scope), static_cast<uint16_t>(kInsertBase + slot * kInsertStride)};
}
constexpr ParamRef insertParamRef(int scope, int slot, int index) {
  return {static_cast<uint16_t>(scope), static_cast<uint16_t>(kInsertBase + slot * kInsertStride + 1 + index)};
}
// The on/bypass switch every slot has.
const ParamInfo& insertOnInfo();
// "Track 3", "Master", "Delay return"; "track3", "master", "delay" in keys.
// "12" → 12; 0 for anything that isn't a track's number.
constexpr int trackNumber(std::string_view digits) {
  int n = 0;
  if (digits.empty() || digits.size() > 3 || digits[0] == '0') return 0;
  for (char c : digits) {
    if (c < '0' || c > '9') return 0;
    n = n * 10 + (c - '0');
  }
  return n <= kMaxTracks ? n : 0;
}
std::string scopeLabel(int scope);
std::string scopeKey(int scope);

// Modulation parameters of track t.
constexpr ParamRef midiOutputRef(int track,int slot) {
  return {static_cast<uint16_t>(track),static_cast<uint16_t>(kMidiOutBase+slot)};
}
constexpr ParamRef expressionRef(int track, int p) {
  return {static_cast<uint16_t>(track), static_cast<uint16_t>(kExpressionBase + p)};
}
constexpr ParamRef lfoRef(int track, int lfo, int p) {
  return {static_cast<uint16_t>(track), static_cast<uint16_t>(kModBase + lfo * kLfoParamCount + p)};
}
constexpr ParamRef modEnvRef(int track, int env, int p) {
  return {static_cast<uint16_t>(track), static_cast<uint16_t>(kModBase + kLfos * kLfoParamCount + env * kModEnvParamCount + p)};
}
constexpr ParamRef routeRef(int track, int route, int p) {
  return {static_cast<uint16_t>(track),
          static_cast<uint16_t>(kModBase + kLfos * kLfoParamCount + kModEnvs * kModEnvParamCount + route * kRouteParamCount + p)};
}
// The modulation table (indices are ParamRef::index − kModBase): "lfo1.rate", "env2.decay", "mod3.depth".
std::span<const ParamInfo> modParams();
// Synced LFO periods (Choice values of kLfoDivision), in quarter notes.
double lfoDivisionBeats(int division);

// Engine parameter `index` (into the engine's table) of track t.
constexpr ParamRef engineParamRef(int track, int index) {
  return {static_cast<uint16_t>(track), static_cast<uint16_t>(kEngineParamBase + index)};
}

std::span<const ParamInfo> mixerParams();
const ParamInfo& mixerParam(MixerParam p);

// Normalized 0…1 ↔ value.
float toNormalized(const ParamInfo& info, float value);
float fromNormalized(const ParamInfo& info, float normalized);
float clampValue(const ParamInfo& info, float value);
// One ← → step (direction ±1), with Shift for coarse.
float stepValue(const ParamInfo& info, float value, int direction, bool coarse);
// "−6.0 dB", "L25", "2.50 kHz", "on"
std::string formatValue(const ParamInfo& info, float value);
// "C1", "D#2": 60 is C3, as on the OXI and Yamaha gear.
std::string noteName(int note);

// Fader dB ↔ linear gain. Values at or below kFaderMinDb mean silence.
inline constexpr float kFaderMinDb = -96.0f;
float faderGain(float db);

// "track3.fader" / "master.fader" / "track3.fm.poly" / "track3.fx1.ratio". The
// engine key prefix is passed in because engine tables live with the engines.
std::string paramKey(ParamRef ref, const ParamInfo& info, std::string_view enginePrefix = {});

}  // namespace ion
