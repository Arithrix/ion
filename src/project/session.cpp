#include "project/session.h"
#include "project/track_layout.h"
#include "library/multisample.h"
#include "library/drum_sounds.h"
#include "project/document.h"
#include "project/changes.h"
#include "project/guard.h"
#include "project/proposal.h"

#include <algorithm>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <limits>
#include <sstream>
#include <thread>
#include <tuple>
#include <utility>

#include <nlohmann/json.hpp>

#define TOML_EXCEPTIONS 0
#include <toml.hpp>

#include "core/staged_file.h"
#include "core/text.h"
#include "core/version.h"
#include "engine/drum/drum_engine.h"
#include "engine/envelope_params.h"
#include "engine/fm/fm_engine.h"
#include "engine/acid/acid_engine.h"
#include "engine/chip/chip_engine.h"
#include "engine/plaits/plaits_engine.h"
#include "engine/sampler/sampler_engine.h"

namespace ion {
namespace {
// How a new project's master compressor waits, switched off.
constexpr std::pair<int, float> kMasterCompressor[] = {
    {Compressor::kThreshold, -12.f}, {Compressor::kRatio, 2.f}, {Compressor::kAttack, 10.f}, {Compressor::kRelease, 200.f}};
}  // namespace

bool Session::insertUnused(int scope, int slot) const {
  const auto type = insert(scope, slot);
  if (type == EffectType::None || param(insertOnRef(scope, slot)) >= 0.5f) return false;
  const auto params = effectParams(type);
  for (std::size_t i = 0; i < params.size(); ++i) {
    float start = params[i].def;
    if (scope == kMasterScope && slot == 0 && type == EffectType::Compressor)
      for (const auto& [index, value] : kMasterCompressor)
        if (index == static_cast<int>(i)) start = value;
    if (param(insertParamRef(scope, slot, static_cast<int>(i))) != start) return false;
  }
  return true;
}

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string toHex(const uint8_t* data, std::size_t n) {
  static const char* digits = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2);
  for (std::size_t i = 0; i < n; ++i) {
    s += digits[data[i] >> 4];
    s += digits[data[i] & 15];
  }
  return s;
}

bool fromHex(const std::string& s, uint8_t* out, std::size_t n) {
  if (s.size() != n * 2) return false;
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < n; ++i) {
    const int hi = nibble(s[2 * i]), lo = nibble(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = static_cast<uint8_t>(hi << 4 | lo);
  }
  return true;
}

std::string nowIso() {
  const std::time_t t = std::time(nullptr);
  char buf[32];
  std::tm local{};
  localtime_r(&t, &local);
  std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &local);
  return buf;
}

// A new track listens on the MIDI channel of its number, while there are any.
int freshChannel(int t) { return t < 16 ? t : -1; }
ParamRef mixerRef(int scope, int index) { return {static_cast<uint16_t>(scope), static_cast<uint8_t>(index)}; }
ParamRef engineRef(int track, int index) {
  return {static_cast<uint16_t>(track), static_cast<uint16_t>(kEngineParamBase + index)};
}

// Brings an older project file up to kProjectFormat. Each bump adds a step.
//   1 → 2: FM macros and the program list were added. Both are optional
//          fields with defaults, so a format-1 file reads as it is.
//   2 → 3: drum tracks (pads, kit name). Older files have none: nothing to do.
//   3 → 4: inserts, sends, returns; the master's whole strip. Older files keep
//          the defaults (no inserts, sends off, the glue compressor out), and
//          the master's "fader" is still read.
//   4 → 5: sampler tracks (nothing to convert), and the uniform envelope
//          (D-50): drum pads' "vel.level" is now "vel.amp"; hold "full" moved
//          from 5000 to 10000; a gate pad's decay is now its release. FM's
//          Attack and Release macros are gone (their values and CCs drop).
//   5 → 6: the Rec setup ("rec"), optional: older files get the defaults.
//   6 → 7: Plaits tracks ("plaits", with its patch list). Nothing to convert.
//   7 → 8: each track's modulation ("mod"), optional: older tracks keep the defaults, routed nowhere.
//   8 → 9: ACID tracks and Drive inserts. Nothing to convert; the bump stops
//          0.8 from opening a file it would load with those tracks and slots empty.
//   9 → 10: CHIP tracks; nothing to convert (the same reason as 9).
//   10 → 11: Studio. The song, group strips, mix versions and additional
//             strip controls load with neutral defaults for earlier files.
// A drum pad's settings from before the uniform envelope (0.3, 0.4), in place.
// `prefix` is "padN." in a project, "" in a kit.
void upgradePadParams(json& params, const std::string& prefix) {
  if (!params.is_object()) return;
  auto rename = [&](const std::string& from, const std::string& to) {
    if (!params.contains(prefix + from)) return;
    params[prefix + to] = params[prefix + from];
    params.erase(prefix + from);
  };
  rename("vel.level", "vel.amp");
  rename("hold", "amp.hold");
  rename("decay", "amp.decay");
  const std::string hold = prefix + "amp.hold", decay = prefix + "amp.decay", mode = prefix + "mode";
  if (params.contains(hold) && params[hold].is_number() && params[hold].get<float>() >= 5000.0f) params[hold] = kEnvFull;
  if (params.contains(mode) && params[mode].is_number() && params[mode].get<float>() >= 0.5f) {
    // Gate used to hold while the key was down and decay from note-off.
    params[prefix + "amp.release"] = params.contains(decay) ? params[decay] : json(500.0);
    params[hold] = kEnvFull;
  }
}

bool migrate(json& j, std::string& error) {
  if (!j.contains("format") || !j["format"].is_number_integer()) {
    error = "not an ion project (no \"format\")";
    return false;
  }
  if (j["format"].get<double>() < 1 || j["format"].get<double>() > std::numeric_limits<int>::max()) {
    error = "invalid project format number";
    return false;
  }
  const int format = j["format"].get<int>();
  if (format > kProjectFormat) {
    error = "saved by a newer ion (format " + std::to_string(format) + "); this version reads format " +
            std::to_string(kProjectFormat);
    return false;
  }
  // 11 already had today's fields: only the number of tracks was fixed.
  if (format == 11) j["format"] = kProjectFormat;
  if (format < 1) {
    error = "unknown project format " + std::to_string(format);
    return false;
  }
  if (format < 5) {
    if (j.contains("tracks") && j["tracks"].is_array())
      for (json& jt : j["tracks"])
        if (jt.value("engine", std::string()) == "drum" && jt.contains("drum") && jt["drum"].contains("params"))
          for (int pad = 1; pad <= DrumEngine::kPads; ++pad) upgradePadParams(jt["drum"]["params"], "pad" + std::to_string(pad) + ".");
    if (j.contains("cc") && j["cc"].is_array())
      for (json& jc : j["cc"]) {
        std::string target = jc.value("target", std::string());
        const auto at = target.find(".vel.level");
        if (at != std::string::npos && target.find(".drum.pad") != std::string::npos) jc["target"] = target.replace(at, 10, ".vel.amp");
      }
  }
  return true;
}

}  // namespace

std::unique_ptr<Engine> createEngine(EngineType type) {
  switch (type) {
    case EngineType::Fm: return std::make_unique<FmEngine>();
    case EngineType::Drum: return std::make_unique<DrumEngine>();
    case EngineType::Sampler: return std::make_unique<SamplerEngine>();
    case EngineType::Plaits: return std::make_unique<PlaitsEngine>();
    case EngineType::Acid: return std::make_unique<AcidEngine>();
    case EngineType::Chip: return std::make_unique<ChipEngine>();
    default: return nullptr;
  }
}

Session::Session(Module& module, Paths paths, Config& config)
    : module_(module), paths_(std::move(paths)), config_(config), loader_(std::make_unique<SampleLoader>()) {
  for (int t = 0; t < kMaxTracks; ++t) tracks_[static_cast<std::size_t>(t)].channel = freshChannel(t);
  inserts_[kDelayScope][0] = EffectType::Delay;
  inserts_[kReverbScope][0] = EffectType::Reverb;
  defaultValues();
  lastStore_ = values_;
  saved_ = autosaved_ = values_;
  clearHistory();
  Command c;
  c.type = Command::Type::SetTiming;
  c.value = config_.timing == MidiTiming::Immediate ? 1.0f : 0.0f;
  send(c);
}

Session::~Session() {
  if (take_) module_.keepTake(std::move(take_));
}

void Session::defaultValues() {
  std::fill(values_.begin(), values_.end(), 0.0f);
  for (int s = 0; s < ParamStore::kScopes; ++s)
    for (int i = 0; i < kMixerParamCount; ++i)
      values_[static_cast<std::size_t>(ParamStore::index(mixerRef(s, i)))] = mixerParams()[static_cast<std::size_t>(i)].def;
  for (int t = 0; t < kMaxTracks; ++t)
    for (int i = 0; i < kModParamCount; ++i)
      values_[static_cast<std::size_t>(ParamStore::index({static_cast<uint16_t>(t), static_cast<uint16_t>(kModBase + i)}))] =
          modParams()[static_cast<std::size_t>(i)].def;
  // The returns' own effects (the Module makes them at these defaults).
  for (int scope : {kDelayScope, kReverbScope}) {
    values_[static_cast<std::size_t>(ParamStore::index(insertOnRef(scope, 0)))] = 1;
    const auto table = effectParams(inserts_[static_cast<std::size_t>(scope)][0]);
    for (std::size_t i = 0; i < table.size(); ++i)
      values_[static_cast<std::size_t>(ParamStore::index(insertParamRef(scope, 0, static_cast<int>(i))))] = table[i].def;
  }
}

// ---- effects ---------------------------------------------------------------------------

namespace {
// Numeric indices are private to each engine and effect. When a device is
// replaced the new index may exist but control something unrelated.
void detachControls(Session& s, int scope, int slot = -1) {
  auto matches = [=](ParamRef ref) {
    return ref.scope == scope && (slot < 0 ? ref.isEngine() : ref.isInsert() && ref.slot() == slot);
  };
  if (s.learning() && matches(*s.learning())) s.cancelLearn();
  for (const auto& entry : s.ccMappings())
    if (matches(entry.mapping.target)) s.removeMapping(entry.slot);
}
}  // namespace

bool Session::insertFixed(int scope, int slot) const { return isReturn(scope) && slot == 0; }

EffectType Session::insert(int scope, int slot) const {
  if (scope < 0 || scope >= kScopeCount || slot < 0 || slot >= kInsertSlots) return EffectType::None;
  return inserts_[static_cast<std::size_t>(scope)][static_cast<std::size_t>(slot)];
}

void Session::setInsert(int scope, int slot, EffectType type) {
  if (scope < 0 || scope >= kScopeCount || slot < 0 || slot >= kInsertSlots || insertFixed(scope, slot)) return;
  const auto was = insert(scope, slot);
  if (was != type && was != EffectType::None)
    bypassDeviceAutomation(scopeKey(scope) + ".fx" + std::to_string(slot + 1) + ".");
  installInsert(scope, slot, type);
}

// A move or document restore already carries the matching target keys.
void Session::installInsert(int scope, int slot, EffectType type) {
  timelineDirty_ = true;
  if (scope < 0 || scope >= kScopeCount || slot < 0 || slot >= kInsertSlots || insertFixed(scope, slot)) return;
  stopMixPreview();
  editLabel(scopeLabel(scope) + " · insert " + std::to_string(slot + 1) + ": " + (type == EffectType::None ? "empty" : effectLabel(type)));
  if (insert(scope, slot) != type) detachControls(*this, scope, slot);
  if (scope < kMaxTracks) dropModTargets(scope, false, slot);
  inserts_[static_cast<std::size_t>(scope)][static_cast<std::size_t>(slot)] = type;
  Command c;
  c.type = Command::Type::SetInsert;
  c.scope = static_cast<uint16_t>(scope);
  c.slot = slot;
  c.effect = createEffect(type).release();
  send(c);
  // The Module resets the slot to the effect's defaults, switched in.
  for (int i = 0; i < kInsertStride; ++i)
    values_[static_cast<std::size_t>(ParamStore::index({static_cast<uint16_t>(scope), static_cast<uint16_t>(kInsertBase + slot * kInsertStride + i)}))] = 0;
  values_[static_cast<std::size_t>(ParamStore::index(insertOnRef(scope, slot)))] = 1;
  const auto table = effectParams(type);
  for (std::size_t i = 0; i < table.size(); ++i)
    values_[static_cast<std::size_t>(ParamStore::index(insertParamRef(scope, slot, static_cast<int>(i))))] = table[i].def;
  markDirty();
}

void Session::moveInsert(int scope, int slot, int delta) {
  if (scope < 0 || scope >= kScopeCount || slot < 0 || slot >= kInsertSlots || !delta ||
      delta <= -kInsertSlots || delta >= kInsertSlots)
    return;
  const int to = slot + delta;
  if (to < 0 || to >= kInsertSlots || insertFixed(scope, slot) || insertFixed(scope, to)) return;
  auto settings = [&](int sl) {
    std::array<float, kInsertStride> v{};
    for (int i = 0; i < kInsertStride; ++i) v[static_cast<std::size_t>(i)] = param({static_cast<uint16_t>(scope), static_cast<uint16_t>(kInsertBase + sl * kInsertStride + i)});
    return v;
  };
  const EffectType a = insert(scope, slot), b = insert(scope, to);
  editLabel(scopeLabel(scope) + " · move insert " + std::to_string(slot + 1) + " → " + std::to_string(to + 1));
  const auto va = settings(slot), vb = settings(to);
  auto place = [&](int sl, EffectType type, const std::array<float, kInsertStride>& v) {
    installInsert(scope, sl, type);
    if (type == EffectType::None) return;
    for (int i = 0; i < kInsertStride; ++i) {
      const ParamRef ref{static_cast<uint16_t>(scope), static_cast<uint16_t>(kInsertBase + sl * kInsertStride + i)};
      if (paramInfo(ref) && param(ref) != v[static_cast<std::size_t>(i)]) setParam(ref, v[static_cast<std::size_t>(i)]);
    }
  };
  // Routes onto either slot follow their effect.
  std::array<int16_t, kModRoutes> targets{};
  if (scope < kMaxTracks) targets = tracks_[static_cast<std::size_t>(scope)].modTargets;
  const auto mappings = cc_;
  auto moving = [=](ParamRef ref) {
    return ref.scope == scope && ref.isInsert() && (ref.slot() == slot || ref.slot() == to);
  };
  if (learning_ && moving(*learning_)) cancelLearn();
  place(to, a, va);
  place(slot, b, vb);
  if (scope < kMaxTracks)
    for (int r = 0; r < kModRoutes; ++r) {
      const int16_t was = targets[static_cast<std::size_t>(r)];
      if (was < kInsertBase || was >= kInsertBase + kInsertSlots * kInsertStride) continue;
      const int from = (was - kInsertBase) / kInsertStride;
      if (from != slot && from != to) continue;
      const int16_t now = static_cast<int16_t>(was + (from == slot ? to - slot : slot - to) * kInsertStride);
      tracks_[static_cast<std::size_t>(scope)].modTargets[static_cast<std::size_t>(r)] = now;
      sendModTarget(scope, r);
    }

  for (int i = 0; i < kMaxCcMappings; ++i) {
    auto entry = mappings[static_cast<std::size_t>(i)];
    if (!entry.used || !moving(entry.target)) continue;
    const int dest = entry.target.slot() == slot ? to : slot;
    entry.target.index = static_cast<uint16_t>(insertOnRef(scope, dest).index + entry.target.slotIndex());
    cc_[static_cast<std::size_t>(i)] = entry;
    Command c;
    c.type = Command::Type::SetCcMapping;
    c.slot = i;
    c.mapping = entry;
    send(c);
  }

  // Rename both prefixes in one pass so even disabled lanes, shared keys
  // such as 'on', and pattern overrides keep addressing the same device.
  const auto prefix = scopeKey(scope) + ".fx";
  const auto first = prefix + std::to_string(slot + 1) + ".";
  const auto second = prefix + std::to_string(to + 1) + ".";
  std::shared_ptr<Song> changed;
  auto retarget = [&](const std::vector<Lane>& lanes, int pattern) {
    for (std::size_t i = 0; i < lanes.size(); ++i) {
      const auto& key = lanes[i].target;
      if (!key.starts_with(first) && !key.starts_with(second)) continue;
      if (!changed) changed = std::make_shared<Song>(*song_);
      auto& dest = pattern < 0 ? changed->lanes : changed->patterns[static_cast<std::size_t>(pattern)].lanes;
      dest[i].target = (key.starts_with(first) ? second : first) + key.substr(first.size());
    }
  };
  retarget(song_->lanes, -1);
  for (std::size_t i = 0; i < song_->patterns.size(); ++i)
    retarget(song_->patterns[i].lanes, static_cast<int>(i));
  if (changed) song_ = std::move(changed);
  swapMixInserts(scope, slot, to);
}

void Session::send(const Command& c) {
  // The audio thread drains the queue every 1.3 ms; wait briefly rather than drop.
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (module_.pushCommand(c)) return;
    if (background_) {
      module_.drainCommands();  // ion-song has no audio worker
      continue;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (c.type == Command::Type::SetTimeline) delete c.timeline;
  if (c.type == Command::Type::MixPreview) delete c.mix;
  if (c.type == Command::Type::SoundPreview) delete c.sound;
  if (c.type == Command::Type::SetInsert) delete c.effect;
  if (c.type == Command::Type::SetEngine) delete c.engine;
  if (c.type == Command::Type::SetPrograms) delete c.programs;
  if (c.type == Command::Type::SetPlaitsBank) delete c.plaitsBank;
  if (c.type == Command::Type::MidiRouting) delete c.midiRouting;
  if (c.type == Command::Type::SetSample || c.type == Command::Type::Preview) unpin(c.sample);
  message_ = "audio engine not responding: an edit was lost";
}

void Session::setValue(ParamRef ref, float value) {
  const auto i = static_cast<std::size_t>(ParamStore::index(ref));
  values_[i] = value;
  lastStore_[i] = std::numeric_limits<float>::quiet_NaN();
  Command c;
  c.type = Command::Type::SetParam;
  c.param = ref;
  c.value = value;
  send(c);
}

// ---- tracks -------------------------------------------------------------------

void Session::auditionSound(std::unique_ptr<SoundPreview> sound) {
  Command c;
  c.type = Command::Type::SoundPreview;
  c.sound = sound.release();
  send(c);
}

void Session::setEngine(int t, EngineType type) {
  if (t < 0 || t >= kMaxTracks) return;
  const auto was = track(t).engine;
  if (was != type && was != EngineType::None)
    bypassDeviceAutomation(scopeKey(t) + "." + engineKey(was) + ".");
  installEngine(t, type);
}

void Session::installEngine(int t, EngineType type) {
  timelineDirty_ = true;
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  editLabel("Track " + std::to_string(t + 1) + " · " + (type == EngineType::None ? std::string("cleared") : std::string("engine ") + engineLabel(type)));
  Command c;
  c.type = Command::Type::SetEngine;
  c.track = static_cast<uint16_t>(t);
  c.engine = createEngine(type).release();
  if (!c.engine) type = EngineType::None;
  if (tr.engine != type) detachControls(*this, t);
  send(c);
  tr.engine = type;
  // A new engine starts at its defaults (the Module resets them on hand-over).
  for (int i = 0; i < kMaxEngineParams; ++i) values_[static_cast<std::size_t>(ParamStore::index(engineRef(t, i)))] = 0.0f;
  const auto table = engineParams(type);
  for (std::size_t i = 0; i < table.size(); ++i)
    values_[static_cast<std::size_t>(ParamStore::index(engineRef(t, static_cast<int>(i))))] = table[i].def;
  if (type == EngineType::Fm && tr.hasVoice) {
    Command v;
    v.type = Command::Type::LoadVoice;
    v.track = static_cast<uint16_t>(t);
    v.voice = tr.voice;
    send(v);
  }
  if (type != EngineType::Fm) {
    tr.hasVoice = false;
    tr.voiceSource.clear();
    tr.libraryId = 0;
  }
  if (type == EngineType::Plaits) sendPlaitsBank(t);
  else tr.plaitsPatches.clear();
  dropModTargets(t, true, -1);  // the old engine's values are gone
  // The new engine has empty pads: load the track's samples onto it (or, for
  // another engine, forget them).
  padLoads_[static_cast<std::size_t>(t)] = {};
  if (type != EngineType::Sampler)
    for (PadState& pad : tr.pads) pad.root = -1;
  if (type == EngineType::Drum) {
    for (int pad = 0; pad < DrumEngine::kPads; ++pad) requestPad(t, pad);
  } else if (type == EngineType::Sampler) {
    // One sample (pad 0 here), or zones.
    if (tr.pads[0].root < 0)
      for (int pad = 1; pad < DrumEngine::kPads; ++pad) tr.pads[static_cast<std::size_t>(pad)] = {};
    tr.kit.clear();
    for (int pad = 0; pad < DrumEngine::kPads; ++pad)
      if (pad == 0 || !tr.pads[static_cast<std::size_t>(pad)].sample.empty()) requestPad(t, pad);
  } else {
    tr.pads = {};
    tr.kit.clear();
  }
  markDirty();
}

void Session::setVoice(int t, const syx::Voice& voice, const std::string& source) {
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  editLabel("Track " + std::to_string(t + 1) + " · patch " + syx::name(voice));
  tr.hasVoice = true;
  tr.voice = syx::normalize(voice);
  tr.voiceSource = source;
  linkLibrary(tr);
  loadedAt_[static_cast<std::size_t>(t)] = std::chrono::steady_clock::now();
  if (tr.engine == EngineType::Fm) {
    Command c;
    c.type = Command::Type::LoadVoice;
    c.track = static_cast<uint16_t>(t);
    c.voice = voice;
    send(c);
  }
  markDirty();
}

void Session::setChannel(int t, int channel) {
  channel = std::clamp(channel, -1, 15);
  editLabel("Track " + std::to_string(t + 1) + (channel < 0 ? " · no MIDI channel" : " · channel " + std::to_string(channel + 1)));
  tracks_[static_cast<std::size_t>(t)].channel = channel;
  Command c;
  c.type = Command::Type::SetChannel;
  c.track = static_cast<uint16_t>(t);
  c.value = static_cast<float>(channel);
  send(c);
  markDirty();
}

// ---- parameters ----------------------------------------------------------------

const ParamInfo* Session::paramInfo(ParamRef ref) const {
  if (ref.scope >= ParamStore::kScopes) return nullptr;
  if (ref.isInsert()) {
    const EffectType type = inserts_[ref.scope][static_cast<std::size_t>(ref.slot())];
    if (type == EffectType::None) return nullptr;
    if (ref.slotIndex() == 0) return &insertOnInfo();
    const auto table = effectParams(type);
    const std::size_t i = static_cast<std::size_t>(ref.slotIndex() - 1);
    return i < table.size() ? &table[i] : nullptr;
  }
  if (ref.isMod()) {
    const std::size_t i = ref.index - kModBase;
    return ref.scope < kMaxTracks && i < static_cast<std::size_t>(kModParamCount) ? &modParams()[i] : nullptr;
  }
  if (ref.index == kOutput && ref.scope >= kMaxTracks) return nullptr;
  if (ref.index >= kLimitCeiling && ref.index < kMixerParamCount && ref.scope != kMasterScope) return nullptr;
  if (!ref.isEngine()) return ref.index < kMixerParamCount ? &mixerParams()[ref.index] : nullptr;
  if (ref.scope >= kMaxTracks) return nullptr;
  const auto table = engineParams(tracks_[ref.scope].engine);
  const std::size_t i = ref.index - kEngineParamBase;
  return i < table.size() ? &table[i] : nullptr;
}

void Session::setParam(ParamRef ref, float value) {
  const ParamInfo* pi = paramInfo(ref);
  if (!pi) return;
  setValue(ref, clampValue(*pi, value));
}

void Session::nudgeParam(ParamRef ref, int direction, bool coarse) {
  const ParamInfo* pi = paramInfo(ref);
  if (!pi) return;
  setValue(ref, stepValue(*pi, param(ref), direction, coarse));
}

std::string Session::paramLabel(ParamRef ref) const {
  const ParamInfo* pi = paramInfo(ref);
  std::string s = scopeLabel(ref.scope) + " · ";
  if (ref.isInsert()) {
    s += std::string(effectLabel(inserts_[ref.scope][static_cast<std::size_t>(ref.slot())])) + " " +
         std::to_string(ref.slot() + 1) + " ";
  }
  if (ref.isEngine() && ref.scope < kMaxTracks) {
    s += engineLabel(tracks_[ref.scope].engine);
    s += ' ';
  }
  if ((ref.isExpression() || ref.isMidiOutput()) && pi) return s + "MIDI " + pi->label;
  if (ref.isMod()) {
    // "LFO 1 rate", "Env 2 decay", "Mod 3 depth"
    const int i = ref.index - kModBase;
    if (i < kLfos * kLfoParamCount) s += "LFO " + std::to_string(i / kLfoParamCount + 1) + " ";
    else if (i < kLfos * kLfoParamCount + kModEnvs * kModEnvParamCount)
      s += "Env " + std::to_string((i - kLfos * kLfoParamCount) / kModEnvParamCount + 1) + " ";
    else s += "Mod " + std::to_string((i - kLfos * kLfoParamCount - kModEnvs * kModEnvParamCount) / kRouteParamCount + 1) + " ";
    if (pi) {
      std::string l = pi->label;
      l[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(l[0])));
      return s + l;
    }
  }
  s += pi ? pi->label : "?";
  return s;
}

std::string Session::paramKey(ParamRef ref) const {
  const ParamInfo* pi = paramInfo(ref);
  if (!pi) return {};
  const char* prefix = ref.isEngine() && ref.scope < kMaxTracks ? engineKey(tracks_[ref.scope].engine) : "";
  return ion::paramKey(ref, *pi, prefix);
}

std::optional<ParamRef> Session::parseParamKey(const std::string& key) const {
  int scope = -1;
  std::string rest;
  for (int named = kMasterScope; named < kScopeCount; ++named) {
    const std::string prefix = scopeKey(named) + ".";
    if (key.rfind(prefix, 0) == 0) {
      scope = named;
      rest = key.substr(prefix.size());
    }
  }
  if (scope >= 0) {
  } else if (key.rfind("track", 0) == 0) {
    const auto dot = key.find('.');
    if (dot == std::string::npos) return std::nullopt;
    scope = trackNumber(std::string_view(key).substr(5, dot - 5)) - 1;
    if (scope < 0 || scope >= trackCount()) return std::nullopt;
    rest = key.substr(dot + 1);
  } else {
    return std::nullopt;
  }
  for (int i = 0; i < kMixerParamCount; ++i)
    if (rest == mixerParams()[static_cast<std::size_t>(i)].key) return mixerRef(scope, i);
  if (scope < kMaxTracks)
    for (int i = 0; i < kModParamCount; ++i)
      if (rest == modParams()[static_cast<std::size_t>(i)].key)
        return ParamRef{static_cast<uint16_t>(scope), static_cast<uint16_t>(kModBase + i)};
  // "fx2.ratio", "fx1.on"
  if (rest.size() > 4 && rest.rfind("fx", 0) == 0 && rest[3] == '.' && rest[2] >= '1' && rest[2] < '1' + kInsertSlots) {
    const int slot = rest[2] - '1';
    const std::string name = rest.substr(4);
    if (name == insertOnInfo().key) return insertOnRef(scope, slot);
    const auto table = effectParams(inserts_[static_cast<std::size_t>(scope)][static_cast<std::size_t>(slot)]);
    for (std::size_t i = 0; i < table.size(); ++i)
      if (name == table[i].key) return insertParamRef(scope, slot, static_cast<int>(i));
    return std::nullopt;
  }
  if (scope < kMaxTracks) {
    const EngineType type = tracks_[static_cast<std::size_t>(scope)].engine;
    const std::string prefix = std::string(engineKey(type)) + ".";
    if (rest.rfind(prefix, 0) == 0) {
      const auto table = engineParams(type);
      for (std::size_t i = 0; i < table.size(); ++i)
        if (rest.substr(prefix.size()) == table[i].key) return engineRef(scope, static_cast<int>(i));
    }
  }
  return std::nullopt;
}

// ---- CC map ------------------------------------------------------------------------

std::vector<Session::CcEntry> Session::ccMappings() const {
  std::vector<CcEntry> out;
  for (int i = 0; i < kMaxCcMappings; ++i)
    if (cc_[static_cast<std::size_t>(i)].used) out.push_back({i, cc_[static_cast<std::size_t>(i)]});
  std::sort(out.begin(), out.end(), [](const CcEntry& a, const CcEntry& b) {
    return a.mapping.cc != b.mapping.cc ? a.mapping.cc < b.mapping.cc : a.mapping.channel < b.mapping.channel;
  });
  return out;
}

void Session::learn(ParamRef ref) {
  learning_ = ref;
  Command c;
  c.type = Command::Type::LearnCc;
  c.param = ref;
  send(c);
}

void Session::cancelLearn() {
  if (!learning_) return;
  learning_.reset();
  Command c;
  c.type = Command::Type::CancelLearn;
  send(c);
}

int Session::addMapping(uint8_t channel, uint8_t cc, ParamRef target, float lo, float hi) {
  // One control drives one parameter: drop whatever this CC or this parameter
  // was mapped to before.
  for (int i = 0; i < kMaxCcMappings; ++i) {
    const CcMapping& m = cc_[static_cast<std::size_t>(i)];
    if (m.used && ((m.cc == cc && m.channel == channel) || m.target == target)) removeMapping(i);
  }
  editLabel("CC map: cc " + std::to_string(cc) + " → " + paramLabel(target));
  for (int i = 0; i < kMaxCcMappings; ++i) {
    if (cc_[static_cast<std::size_t>(i)].used) continue;
    const CcMapping m{true, channel, cc, target, std::clamp(lo, 0.0f, 1.0f), std::clamp(hi, 0.0f, 1.0f)};
    cc_[static_cast<std::size_t>(i)] = m;
    Command c;
    c.type = Command::Type::SetCcMapping;
    c.slot = i;
    c.mapping = m;
    send(c);
    markDirty();
    return i;
  }
  return -1;
}

void Session::removeMapping(int slot) {
  if (slot < 0 || slot >= kMaxCcMappings) return;
  editLabel("CC map: remove cc " + std::to_string(cc_[static_cast<std::size_t>(slot)].cc));
  cc_[static_cast<std::size_t>(slot)] = {};
  Command c;
  c.type = Command::Type::SetCcMapping;
  c.slot = slot;
  c.mapping = {};
  send(c);
  markDirty();
}

void Session::setMappingRange(int slot, float lo, float hi) {
  if (slot < 0 || slot >= kMaxCcMappings || !cc_[static_cast<std::size_t>(slot)].used) return;
  CcMapping& m = cc_[static_cast<std::size_t>(slot)];
  editLabel("CC map: cc " + std::to_string(m.cc) + " range");
  m.lo = std::clamp(lo, 0.0f, 1.0f);
  m.hi = std::clamp(hi, 0.0f, 1.0f);
  Command c;
  c.type = Command::Type::SetCcMapping;
  c.slot = slot;
  c.mapping = m;
  send(c);
  markDirty();
}

// ---- playing -----------------------------------------------------------------------

void Session::sendMidi(const MidiMessage& m) {
  Command c;
  c.type = Command::Type::Midi;
  c.midi = m;
  send(c);
}

void Session::setTiming(MidiTiming timing) {
  config_.timing = timing;
  Command c;
  c.type = Command::Type::SetTiming;
  c.value = timing == MidiTiming::Immediate ? 1.0f : 0.0f;
  send(c);
}

void Session::panic() {
  Command c;
  c.type = Command::Type::Panic;
  send(c);
}

// ---- the FM library ---------------------------------------------------------------

bool Session::openLibrary(std::string& error) {
  library_ = FmLibrary::open(paths_.libraryFile(), error);
  if (!library_) return false;
  for (TrackState& tr : tracks_) linkLibrary(tr);
  return true;
}

void Session::linkLibrary(TrackState& tr) {
  const FmPatch* p = library_ && tr.hasVoice ? library_->findVoice(tr.voice) : nullptr;
  tr.libraryId = p ? p->id : 0;
}

void Session::loadPatch(int t, const FmPatch& patch) {
  setVoice(t, patch.voice, patch.source);
  tracks_[static_cast<std::size_t>(t)].libraryId = patch.id;
}

dx7::Macros Session::macros(int t) const {
  auto v = [&](int i) { return static_cast<int>(std::lround(param(engineRef(t, FmEngine::kFirstMacro + i)))); };
  if (tracks_[static_cast<std::size_t>(t)].engine != EngineType::Fm) return {};
  return {v(0), v(1), v(2), v(3)};
}

void Session::resetMacros(int t) {
  editLabel("Track " + std::to_string(t + 1) + " · reset macros");
  for (int i = 0; i < dx7::kMacroCount; ++i) setParam(engineRef(t, FmEngine::kFirstMacro + i), 0.0f);
}

int64_t Session::savePatchAs(int t, const std::string& name, std::string& error) {
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Fm || !tr.hasVoice) {
    error = "no FM patch on this track";
    return 0;
  }
  if (!library_) {
    error = "the library isn't open";
    return 0;
  }
  syx::Voice baked = dx7::applyMacros(tr.voice, macros(t));
  // DX7 names are 10 printable ASCII characters.
  std::string n = name.substr(0, syx::kNameLength);
  n.resize(syx::kNameLength, ' ');
  for (std::size_t i = 0; i < syx::kNameLength; ++i) {
    const auto c = static_cast<unsigned char>(n[i]);
    baked[syx::kNameOffset + i] = (c >= 32 && c <= 126) ? c : static_cast<uint8_t>(' ');
  }
  const bool existed = library_->findVoice(baked) != nullptr;
  const int64_t id = library_->addUser(baked, {}, error);
  if (!id) return 0;
  const FmPatch* p = library_->find(id);
  // The track now plays the baked voice with the macros at zero: it sounds
  // exactly the same, and "edited" goes away.
  resetMacros(t);
  if (p) loadPatch(t, *p);
  message_ = existed && p ? "already in the library as " + p->name : "saved to the library: " + syx::name(baked);
  return id;
}

bool Session::exportVoices(const std::vector<syx::Voice>& voices, const std::string& name,
                           std::vector<fs::path>& written, std::string& error) {
  if (voices.empty()) {
    error = "nothing to export";
    return false;
  }
  if (!validProjectName(name)) {
    error = "names can use letters, digits, spaces, - _ and .";
    return false;
  }
  const auto banks = syx::makeBanks(voices);
  for (std::size_t i = 0; i < banks.size(); ++i) {
    const std::string file = banks.size() == 1 ? name + ".syx" : name + " " + std::to_string(i + 1) + ".syx";
    const fs::path path = paths_.exportsDir / file;
    std::error_code ec;
    if (fs::exists(path, ec)) {
      error = "\"" + file + "\" already exists in " + paths_.exportsDir.string();
      return false;
    }
    if (!writeFileAtomic(path, std::string(banks[i].begin(), banks[i].end()), error)) return false;
    written.push_back(path);
  }
  return true;
}

// ---- program change -------------------------------------------------------------------

int Session::programIndex(const syx::Voice& voice) const {
  const uint64_t h = fmVoiceHash(syx::normalize(voice));
  for (std::size_t i = 0; i < programs_.size(); ++i)
    if (fmVoiceHash(programs_[i].voice) == h) return static_cast<int>(i);
  return -1;
}

bool Session::toggleProgram(const syx::Voice& voice, const std::string& source) {
  editLabel("program list: " + syx::name(voice));
  if (const int i = programIndex(voice); i >= 0) {
    programs_.erase(programs_.begin() + i);
  } else {
    if (static_cast<int>(programs_.size()) >= kMaxPrograms) return false;
    programs_.push_back({syx::normalize(voice), source});
  }
  sendPrograms();
  markDirty();
  return true;
}

void Session::moveProgram(int index, int delta) {
  const int to = index + delta;
  if (index < 0 || to < 0 || index >= static_cast<int>(programs_.size()) || to >= static_cast<int>(programs_.size())) return;
  editLabel("program list: move " + syx::name(programs_[static_cast<std::size_t>(index)].voice));
  std::swap(programs_[static_cast<std::size_t>(index)], programs_[static_cast<std::size_t>(to)]);
  sendPrograms();
  markDirty();
}

void Session::setProgramChange(bool on) {
  config_.programChange = on;
  sendPrograms();
}

void Session::sendPrograms() {
  Command c;
  c.type = Command::Type::SetPrograms;
  if (config_.programChange && !programs_.empty()) {
    c.programs = new ProgramTable();
    c.programs->count = static_cast<int>(programs_.size());
    for (std::size_t i = 0; i < programs_.size(); ++i) c.programs->voices[i] = programs_[i].voice;
  }
  send(c);
}

// ---- drum kits -------------------------------------------------------------------------

fs::path Session::resolveSample(const std::string& stored) const {
  if (stored.empty()) return {};
  const fs::path p = expandHome(stored);
  return p.is_absolute() || name_.empty() ? p : paths_.projectDir(name_) / p;
}

void Session::setPadSample(int t, int pad, const std::string& path) {
  if (t < 0 || t >= kMaxTracks || pad < 0 || pad >= DrumEngine::kPads) return;
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Drum && !(tr.engine == EngineType::Sampler && pad == 0)) return;
  if (!validUtf8(path)) {
    message_ = "That file's name isn't valid UTF-8. Rename it to use it in a project";
    return;
  }
  editLabel("Track " + std::to_string(t + 1) + (tr.engine == EngineType::Sampler ? std::string(" · sample") : " · pad " + std::to_string(pad + 1)) +
            (path.empty() ? std::string(" cleared") : ": " + fs::path(path).stem().string()));
  if (!tr.kit.empty() && tr.pads[static_cast<std::size_t>(pad)].sample != path)
    for (const auto& kit : kDrumKits)
      if (tr.kit == kit.name) tr.kit.clear();
  if (tr.engine == EngineType::Sampler)  // one sample in place of any zones
    for (int zone = 1; zone < DrumEngine::kPads; ++zone)
      if (!tr.pads[static_cast<std::size_t>(zone)].sample.empty()) {
        tr.pads[static_cast<std::size_t>(zone)] = {};
        requestPad(t, zone);
      }
  tr.pads[static_cast<std::size_t>(pad)] = {path, -1};
  requestPad(t, pad);
  markDirty();
}

void Session::setZones(int t, const std::vector<PadState>& zones, const std::string& name) {
  if (t < 0 || t >= kMaxTracks || zones.empty() || zones.size() > DrumEngine::kPads) return;
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Sampler) return;
  for (const auto& zone : zones)
    if (!validUtf8(zone.sample)) {
      message_ = "That file's name isn't valid UTF-8. Rename it to use it in a project";
      return;
    }
  editLabel("Track " + std::to_string(t + 1) + " · " + name + ", " + std::to_string(zones.size()) + " notes");
  for (std::size_t i = 0; i < DrumEngine::kPads; ++i) {
    const PadState next = i < zones.size() ? zones[i] : PadState{};
    if (tr.pads[i] == next) continue;
    tr.pads[i] = next;
    requestPad(t, static_cast<int>(i));
  }
  setParam(engineRef(t, SamplerEngine::kRoot), 60);
  markDirty();
}

int Session::zoneCount(int t) const {
  const TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Sampler || tr.pads[0].root < 0) return 0;
  return static_cast<int>(std::count_if(tr.pads.begin(), tr.pads.end(), [](const PadState& p) { return !p.sample.empty(); }));
}

void Session::requestPad(int t, int pad) {
  const TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  PadLoad& pl = padLoads_[static_cast<std::size_t>(t)][static_cast<std::size_t>(pad)];
  pl.tag = nextTag_++;
  pl.error.clear();
  const std::string& stored = tr.pads[static_cast<std::size_t>(pad)].sample;
  if (stored.empty()) {
    pl.loading = false;
    if (pl.sample) sendSample(t, pad, nullptr);
    pl.sample = nullptr;
    return;
  }
  if (documentOnly_) return;
  pl.loading = true;
  loader_->request(builtinDrum(stored) ? fs::path(stored) : resolveSample(stored), pl.tag);
}

void Session::sendSample(int t, int pad, const SampleLoader::Ptr& sample) {
  const EngineType type = tracks_[static_cast<std::size_t>(t)].engine;
  if (type != EngineType::Drum && type != EngineType::Sampler) return;
  pin(sample);
  Command c;
  c.type = Command::Type::SetSample;
  c.track = static_cast<uint16_t>(t);
  c.slot = pad;
  c.value = static_cast<float>(type == EngineType::Sampler ? tracks_[static_cast<std::size_t>(t)].pads[static_cast<std::size_t>(pad)].root + 1 : 0);
  c.sample = sample.get();
  send(c);
}

void Session::pin(const SampleLoader::Ptr& sample) {
  if (sample) pinned_.push_back(sample);
}

void Session::unpin(const Sample* sample) {
  if (!sample) return;
  const auto it = std::find_if(pinned_.begin(), pinned_.end(), [&](const SampleLoader::Ptr& p) { return p.get() == sample; });
  if (it != pinned_.end()) pinned_.erase(it);
}

void Session::handleLoads() {
  if (stretcher_)
    for (auto& r : stretcher_->poll())
      if (const auto it = copies_.find(r.name); it != copies_.end()) {
        it->second.sample = std::move(r.sample);
        it->second.error = std::move(r.error);
        timelineDirty_ = true;
      }
  for (SampleLoader::Result& r : loader_->poll()) {
    auto clip = std::find_if(clips_.begin(), clips_.end(), [&](const auto& it) { return it.second.tag == r.tag; });
    if (clip != clips_.end()) {
      clip->second = {r.tag, false, r.sample, r.error};
      timelineDirty_ = true;
      syncCopies();
      continue;
    }
    if (r.preview) {
      if (r.tag != previewTag_) continue;  // the cursor has moved on
      if (!r.sample) {
        previewError_ = r.error;
        continue;
      }
      recentPreviews_.push_front(r.sample);
      if (recentPreviews_.size() > 8) recentPreviews_.pop_back();
      if (previewPlay_) {
        pin(r.sample);
        Command c;
        c.type = Command::Type::Preview;
        c.sample = r.sample.get();
        c.value = faderGain(static_cast<float>(config_.previewLevelDb));
        send(c);
      }
      continue;
    }
    for (int t = 0; t < trackCount(); ++t)
      for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
        PadLoad& pl = padLoads_[static_cast<std::size_t>(t)][static_cast<std::size_t>(pad)];
        if (pl.tag != r.tag || !pl.loading) continue;
        pl.loading = false;
        pl.error = r.error;
        // A failed load silences the pad rather than leaving the old sample
        // playing under a name it no longer has.
        if (r.sample || pl.sample) sendSample(t, pad, r.sample);
        pl.sample = r.sample;
      }
  }
}

Session::PadStatus Session::padStatus(int t, int pad) const {
  const PadLoad& pl = padLoads_[static_cast<std::size_t>(t)][static_cast<std::size_t>(pad)];
  if (tracks_[static_cast<std::size_t>(t)].pads[static_cast<std::size_t>(pad)].sample.empty()) return PadStatus::Empty;
  if (pl.loading) return PadStatus::Loading;
  return pl.sample ? PadStatus::Ready : PadStatus::Failed;
}

const std::string& Session::padError(int t, int pad) const {
  return padLoads_[static_cast<std::size_t>(t)][static_cast<std::size_t>(pad)].error;
}

SampleLoader::Ptr Session::padSample(int t, int pad) const {
  return padLoads_[static_cast<std::size_t>(t)][static_cast<std::size_t>(pad)].sample;
}

std::string Session::padName(int t, int pad) const {
  const std::string& stored = tracks_[static_cast<std::size_t>(t)].pads[static_cast<std::size_t>(pad)].sample;
  if (const auto piece = builtinDrum(stored)) return drumName(*piece);
  if (const int zones = pad == 0 ? zoneCount(t) : 0) {
    const auto stem = fs::path(stored).stem().string();
    const auto note = noteInName(stem);
    return (note && !note->name.empty() ? note->name : stem) + " · " + std::to_string(zones) + " notes";
  }
  return stored.empty() ? std::string() : fs::path(stored).stem().string();
}

int Session::samplesLoading() const {
  int n = 0;
  for (const auto& [file, c] : clips_) n += c.loading;
  for (const auto& [name, c] : copies_) n += !c.sample && c.error.empty();
  for (const auto& track : padLoads_)
    for (const PadLoad& pl : track) n += pl.loading;
  return n;
}

bool Session::waitForSamples(int timeoutMs) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  // Pad loads and any preview in flight.
  while (samplesLoading() > 0 || loader_->pending() > 0) {
    if (std::chrono::steady_clock::now() > until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    handleLoads();
  }
  handleLoads();
  return true;
}

void Session::preview(const fs::path& path, bool play) {
  previewTag_ = nextTag_++;
  previewPlay_ = play;
  previewPath_ = path;
  previewError_.clear();
  loader_->request(path, previewTag_, true);
}

void Session::stopPreview() {
  previewTag_ = 0;
  Command c;
  c.type = Command::Type::Preview;
  send(c);
}

SampleLoader::Ptr Session::previewed(const fs::path& path) const {
  for (const SampleLoader::Ptr& p : recentPreviews_)
    if (p->path == path) return p;
  return nullptr;
}

std::string Session::previewError(const fs::path& path) const { return path == previewPath_ ? previewError_ : std::string(); }

namespace {

// The copy appears under its name only once it's whole.
bool copyNewFile(const fs::path& from, const fs::path& to, std::string& error) {
  try {
    std::ifstream in(from, std::ios::binary);
    if (!in) throw std::runtime_error("can't read it");
    StagedFile out(to);
    std::vector<char> piece(1 << 20);
    while (in.read(piece.data(), static_cast<std::streamsize>(piece.size())) || in.gcount() > 0)
      if (out.write(piece.data(), static_cast<std::size_t>(in.gcount())) != static_cast<std::size_t>(in.gcount())) break;
    if (in.bad()) throw std::runtime_error("can't read it");
    out.finish();
    if (!out.publish(to)) throw std::runtime_error("a file appeared at " + to.string());
    out.commit();
    return true;
  } catch (const std::exception& e) {
    error = "can't copy " + from.string() + ": " + e.what();
    return false;
  }
}

bool sameContent(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
  std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
  return fa && fb && std::equal(std::istreambuf_iterator<char>(fa), std::istreambuf_iterator<char>(),
                                std::istreambuf_iterator<char>(fb), std::istreambuf_iterator<char>());
}

}  // namespace

int Session::collectSamples(std::string& error) {
  error.clear();
  if (name_.empty()) {
    error = "the project has no name";
    return -1;
  }
  ProjectGuard guard(paths_.projectDir(name_));
  if (guard.fd < 0) { error = "project folder busy or unavailable"; return -1; }
  const fs::path dir = paths_.projectDir(name_) / "samples";
  std::map<fs::path, std::string> copied;
  int count = 0, missing = 0;
  std::error_code ec;
  auto collect = [&](std::string& path) {
    if (path.empty()) return true;
    const auto stored = expandHome(path).lexically_normal();
    if (!stored.is_absolute() && (*stored.begin() == "samples" || *stored.begin() == "recordings")) return true;
    const fs::path src = resolveSample(path).lexically_normal();
    if (auto it = copied.find(src); it != copied.end()) {
      path = it->second;
      return true;
    }
    if (!fs::is_regular_file(src, ec)) {
      ++missing;
      return true;
    }
    fs::create_directories(dir, ec);
    if (ec) {
      error = "can't prepare " + dir.string() + ": " + ec.message();
      return false;
    }
    // Different files can have the same basename. Reuse an existing copy
    // only after comparing bytes. Never replace an existing recording.
    fs::path dest = dir / src.filename();
    for (int n = 2; fs::exists(dest, ec) && !sameContent(src, dest); ++n)
      dest = dir / (src.stem().string() + " " + std::to_string(n) + src.extension().string());
    if (!fs::exists(dest, ec)) {
      if (!copyNewFile(src, dest, error)) return false;
      ++count;
    }
    path = (fs::path("samples") / dest.filename()).string();
    copied[src] = path;
    return true;
  };
  // Stage all path changes together. A failed copy must leave the live
  // project and its undo history intact.
  auto tracks = tracks_;
  Song next = song();
  for (TrackState& tr : tracks)
    if (tr.engine == EngineType::Drum || tr.engine == EngineType::Sampler)
      for (PadState& pad : tr.pads) if (!builtinDrum(pad.sample) && !collect(pad.sample)) return -1;
  for (auto& pattern : next.patterns)
    for (auto& clip : pattern.clips) if (!collect(clip.file)) return -1;
  for (auto& clip : next.clips) if (!collect(clip.file)) return -1;
  if (!copied.empty()) {
    editLabel("collect samples");
    if (!setSong(std::move(next), "collect samples", error)) return -1;
    tracks_ = std::move(tracks);
    markDirty();
  }
  if (missing) error = std::to_string(missing) + " sample" + (missing == 1 ? " is" : "s are") + " missing and stayed as they were";
  return count;
}

bool Session::saveKit(int t, const std::string& name, std::string& error) {
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Drum) {
    error = "not a drum track";
    return false;
  }
  if (!validProjectName(name)) {
    error = "names can use letters, digits, spaces, - _ and .";
    return false;
  }
  json pads = json::array();
  const auto table = DrumEngine::padParamTable();
  for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
    json jp;
    jp["pad"] = pad + 1;
    const std::string& stored = tr.pads[static_cast<std::size_t>(pad)].sample;
    // Absolute, so the kit works from any project; "~/" keeps it working under another user name.
    jp["sample"] = stored.empty() || builtinDrum(stored) ? stored : abbreviateHome(resolveSample(stored).string());
    json params;
    for (int p = 0; p < DrumEngine::kPadParamCount; ++p)
      params[table[static_cast<std::size_t>(p)].key] = param(engineRef(t, DrumEngine::param(pad, p)));
    jp["params"] = params;
    pads.push_back(jp);
  }
  const json j = {{"ion_kit", 2}, {"name", name}, {"saved_by", versionLine()}, {"saved_at", nowIso()}, {"pads", pads}};
  if (!writeFileAtomic(paths_.kitFile(name), j.dump(2) + "\n", error)) return false;
  tr.kit = name;
  markDirty();
  return true;
}

bool Session::loadKit(int t, const fs::path& file, std::string& error) {
  if (tracks_[static_cast<std::size_t>(t)].engine != EngineType::Drum) {
    error = "not a drum track";
    return false;
  }
  editLabel("Track " + std::to_string(t + 1) + " · kit " + file.stem().string());
  std::string text;
  if (!readFile(file, text)) {
    error = "can't read " + file.string();
    return false;
  }
  json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || !j.contains("ion_kit") || !j.contains("pads") || !j["pads"].is_array()) {
    error = "not an ion kit";
    return false;
  }
  for (const json& jp : j["pads"])
    if (!jp.is_object() || !jp.contains("pad") || !jp["pad"].is_number_integer() ||
        (jp.contains("sample") && !jp["sample"].is_string()) || (jp.contains("params") && !jp["params"].is_object())) {
      error = "damaged kit file";
      return false;
    }
  // Kits from before the uniform envelope (0.3, 0.4) are version 1.
  if (j["ion_kit"].is_number() && j["ion_kit"].get<int>() < 2)
    for (json& jp : j["pads"])
      if (jp.contains("params")) upgradePadParams(jp["params"], "");
  try {
    const auto table = DrumEngine::padParamTable();
    std::array<const json*, DrumEngine::kPads> byPad{};
    for (const json& jp : j["pads"]) {
      const int pad = jp.value("pad", 0) - 1;
      if (pad >= 0 && pad < DrumEngine::kPads) byPad[static_cast<std::size_t>(pad)] = &jp;
    }
    // Pads the kit doesn't mention are cleared, so the kit sounds the same wherever it's loaded.
    for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
      const json* jp = byPad[static_cast<std::size_t>(pad)];
      for (int p = 0; p < DrumEngine::kPadParamCount; ++p) {
        const ParamInfo& pi = DrumEngine::paramTable()[static_cast<std::size_t>(DrumEngine::param(pad, p))];
        const char* key = table[static_cast<std::size_t>(p)].key;
        float v = pi.def;
        if (jp && jp->contains("params") && (*jp)["params"].contains(key) && (*jp)["params"][key].is_number())
          v = clampValue(pi, (*jp)["params"][key].get<float>());
        if (v != param(engineRef(t, DrumEngine::param(pad, p)))) setParam(engineRef(t, DrumEngine::param(pad, p)), v);
      }
      setPadSample(t, pad, jp ? jp->value("sample", std::string()) : std::string());
    }
  } catch (const json::exception& e) {
    error = std::string("bad kit file: ") + e.what();
    return false;
  }
  tracks_[static_cast<std::size_t>(t)].kit = j.contains("name") && j["name"].is_string() ? j["name"].get<std::string>() : file.stem().string();
  markDirty();
  return true;
}

std::vector<std::string> Session::listKits() const {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(paths_.kitsDir, ec))
    if (e.is_regular_file(ec) && e.path().extension() == ".json") out.push_back(e.path().stem().string());
  std::sort(out.begin(), out.end());
  return out;
}

// ---- modulation (D-58) -------------------------------------------------------------------

bool Session::modulatable(ParamRef ref) const {
  if (ref.scope >= kMaxTracks || ref.isMod()) return false;
  const ParamInfo* pi = paramInfo(ref);
  return pi && pi->curve != Curve::Toggle && pi->curve != Curve::Choice;
}

void Session::sendModTarget(int t, int route) {
  Command c;
  c.type = Command::Type::SetModTarget;
  c.track = static_cast<uint16_t>(t);
  c.slot = route;
  c.value = tracks_[static_cast<std::size_t>(t)].modTargets[static_cast<std::size_t>(route)];
  send(c);
}

std::optional<ParamRef> Session::modTarget(int t, int route) const {
  const int16_t i = tracks_[static_cast<std::size_t>(t)].modTargets[static_cast<std::size_t>(route)];
  if (i < 0) return std::nullopt;
  return ParamRef{static_cast<uint16_t>(t), static_cast<uint16_t>(i)};
}

void Session::setModTarget(int t, int route, std::optional<ParamRef> target) {
  if (t < 0 || t >= kMaxTracks || route < 0 || route >= kModRoutes) return;
  if (target && (target->scope != t || !modulatable(*target))) return;
  const int16_t index = target ? static_cast<int16_t>(target->index) : int16_t{-1};
  int16_t& slot = tracks_[static_cast<std::size_t>(t)].modTargets[static_cast<std::size_t>(route)];
  if (slot == index) return;
  editLabel("Track " + std::to_string(t + 1) + " · mod " + std::to_string(route + 1) + (target ? " → " + paramLabel(*target) : std::string(" cleared")));
  slot = index;
  sendModTarget(t, route);
  markDirty();
}

int Session::addModRoute(ParamRef target) {
  if (!modulatable(target)) return -1;
  const int t = target.scope;
  for (int r = 0; r < kModRoutes; ++r) {
    if (modTarget(t, r)) continue;
    setModTarget(t, r, target);
    if (param(routeRef(t, r, kRouteSource)) == static_cast<float>(kSrcNone)) setParam(routeRef(t, r, kRouteSource), static_cast<float>(kSrcLfo1));
    if (param(routeRef(t, r, kRouteDepth)) == 0.0f) setParam(routeRef(t, r, kRouteDepth), 0.25f);
    return r;
  }
  return -1;
}

void Session::dropModTargets(int t, bool engine, int insertSlot) {
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  for (int r = 0; r < kModRoutes; ++r) {
    const int16_t i = tr.modTargets[static_cast<std::size_t>(r)];
    if (i < 0) continue;
    const ParamRef ref{static_cast<uint16_t>(t), static_cast<uint16_t>(i)};
    const bool gone = engine ? ref.isEngine() : (ref.isInsert() && ref.slot() == insertSlot);
    if (!gone) continue;
    tr.modTargets[static_cast<std::size_t>(r)] = -1;
    sendModTarget(t, r);
  }
}

// ---- Plaits ------------------------------------------------------------------------------

void Session::setPlaitsPatches(int t, std::vector<syx::Voice> patches) {
  if (t < 0 || t >= kMaxTracks) return;
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Plaits) return;
  if (static_cast<int>(patches.size()) > kMaxPlaitsPatches) patches.resize(kMaxPlaitsPatches);
  for (syx::Voice& v : patches) v = syx::normalize(v);
  editLabel("Track " + std::to_string(t + 1) + " · 6-op patch list");
  tr.plaitsPatches = std::move(patches);
  sendPlaitsBank(t);
  markDirty();
}

// The 32 slots Plaits' Harmonics sweeps across, filled evenly from the list,
// so the whole knob covers the list however long it is.
void Session::sendPlaitsBank(int t) {
  const TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  Command c;
  c.type = Command::Type::SetPlaitsBank;
  c.track = static_cast<uint16_t>(t);
  if (!tr.plaitsPatches.empty()) {
    c.plaitsBank = new PlaitsBank();
    const std::size_t n = tr.plaitsPatches.size();
    for (std::size_t slot = 0; slot < 32; ++slot) {
      const syx::PackedVoice packed = syx::pack(tr.plaitsPatches[slot * n / 32]);
      std::copy(packed.begin(), packed.end(), c.plaitsBank->data.begin() + static_cast<std::ptrdiff_t>(slot * syx::kPackedVoiceSize));
    }
  }
  send(c);
}

bool Session::savePlaitsPreset(int t, const std::string& name, std::string& error) {
  const TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::Plaits) {
    error = "not a Plaits track";
    return false;
  }
  if (!validProjectName(name)) {
    error = "names can use letters, digits, spaces, - _ and .";
    return false;
  }
  json params;
  const auto table = PlaitsEngine::paramTable();
  for (std::size_t i = 0; i < table.size(); ++i) params[table[i].key] = param(engineRef(t, static_cast<int>(i)));
  json patches = json::array();
  for (const syx::Voice& v : tr.plaitsPatches) patches.push_back({{"name", syx::name(v)}, {"voice", toHex(v.data(), v.size())}});
  const json j = {{"ion_preset", 1}, {"engine", "plaits"}, {"name", name}, {"saved_by", versionLine()},
                  {"saved_at", nowIso()}, {"params", params}, {"patches", patches}};
  return writeFileAtomic(paths_.presetFile("plaits", name), j.dump(2) + "\n", error);
}

bool Session::loadPlaitsPreset(int t, const std::string& name, std::string& error) {
  if (tracks_[static_cast<std::size_t>(t)].engine != EngineType::Plaits) {
    error = "not a Plaits track";
    return false;
  }
  std::string text;
  if (!readFile(paths_.presetFile("plaits", name), text)) {
    error = "no preset called \"" + name + "\"";
    return false;
  }
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || !j.contains("engine") || j["engine"] != "plaits" || !j.contains("params") ||
      !j["params"].is_object()) {
    error = "not a Plaits preset";
    return false;
  }
  editLabel("Track " + std::to_string(t + 1) + " · preset " + name);
  // Settings the preset leaves out go to their defaults, so it sounds the same anywhere.
  const auto table = PlaitsEngine::paramTable();
  for (std::size_t i = 0; i < table.size(); ++i) {
    float v = table[i].def;
    if (j["params"].contains(table[i].key) && j["params"][table[i].key].is_number()) v = j["params"][table[i].key].get<float>();
    setIfDifferent(engineRef(t, static_cast<int>(i)), v);
  }
  std::vector<syx::Voice> patches;
  if (j.contains("patches") && j["patches"].is_array())
    for (const json& jp : j["patches"]) {
      syx::Voice v{};
      if (jp.is_object() && jp.contains("voice") && jp["voice"].is_string() && fromHex(jp["voice"].get<std::string>(), v.data(), v.size()))
        patches.push_back(v);
    }
  if (patches != tracks_[static_cast<std::size_t>(t)].plaitsPatches) setPlaitsPatches(t, std::move(patches));
  markDirty();
  return true;
}

std::vector<std::string> Session::listPlaitsPresets() const {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(paths_.presetsDir / "plaits", ec))
    if (e.is_regular_file(ec) && e.path().extension() == ".json") out.push_back(e.path().stem().string());
  std::sort(out.begin(), out.end());
  return out;
}

Session::KitSummary Session::kitSummary(const std::string& name) const {
  KitSummary out;
  std::string text;
  if (!readFile(paths_.kitFile(name), text)) return out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || !j.contains("pads") || !j["pads"].is_array()) return out;
  try {
    out.savedAt = j.value("saved_at", std::string());
    for (const json& jp : j["pads"]) {
      const int pad = jp.value("pad", 0) - 1;
      if (pad >= 0 && pad < DrumEngine::kPads) out.samples[static_cast<std::size_t>(pad)] = jp.value("sample", std::string());
    }
    out.ok = true;
  } catch (const json::exception&) {
  }
  return out;
}

// ---- tick ----------------------------------------------------------------------------

void Session::tick() {
  module_.reclaimTimelines();
  module_.monitor().comparison().reclaim();
  commitEdit();  // edits made without the UI (headless, tests) are steps too
  while (auto n = module_.popNotification()) {
    switch (n->type) {
      case Notification::Type::EngineRetired:
        if (n->engine) {
          std::vector<const Sample*> held;
          n->engine->heldSamples(held);
          for (const Sample* smp : held) unpin(smp);
        }
        delete n->engine;
        break;
      case Notification::Type::SampleReleased:
        unpin(n->sample);
        break;
      case Notification::Type::EffectRetired:
        delete n->effect;
        break;
      case Notification::Type::TakeDone:
        finishTake(n->take);
        break;
      case Notification::Type::ProgramsRetired:
        delete n->programs;
        break;
      case Notification::Type::BankRetired:
        delete n->plaitsBank;
        break;
      case Notification::Type::RoutingRetired:
        delete n->midiRouting;
        break;
      case Notification::Type::ProgramChanged:
        // The audio thread has already loaded it; keep the document in step.
        if (n->program < programs_.size() && n->track < trackCount()) {
          TrackState& tr = tracks_[n->track];
          tr.hasVoice = true;
          tr.voice = programs_[n->program].voice;
          tr.voiceSource = programs_[n->program].source;
          linkLibrary(tr);
          loadedAt_[n->track] = std::chrono::steady_clock::now();
          if (n->track < undoDoc_.tracks.size()) undoDoc_.tracks[n->track] = tr;  // playing, not an edit: not a step
          markDirty();
          message_ = "program " + std::to_string(n->program + 1) + " → track " + std::to_string(n->track + 1) + ": " +
                     syx::name(tr.voice);
        }
        break;
      case Notification::Type::CcLearned: {
        if (learning_ != n->param || !paramInfo(n->param)) break;  // cancelled before the reply arrived
        editLabel("learn cc " + std::to_string(n->cc) + " → " + paramLabel(n->param));
        if (addMapping(n->channel, n->cc, n->param) >= 0)
          message_ = "learned: cc " + std::to_string(n->cc) + " ch " + std::to_string(n->channel + 1) + " → " +
                     paramLabel(n->param);
        else
          message_ = "CC map is full (64 mappings)";
        learning_.reset();
        break;
      }
    }
  }

  handleLoads();
  refreshTimeline();

  // Pull in values the audio thread changed on its own (CC moves).
  if (module_.caughtUp()) {
    const ParamStore& store = module_.params();
    for (std::size_t i = 0; i < values_.size(); ++i) {
      const ParamRef ref{static_cast<uint16_t>(i / ParamStore::kPerScope),
                         static_cast<uint16_t>(i % ParamStore::kPerScope)};
      const float value = store.get(ref);
      if (value == lastStore_[i]) continue;
      lastStore_[i] = value;
      if (!paramInfo(ref)) continue;
      values_[i] = value;
      undoValues_[i] = value;  // a CC move is playing, not an edit
    }
  }
  commitEdit();  // what a take or a learned CC changed

  // A patch that has stayed on a track for a few seconds counts as used.
  if (library_) {
    const auto now = std::chrono::steady_clock::now();
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
      const int64_t id = tracks_[t].libraryId;
      if (id && usedMarked_[t] != id && now - loadedAt_[t] >= std::chrono::seconds(3)) {
        library_->markUsed(id);
        usedMarked_[t] = id;
      }
    }
  }

  if (!background_ && config_.autosaveMinutes > 0 && !name_.empty() &&
      std::chrono::steady_clock::now() - lastAutosave_ >= std::chrono::minutes(config_.autosaveMinutes)) {
    lastAutosave_ = std::chrono::steady_clock::now();
    if (autosavedDirty_ || values_ != autosaved_) {
      std::string error;
      if (!writeAutosave(error)) message_ = "autosave failed: " + error;
      else if (!error.empty()) message_ = error;
    }
  }
}

std::string Session::takeMessage() { return std::exchange(message_, {}); }

bool Session::dirty() const { return dirty_ || values_ != saved_; }

bool Session::autosaveIfNeeded(std::string* notice) {
  if (notice) notice->clear();
  if (name_.empty() || !dirty()) return true;
  if (!autosavedDirty_ && values_ == autosaved_) {
    // A collaborator could have replaced or removed the last recovery
    // file while the player continued listening without making edits.
    std::string bytes;
    if (!recoveryText_.empty() && readFile(paths_.autosaveFile(name_), bytes) && bytes == recoveryText_ &&
        hasRecovery(name_) && !changedOnDisk()) return true;
  }
  std::string error;
  const auto ok = writeAutosave(error);
  if (notice) *notice = std::move(error);
  return ok;
}

// ---- files ----------------------------------------------------------------------------

json Session::recJson() const {
  const RecSetup& r = rec_;
  json tracks = json::array();
  for (int t = 0; t < trackCount(); ++t)
    if (r.tracks[static_cast<std::size_t>(t)]) tracks.push_back(t + 1);
  const char* dest = r.dest == RecSetup::Dest::Sampler ? "sampler" : r.dest == RecSetup::Dest::Drum ? "drum" : r.dest == RecSetup::Dest::Clip ? "clip" : r.dest == RecSetup::Dest::SongClip ? "song clip" : "library";
  const char* slice = r.slice == SliceMode::Equal ? "equal" : r.slice == SliceMode::Transients ? "transients" : "chords";
  return {{"source", r.source == RecSource::Master ? "master" : r.source == RecSource::Input ? "input" : "tracks"}, {"tracks", tracks}, {"tap", r.tap == RecTap::Pre ? "pre" : "post"},
          {"bars", r.bars}, {"start", r.synced ? "next bar" : "now"}, {"send_to", dest}, {"track", r.destTrack + 1},
          {"first_pad", r.firstPad + 1}, {"slice", slice}, {"slices", r.sliceCount}, {"mute_sources", r.muteSources}};
}

void Session::recFromJson(const json& j) {
  RecSetup r;
  const auto source=j.value("source", std::string());
  r.source = source == "tracks" ? RecSource::Tracks : source == "input" ? RecSource::Input : RecSource::Master;
  if (j.contains("tracks") && j["tracks"].is_array())
    for (const json& t : j["tracks"])
      if (t.is_number_integer() && t.get<int>() >= 1 && t.get<int>() <= kMaxTracks) r.tracks.set(t.get<std::size_t>() - 1);
  r.tap = j.value("tap", std::string()) == "pre" ? RecTap::Pre : RecTap::Post;
  const int bars = j.value("bars", 4);
  r.bars = bars == 0 || bars == 1 || bars == 2 || bars == 4 || bars == 8 || bars == 16 ? bars : 4;
  r.synced = j.value("start", std::string("next bar")) != "now";
  const std::string dest = j.value("send_to", std::string());
  r.dest = dest == "sampler" ? RecSetup::Dest::Sampler : dest == "drum" ? RecSetup::Dest::Drum : dest == "clip" ? RecSetup::Dest::Clip : dest == "song clip" ? RecSetup::Dest::SongClip : RecSetup::Dest::Library;
  r.destTrack = std::clamp(j.value("track", 1) - 1, 0, kMaxTracks - 1);
  r.firstPad = std::clamp(j.value("first_pad", 1) - 1, 0, DrumEngine::kPads - 1);
  const std::string slice = j.value("slice", std::string());
  r.slice = slice == "equal" ? SliceMode::Equal : slice == "transients" ? SliceMode::Transients : SliceMode::Chords;
  const int n = j.value("slices", 8);
  r.sliceCount = n == 4 || n == 16 ? n : 8;
  r.muteSources = j.value("mute_sources", true);
  rec_ = r;
}

void Session::reset() {
  module_.monitor().comparison().stop();
  conflictFile_.clear();
  conflictRevision_.clear();
  historyWarning_.clear();
  ++projectGeneration_;
  stopMixPreview();
  mixes_ = std::make_shared<MixBank>();
  followClock(false);
  stop();
  captureInput(false);
  song_ = std::make_shared<Song>();
  syncTracks();
  syncMidiOutput();
  clips_.clear();
  for (auto& [name, copy] : copies_) copy.progress->cancel = true;
  copies_.clear();
  timelineDirty_ = true;
  cancelLearn();
  rec_ = {};
  // Recordings belong to the project being left: one still running is dropped.
  cancelTake();
  takeAbandoned_ = take_ != nullptr;
  lastPasses_.reset();
  review_.reset();
  for (int t = 0; t < trackCount(); ++t) {
    if (tracks_[static_cast<std::size_t>(t)].engine != EngineType::None) {
      Command c;
      c.type = Command::Type::SetEngine;
      c.track = static_cast<uint16_t>(t);
      send(c);
    }
    tracks_[static_cast<std::size_t>(t)] = {};
    setChannel(t, freshChannel(t));
    for (int r = 0; r < kModRoutes; ++r) sendModTarget(t, r);
  }
  for (int i = 0; i < kMaxCcMappings; ++i)
    if (cc_[static_cast<std::size_t>(i)].used) removeMapping(i);
  if (!programs_.empty()) {
    programs_.clear();
    sendPrograms();
  }
  for (auto& track : padLoads_) track = {};
  for (int scope = 0; scope < kScopeCount; ++scope)
    for (int slot = 0; slot < kInsertSlots; ++slot)
      if (!insertFixed(scope, slot) && insert(scope, slot) != EffectType::None) installInsert(scope, slot, EffectType::None);
  const Values before = values_;
  defaultValues();
  for (std::size_t i = 0; i < values_.size(); ++i) {
    if (values_[i] == before[i]) continue;
    const ParamRef ref{static_cast<uint16_t>(i / ParamStore::kPerScope), static_cast<uint16_t>(i % ParamStore::kPerScope)};
    if (!ref.isEngine()) setValue(ref, values_[i]);
  }
  // Every project has a glue compressor on the master (HANDOFF §7.4), set up
  // gently and switched out, so a project sounds the same until it's turned on.
  installInsert(kMasterScope, 0, EffectType::Compressor);
  for (const auto& [param, value] : kMasterCompressor) setParam(insertParamRef(kMasterScope, 0, param), value);
  setParam(insertOnRef(kMasterScope, 0), 0);
}

// Back to what a new track is: no engine or inserts, every setting at its default.
void Session::blankTrack(int t) {
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  if (tr.engine != EngineType::None) installEngine(t, EngineType::None);
  for (int slot = 0; slot < kInsertSlots; ++slot)
    if (insert(t, slot) != EffectType::None) installInsert(t, slot, EffectType::None);
  for (int r = 0; r < kModRoutes; ++r)
    if (tr.modTargets[static_cast<std::size_t>(r)] >= 0) {
      tr.modTargets[static_cast<std::size_t>(r)] = -1;
      sendModTarget(t, r);
    }
  tr = {};
  tr.channel = -1;
  setChannel(t, freshChannel(t));
  for (int i = 0; i < kMixerParamCount; ++i)
    if (const float v = mixerParams()[static_cast<std::size_t>(i)].def; param(mixerRef(t, i)) != v) setValue(mixerRef(t, i), v);
  for (int i = 0; i < kModParamCount; ++i) {
    const ParamRef ref{static_cast<uint16_t>(t), static_cast<uint16_t>(kModBase + i)};
    if (const float v = modParams()[static_cast<std::size_t>(i)].def; param(ref) != v) setValue(ref, v);
  }
  for (const auto& entry : ccMappings())
    if (entry.mapping.target.scope == t) removeMapping(entry.slot);
}

int Session::addTracks(int count) {
  const int first = trackCount();
  if (count < 1 || first + count > kMaxTracks) return -1;
  Song next = song();
  next.names.resize(static_cast<std::size_t>(first + count));
  std::string error;
  const auto label = count == 1 ? "add track " + std::to_string(first + 1) : "add " + std::to_string(count) + " tracks";
  return setSong(std::move(next), label, error) ? first : -1;
}

bool Session::arrangeTracks(const std::vector<int>& from, const std::string& label, std::string& error) {
  if (take_ || review_) {
    error = "Finish the current recording first";
    return false;
  }
  commitEdit();
  try {
    if (!replaceContents(trackLayout(json::parse(toJson()), from).dump(), error)) return false;
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
  editLabel(label);
  return true;
}
bool Session::removeTrack(int t, std::string& error) {
  std::vector<int> from(static_cast<std::size_t>(trackCount()));
  std::iota(from.begin(), from.end(), 0);
  if (t < 0 || t >= trackCount() || trackCount() == 1) {
    error = "A song needs at least one track";
    return false;
  }
  from.erase(from.begin() + t);
  return arrangeTracks(from, "remove track " + std::to_string(t + 1), error);
}
bool Session::moveTrack(int t, int to, std::string& error) {
  if (t < 0 || t >= trackCount() || to < 0 || to >= trackCount() || t == to) return false;
  std::vector<int> from(static_cast<std::size_t>(trackCount()));
  std::iota(from.begin(), from.end(), 0);
  from.erase(from.begin() + t);
  from.insert(from.begin() + to, t);
  return arrangeTracks(from, "track " + std::to_string(t + 1) + " → " + std::to_string(to + 1), error);
}
bool Session::duplicateTrack(int t, std::string& error) {
  if (t < 0 || t >= trackCount() || trackCount() == kMaxTracks) return false;
  std::vector<int> from(static_cast<std::size_t>(trackCount()));
  std::iota(from.begin(), from.end(), 0);
  from.insert(from.begin() + t + 1, t);
  return arrangeTracks(from, "copy track " + std::to_string(t + 1), error);
}

void Session::newProject(const std::string& name) {
  reset();
  name_ = name;
  diskText_.clear();
  recoveryText_.clear();
  saved_ = autosaved_ = values_;
  dirty_ = autosavedDirty_ = false;
  clearHistory();
}

namespace {

// The strip (fader, pan, EQ, sends) of any scope.
json mixerJson(const Session& s, int scope) {
  json mixer;
  for (int i = 0; i < kMixerParamCount; ++i)
    if (s.paramInfo(mixerRef(scope, i))) mixer[mixerParams()[static_cast<std::size_t>(i)].key] = s.param(mixerRef(scope, i));
  return mixer;
}

}  // namespace

json Session::insertsJson(int scope) const {
  json out = json::array();
  for (int slot = 0; slot < kInsertSlots; ++slot) {
    const EffectType type = insert(scope, slot);
    if (type == EffectType::None) continue;
    json jp;
    const auto table = effectParams(type);
    for (std::size_t i = 0; i < table.size(); ++i) jp[table[i].key] = param(insertParamRef(scope, slot, static_cast<int>(i)));
    out.push_back({{"slot", slot + 1}, {"type", effectKey(type)}, {"on", param(insertOnRef(scope, slot)) >= 0.5f}, {"params", jp}});
  }
  return out;
}

void Session::insertsFromJson(int scope, const json& arr) {
  if (!arr.is_array()) return;
  // The file lists every slot that has an effect: one it doesn't list is
  // empty, even where a new project would have one (the master's glue
  // compressor, which used to come back after being removed and reloaded).
  std::array<bool, kInsertSlots> listed{};
  for (const json& ji : arr) {
    const int slot = ji.value("slot", 0) - 1;
    if (slot >= 0 && slot < kInsertSlots) listed[static_cast<std::size_t>(slot)] = true;
  }
  for (int slot = 0; slot < kInsertSlots; ++slot)
    if (!listed[static_cast<std::size_t>(slot)] && !insertFixed(scope, slot) && insert(scope, slot) != EffectType::None)
      installInsert(scope, slot, EffectType::None);
  for (const json& ji : arr) {
    const int slot = ji.value("slot", 0) - 1;
    if (slot < 0 || slot >= kInsertSlots) continue;
    const EffectType type = effectFromKey(ji.value("type", std::string("none")).c_str());
    if (!insertFixed(scope, slot)) installInsert(scope, slot, type);
    if (insert(scope, slot) != type || type == EffectType::None) continue;
    setIfDifferent(insertOnRef(scope, slot), ji.value("on", true) ? 1.0f : 0.0f);
    if (!ji.contains("params") || !ji["params"].is_object()) continue;
    const auto table = effectParams(type);
    for (std::size_t i = 0; i < table.size(); ++i)
      if (ji["params"].contains(table[i].key) && ji["params"][table[i].key].is_number())
        setIfDifferent(insertParamRef(scope, slot, static_cast<int>(i)), ji["params"][table[i].key].get<float>());
  }
}

void Session::mixerFromJson(int scope, const json& mixer) {
  if (!mixer.is_object()) return;
  for (int i = 0; i < kMixerParamCount; ++i) {
    const ParamInfo& pi = mixerParams()[static_cast<std::size_t>(i)];
    if (mixer.contains(pi.key) && mixer[pi.key].is_number()) setIfDifferent(mixerRef(scope, i), mixer[pi.key].get<float>());
  }
}

// Loading sends only what differs from what's there (the defaults, after
// reset()): a full project must fit through the command queue with nothing
// draining it (ion-render, make-demo).
void Session::setIfDifferent(ParamRef ref, float value) {
  const ParamInfo* pi = paramInfo(ref);
  if (pi && clampValue(*pi, value) != param(ref)) setParam(ref, value);
}

json Session::trackJson(int t) const {
  const TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  json jt;
  jt["track"] = t + 1;
  jt["engine"] = engineKey(tr.engine);
  jt["channel"] = tr.channel + 1;
  jt["mixer"] = mixerJson(*this, t);
  if (json fx = insertsJson(t); !fx.empty()) jt["inserts"] = fx;
  if (tr.engine != EngineType::None) {
    json je;
    const auto table = engineParams(tr.engine);
    json params;
    for (std::size_t i = 0; i < table.size(); ++i) params[table[i].key] = param(engineRef(t, static_cast<int>(i)));
    je["params"] = params;
    if (tr.engine == EngineType::Fm && tr.hasVoice) {
      je["name"] = syx::name(tr.voice);
      je["source"] = tr.voiceSource;
      je["voice"] = toHex(tr.voice.data(), tr.voice.size());
    }
    if (tr.engine == EngineType::Drum) {
      json pads = json::array();
      for (int pad = 0; pad < DrumEngine::kPads; ++pad)
        if (!tr.pads[static_cast<std::size_t>(pad)].sample.empty())
          pads.push_back({{"pad", pad + 1}, {"sample", tr.pads[static_cast<std::size_t>(pad)].sample}});
      je["kit"] = tr.kit;
      // "name" is what the Library screen shows for the track.
      je["name"] = !tr.kit.empty() ? tr.kit : std::to_string(pads.size()) + (pads.size() == 1 ? " pad" : " pads");
      je["pads"] = pads;
    }
    if (tr.engine == EngineType::Plaits) {
      je["name"] = PlaitsEngine::modelName(static_cast<int>(std::lround(param(engineRef(t, PlaitsEngine::kModel)))));
      json patches = json::array();
      for (const syx::Voice& v : tr.plaitsPatches) patches.push_back({{"name", syx::name(v)}, {"voice", toHex(v.data(), v.size())}});
      if (!patches.empty()) je["patches"] = patches;
    }
    if (tr.engine == EngineType::Sampler) {
      je["sample"] = tr.pads[0].sample;
      if (tr.pads[0].root >= 0) {
        auto& zones = je["zones"] = json::array();
        for (const PadState& zone : tr.pads)
          if (!zone.sample.empty()) zones.push_back({{"root", zone.root}, {"sample", zone.sample}});
      }
      je["name"] = padName(t, 0);
    }
    jt[engineKey(tr.engine)] = je;
  }
  // Modulation: its settings, and each route's target by its key within the track ("sampler.cutoff", "fader").
  json jm, mp;
  for (int i = 0; i < kModParamCount; ++i)
    mp[modParams()[static_cast<std::size_t>(i)].key] = param({static_cast<uint16_t>(t), static_cast<uint16_t>(kModBase + i)});
  jm["params"] = mp;
  json routes = json::array();
  const std::string prefix = scopeKey(t) + ".";
  for (int r = 0; r < kModRoutes; ++r)
    if (const auto target = modTarget(t, r)) {
      const std::string key = paramKey(*target);
      if (key.rfind(prefix, 0) == 0) routes.push_back({{"route", r + 1}, {"target", key.substr(prefix.size())}});
    }
  jm["routes"] = routes;
  jt["mod"] = jm;
  if (!tr.frozen.file.empty()) jt["frozen"] = {{"file", tr.frozen.file}, {"key", tr.frozen.key}};
  return jt;
}

std::string Session::toJson() const {
  json j;
  j["format"] = kProjectFormat;
  j["song"] = writeSong(*song_);
  if (!mixes_->empty()) j["mixes"] = writeMixes(*mixes_);
  j["saved_by"] = versionLine();
  j["saved_at"] = nowIso();
  json tracks = json::array();
  for (int t = 0; t < trackCount(); ++t) tracks.push_back(trackJson(t));
  j["tracks"] = tracks;
  for (int group = kFirstGroup; group < kScopeCount; ++group)
    j["groups"][scopeKey(group)] = {{"mixer", mixerJson(*this, group)}, {"inserts", insertsJson(group)}};
  j["master"] = {{"mixer", mixerJson(*this, kMasterScope)}, {"inserts", insertsJson(kMasterScope)}};
  j["returns"] = {{"delay", {{"mixer", mixerJson(*this, kDelayScope)}, {"inserts", insertsJson(kDelayScope)}}},
                  {"reverb", {{"mixer", mixerJson(*this, kReverbScope)}, {"inserts", insertsJson(kReverbScope)}}}};
  json cc = json::array();
  for (const CcEntry& e : ccMappings()) {
    json jc;
    jc["cc"] = e.mapping.cc;
    jc["channel"] = e.mapping.channel == kAnyChannel ? json("any") : json(e.mapping.channel + 1);
    jc["target"] = paramKey(e.mapping.target);
    jc["lo"] = e.mapping.lo;
    jc["hi"] = e.mapping.hi;
    cc.push_back(jc);
  }
  j["cc"] = cc;
  json programs = json::array();
  for (const ProgramEntry& p : programs_)
    programs.push_back({{"name", syx::name(p.voice)}, {"source", p.source}, {"voice", toHex(p.voice.data(), p.voice.size())}});
  j["programs"] = programs;
  j["rec"] = recJson();
  // A name in an old encoding must never stop a save.
  return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

// One track as saved, onto track t: on a fresh project (load) or over what's
// there (undoing a take). Engine settings start from the engine's defaults.
void Session::trackFromJson(int t, const json& jt) {
  TrackState& tr = tracks_[static_cast<std::size_t>(t)];
  // Over a live track: start from an empty one (the channel stays).
  tr.hasVoice = false;
  tr.voiceSource.clear();
  tr.libraryId = 0;
  tr.pads = {};
  tr.kit.clear();
  tr.plaitsPatches.clear();
  for (int r = 0; r < kModRoutes; ++r)
    if (tr.modTargets[static_cast<std::size_t>(r)] >= 0) {
      tr.modTargets[static_cast<std::size_t>(r)] = -1;
      sendModTarget(t, r);
    }
  setChannel(t, jt.value("channel", freshChannel(t) + 1) - 1);
  FrozenAudio frozen;
  if (jt.contains("frozen") && jt["frozen"].is_object())
    frozen = {jt["frozen"].value("file", std::string()), jt["frozen"].value("key", std::string())};
  if (tr.frozen != frozen) {
    tr.frozen = std::move(frozen);
    timelineDirty_ = true;
    syncClips();
  }
  if (jt.contains("mixer")) mixerFromJson(t, jt["mixer"]);
  if (jt.contains("inserts")) insertsFromJson(t, jt["inserts"]);
  const EngineType type = engineFromKey(jt.value("engine", std::string("none")).c_str());
  if (type == EngineType::None) {
    if (tr.engine != EngineType::None) installEngine(t, EngineType::None);
    modFromJson(t, jt);
    return;
  }
  const json je = jt.contains(engineKey(type)) ? jt[engineKey(type)] : json::object();
  if (type == EngineType::Fm && je.contains("voice")) {
    syx::Voice v{};
    if (fromHex(je["voice"].get<std::string>(), v.data(), v.size())) {
      tr.hasVoice = true;
      tr.voice = syx::normalize(v);
      tr.voiceSource = je.value("source", std::string());
      linkLibrary(tr);
    }
  }
  if (type == EngineType::Drum) {
    tr.kit = je.value("kit", std::string());
    if (je.contains("pads") && je["pads"].is_array())
      for (const json& jp : je["pads"]) {
        const int pad = jp.value("pad", 0) - 1;
        if (pad >= 0 && pad < DrumEngine::kPads) tr.pads[static_cast<std::size_t>(pad)].sample = jp.value("sample", std::string());
      }
  }
  if (type == EngineType::Sampler) {
    tr.pads[0].sample = je.value("sample", std::string());
    if (je.contains("zones") && je["zones"].is_array()) {
      std::size_t zone = 0;
      for (const json& jz : je["zones"])
        if (zone < tr.pads.size()) tr.pads[zone++] = {jz.value("sample", std::string()), std::clamp(jz.value("root", 60), 0, 127)};
    }
  }
  if (type == EngineType::Plaits && je.contains("patches") && je["patches"].is_array())
    for (const json& jp : je["patches"]) {
      syx::Voice v{};
      if (static_cast<int>(tr.plaitsPatches.size()) < kMaxPlaitsPatches && fromHex(jp.value("voice", std::string()), v.data(), v.size()))
        tr.plaitsPatches.push_back(syx::normalize(v));
    }
  installEngine(t, type);
  if (je.contains("params") && je["params"].is_object()) {
    // The new engine is already at its defaults: send only what differs
    // (a kit has 272 parameters, and the command queue holds 8191).
    const auto table = engineParams(type);
    for (std::size_t i = 0; i < table.size(); ++i)
      if (je["params"].contains(table[i].key) && je["params"][table[i].key].is_number()) {
        const float v = clampValue(table[i], je["params"][table[i].key].get<float>());
        if (v != param(engineRef(t, static_cast<int>(i)))) setParam(engineRef(t, static_cast<int>(i)), v);
      }
  }
  modFromJson(t, jt);
}

// A track's modulation as saved (format 8); older files have none and keep the defaults.
void Session::modFromJson(int t, const json& jt) {
  if (!jt.contains("mod") || !jt["mod"].is_object()) return;
  const json& jm = jt["mod"];
  if (jm.contains("params") && jm["params"].is_object())
    for (int i = 0; i < kModParamCount; ++i) {
      const char* key = modParams()[static_cast<std::size_t>(i)].key;
      if (jm["params"].contains(key) && jm["params"][key].is_number())
        setIfDifferent({static_cast<uint16_t>(t), static_cast<uint16_t>(kModBase + i)}, jm["params"][key].get<float>());
    }
  if (jm.contains("routes") && jm["routes"].is_array())
    for (const json& jr : jm["routes"]) {
      const int r = jr.value("route", 0) - 1;
      if (r < 0 || r >= kModRoutes) continue;
      if (const auto target = parseParamKey(scopeKey(t) + "." + jr.value("target", std::string())))
        setModTarget(t, r, target);
    }
}

bool Session::fromJson(const std::string& text, std::string& error) {
  json j;
  std::shared_ptr<const Song> loadedSong;
  std::shared_ptr<const MixBank> loadedMixes;
  try {
    j = parseDocument(text);
    if (!j.is_object()) throw std::invalid_argument("project must be an object");
    if (!migrate(j, error)) return false;
    validateProjectFields(j);
    if (j.contains("mixes")) loadedMixes = std::make_shared<MixBank>(readMixes(j.at("mixes")));
    if (j.contains("song")) loadedSong = std::make_shared<Song>(readSong(j["song"]));
  } catch (const std::exception& e) {
    error = std::string("bad project file: ") + e.what();
    return false;
  }
  // Reading the rest replaces what's open. If the file turns out damaged after
  // all, put the open project back: half a song must never be saved over it.
  const auto before = toJson();
  const auto keptMarks = std::tuple(saved_, autosaved_, dirty_, autosavedDirty_);
  try {
    reset();
    if (loadedMixes) mixes_ = std::move(loadedMixes);
    if (loadedSong) {
      song_ = std::move(loadedSong);
      syncTracks();
      syncMidiOutput();
      syncClips();
    }
    if (j.contains("tracks") && j["tracks"].is_array()) {
      for (const json& jt : j["tracks"]) {
        const int t = jt.value("track", 0) - 1;
        if (t >= 0 && t < trackCount()) trackFromJson(t, jt);
      }
    }
    if (j.contains("master") && j["master"].is_object()) {
      const json& m = j["master"];
      if (m.contains("mixer")) mixerFromJson(kMasterScope, m["mixer"]);
      else if (m.contains("fader") && m["fader"].is_number()) setParam(mixerRef(kMasterScope, kFader), m["fader"].get<float>());  // format ≤ 3
      if (m.contains("inserts")) insertsFromJson(kMasterScope, m["inserts"]);
    }
    if (j.contains("groups") && j["groups"].is_object())
      for (int scope = kFirstGroup; scope < kScopeCount; ++scope) {
        const auto key = scopeKey(scope);
        if (!j["groups"].contains(key)) continue;
        const auto& group = j["groups"][key];
        if (group.contains("mixer")) mixerFromJson(scope, group["mixer"]);
        if (group.contains("inserts")) insertsFromJson(scope, group["inserts"]);
      }
    if (j.contains("returns") && j["returns"].is_object())
      for (int scope : {kDelayScope, kReverbScope}) {
        const std::string key = scopeKey(scope);
        if (!j["returns"].contains(key)) continue;
        const json& jr = j["returns"][key];
        if (jr.contains("mixer")) mixerFromJson(scope, jr["mixer"]);
        if (jr.contains("inserts")) insertsFromJson(scope, jr["inserts"]);
      }
    if (j.contains("cc") && j["cc"].is_array()) {
      int slot = 0;
      for (const json& jc : j["cc"]) {
        if (slot >= kMaxCcMappings) break;
        const auto target = parseParamKey(jc.value("target", std::string()));
        if (!target) continue;
        CcMapping m;
        m.used = true;
        m.cc = static_cast<uint8_t>(std::clamp(jc.value("cc", 0), 0, 127));
        m.channel = jc.contains("channel") && jc["channel"].is_number()
                        ? static_cast<uint8_t>(std::clamp(jc["channel"].get<int>() - 1, 0, 15))
                        : kAnyChannel;
        m.target = *target;
        m.lo = jc.value("lo", 0.0f);
        m.hi = jc.value("hi", 1.0f);
        cc_[static_cast<std::size_t>(slot)] = m;
        Command c;
        c.type = Command::Type::SetCcMapping;
        c.slot = slot;
        c.mapping = m;
        send(c);
        ++slot;
      }
    }
    if (j.contains("programs") && j["programs"].is_array()) {
      for (const json& jp : j["programs"]) {
        if (static_cast<int>(programs_.size()) >= kMaxPrograms) break;
        ProgramEntry e;
        if (!fromHex(jp.value("voice", std::string()), e.voice.data(), e.voice.size())) continue;
        e.voice = syx::normalize(e.voice);
        e.source = jp.value("source", std::string());
        programs_.push_back(e);
      }
      sendPrograms();
    }
    if (j.contains("rec") && j["rec"].is_object()) recFromJson(j["rec"]);
  } catch (const std::exception& e) {
    error = std::string("bad project file: ") + e.what();
    clearHistory();
    std::string ignored;
    if (before != text && fromJson(before, ignored)) std::tie(saved_, autosaved_, dirty_, autosavedDirty_) = keptMarks;
    return false;
  }
  clearHistory();
  return true;
}

bool Session::load(const std::string& name, std::string& error) {
  std::string text;
  if (!readFile(paths_.projectFile(name), text)) {
    error = "no project called \"" + name + "\"";
    return false;
  }
  // The name first: pad samples collected into the project resolve against its folder.
  const std::string old = name_;
  name_ = name;  // name may be a reference to name_ on reload or recovery.
  if (!fromJson(text, error)) {
    name_ = old;
    return false;
  }
  diskText_ = std::move(text);
  recoveryText_.clear();
  saved_ = autosaved_ = values_;
  dirty_ = autosavedDirty_ = false;
  rememberLastProject();
  return true;
}

std::string Session::revision() const {
  // A short change token for agent requests. Save also compares the entire file.
  return revisionOf(diskText_);
}
bool Session::changedOnDisk() const {
  if (saver_) return false;  // the open program settles that
  std::string text;
  std::error_code ec;
  const auto file = paths_.projectFile(name_);
  if (!fs::exists(file, ec)) return ec || !diskText_.empty();
  return diskText_.empty() || !readFile(file,text) || diskText_ != text;
}

namespace {
json reviewDocument(std::string_view bytes) {
  auto data = parseDocument(bytes);
  std::string error;
  if (!data.is_object() || !data.contains("song") || !migrate(data, error))
    throw std::invalid_argument("Review requires a saved Studio project in the current format");
  validateProjectFields(data);
  data["song"] = writeSong(readSong(data.at("song")));
  if (data.contains("mixes")) data["mixes"] = writeMixes(readMixes(data.at("mixes")));
  data["format"] = kProjectFormat;
  data.erase("saved_at");
  data.erase("saved_by");
  return data;
}
}  // namespace

Session::ExternalReview Session::reviewExternal() const {
  ExternalReview review;
  review.merging = dirty();
  review.generation = projectGeneration_;
  review.revision = revision();
  try {
    if (take_ || review_) throw std::invalid_argument("Finish the current recording first");
    if (diskText_.empty()) throw std::invalid_argument("No saved version for comparison");
    if (!readFile(paths_.projectFile(name_), review.disk))
      throw std::invalid_argument("Cannot read the saved project");
    if (review.disk == diskText_) throw std::invalid_argument("No external changes");
    const auto incoming = reviewDocument(review.disk);
    const auto base = reviewDocument(diskText_);
    review.changes = summarizeProject(base, incoming);
    const auto local = reviewDocument(toJson());
    review.local = local.dump();
    if (review.merging) {
      auto merged = mergeProjects(base,local,incoming,review.conflicts);
      if (review.conflicts.empty()) {
        validateProjectFields(merged);
        (void)readSong(merged.at("song"));
        review.candidate = merged.dump();
      }
    } else {
      review.candidate = review.disk;
    }
  } catch (const std::exception& e) {
    review.error = e.what();
  }
  return review;
}

Session::ExternalReview Session::reviewProposal(const std::string& id) const {
  ExternalReview review;
  review.merging = true;
  review.generation = projectGeneration_;
  review.revision = revision();
  try {
    if (take_ || review_) throw std::invalid_argument("Finish the current recording first");
    if (diskText_.empty()) throw std::invalid_argument("Save this project before reviewing proposals");
    review.packet = std::make_shared<const Proposal>(readProposal(*this, id));
    const auto base = reviewDocument(review.packet->base());
    const auto incoming = reviewDocument(review.packet->proposed());
    review.changes = summarizeProject(base, incoming);
    if (changedOnDisk()) throw std::invalid_argument("Saved project changed. Ctrl+G reviews it first");
    review.disk = diskText_;
    const auto local = reviewDocument(toJson());
    review.local = local.dump();
    auto merged = mergeProjects(base, local, incoming, review.conflicts);
    if (review.conflicts.empty()) {
      validateProjectFields(merged);
      merged["song"] = writeSong(readSong(merged.at("song")));
      if (merged.contains("mixes")) merged["mixes"] = writeMixes(readMixes(merged.at("mixes")));
      if (merged == local) throw std::invalid_argument("These changes are already present");
      review.changes = summarizeProject(local, merged);
      review.candidate = merged.dump();
    }
  } catch (const std::exception& e) {
    review.error = e.what();
  }
  return review;
}

Session::ExternalReview Session::reviewVersion(const std::string& id, Recall selection, bool includeConflicts) const {
  ExternalReview review;
  review.merging = true;
  review.generation = projectGeneration_;
  review.revision = revision();
  try {
    if (take_ || review_) throw std::invalid_argument("Finish the current recording first");
    review.snapshot = std::make_shared<const ProjectVersion>(readVersion(*this, id, includeConflicts));
    if (changedOnDisk()) throw std::invalid_argument("Saved project changed. Ctrl+G reviews it first");
    review.disk = diskText_;
    const auto local = reviewDocument(toJson());
    review.local = local.dump();
    const auto& source = review.snapshot->document;
    json incoming;
    try {
      incoming = reviewDocument(source);
    } catch (const std::invalid_argument&) {
      // Automatic history can include a pre-Studio document from the
      // first save after upgrading. Expand it in an isolated session.
      auto module = std::make_unique<Module>();
      Session old(*module, paths_, config_);
      old.setBackground(true);
      old.newProject(name_);
      std::string error;
      if (!old.fromJson(source, error)) throw std::invalid_argument(error);
      incoming = reviewDocument(old.toJson());
    }
    std::vector<std::string> notices;
    auto candidate = recallProject(local, incoming, selection, notices);
    validateProjectFields(candidate);
    review.changes = summarizeProject(local, candidate);
    review.changes.insert(review.changes.begin(), notices.begin(), notices.end());
    review.candidate = candidate.dump();
  } catch (const std::exception& e) {
    review.error = e.what();
  }
  return review;
}

// The UI, exporter and agent all save through this path. On a canonical
// document only the wall-clock stamp can differ after an untouched save.
// Compare the byte ranges around that one field. This avoids parsing a large
// arrangement again and keeps the full byte comparison for concurrency.
bool sameProjectContent(std::string_view stored, std::string_view next) {
  if (stored == next) return true;
  constexpr std::string_view marker = "\n  \"saved_at\": \"";
  constexpr std::size_t stampSize = sizeof("YYYY-MM-DDTHH:MM:SS") - 1;
  if (stored.size() != next.size()) return false;
  const auto key = next.find(marker);
  if (key == std::string_view::npos) return false;
  const auto first = key + marker.size();
  const auto last = first + stampSize;
  if (last >= next.size() || next[last] != '"' || next.substr(0, first) != stored.substr(0, first) ||
      next.substr(last) != stored.substr(last)) return false;
  for (auto i = first; i < last; ++i)
    if (stored[i] != next[i] && !(stored[i] >= '0' && stored[i] <= '9' && next[i] >= '0' && next[i] <= '9'))
      return false;
  return true;
}

// Everything in `document`, applied to the running session part by part (as
// undo does) instead of loading it, which would stop the music.
bool Session::replaceContents(const std::string& document, std::string& error) {
  auto module = std::make_unique<Module>();
  Session next(*module, paths_, config_);
  next.setBackground(true);
  next.setDocumentOnly(true);
  next.newProject(name_);
  if (!next.fromJson(document, error)) return false;
  stopMixPreview();
  const Values target = next.values_;
  restoreDoc(next.doc());
  for (TrackState& tr : tracks_)
    if (tr.hasVoice && tr.libraryId == 0) linkLibrary(tr);
  for (std::size_t i = 0; i < values_.size(); ++i) {
    if (values_[i] == target[i]) continue;
    const ParamRef ref{static_cast<uint16_t>(i / ParamStore::kPerScope), static_cast<uint16_t>(i % ParamStore::kPerScope)};
    if (paramInfo(ref)) setValue(ref, target[i]);
    else values_[i] = target[i];
  }
  editLabel_.clear();  // the parts named themselves; the caller names the whole
  markDirty();
  return true;
}

bool Session::adopt(const std::string& base, const std::string& next, const std::string& label, std::string& error) {
  if (take_ || review_) {
    error = "A recording is in progress in the program";
    return false;
  }
  commitEdit();
  std::string document = next;
  try {
    const auto local = reviewDocument(liveDocument());
    const auto before = reviewDocument(base);
    if (local != before) {
      std::vector<std::string> conflicts;
      const auto merged = mergeProjects(before, local, reviewDocument(next), conflicts);
      if (!conflicts.empty()) {
        error = "Changed in the program meanwhile: ";
        for (std::size_t i = 0; i < std::min<std::size_t>(3, conflicts.size()); ++i) error += (i ? ", " : "") + conflicts[i];
        error += ". Read the project again";
        return false;
      }
      validateProjectFields(merged);
      document = merged.dump();
    }
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
  if (!replaceContents(document, error)) return false;
  editLabel(label);
  commitEdit();
  return true;
}

const std::string& Session::liveDocument() {
  if (!dirty() && !diskText_.empty()) return diskText_;
  auto now = toJson();
  if (!sameProjectContent(liveText_, now)) liveText_ = std::move(now);
  return liveText_;
}

bool Session::attach(const std::string& name, const std::string& document, Saver save, std::string& error) {
  const std::string old = std::exchange(name_, name);
  if (!fromJson(document, error)) {
    name_ = old;
    return false;
  }
  diskText_ = document;
  recoveryText_.clear();
  saved_ = autosaved_ = values_;
  dirty_ = autosavedDirty_ = false;
  saver_ = std::move(save);
  return true;
}

bool Session::acceptExternal(const ExternalReview& review, std::string& error) {
  if (!review.ready()) {
    error = review.error.empty() ? "Overlapping edits cannot be merged" : review.error;
    return false;
  }
  if (take_ || review_) { error = "Finish the current recording first"; return false; }
  if (review.generation != projectGeneration_ || review.revision != revision() ||
      review.local != reviewDocument(toJson()).dump()) {
    error = review.snapshot ? "Local edits changed. Review again with Ctrl+T"
                            : review.packet ? "Local edits changed. Review again with Ctrl+P"
                                            : "Local edits changed. Review again with Ctrl+G";
    return false;
  }
  ProjectGuard guard(paths_.projectDir(name_));
  if (guard.fd < 0) { error = "Project folder busy or unavailable"; return false; }
  std::string incoming;
  if (saver_) incoming = diskText_;
  else if (review.disk.empty() ? changedOnDisk() : (!readFile(paths_.projectFile(name_), incoming) || incoming != review.disk)) {
    error = "The saved version changed. Review again with Ctrl+G";
    return false;
  }
  std::string recovery;
  if (hasRecovery(name_) && (!readFile(paths_.autosaveFile(name_), recovery) || recovery != recoveryText_)) {
    error = "New autosave found. Save your edits under a new name";
    return false;
  }
  if (review.packet) {
    try {
      detail::checkProposalLocked(*this, *review.packet);
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }

  if (review.snapshot) {
    if (review.local == review.candidate) {
      error = "These settings are already present";
      return false;
    }
    try {
      const auto& saved = *review.snapshot;
      const auto current = readVersion(*this, saved.info.id, saved.info.kind == VersionKind::Conflict);
      if (current.document != saved.document) throw std::invalid_argument("Version changed. Refresh before restoring");
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }

  commitEdit();
  if (!replaceContents(review.candidate, error)) return false;
  editLabel(review.snapshot ? "restore version" : review.packet ? "apply proposal" :
            review.merging ? "merge external changes" : "reload external changes");
  commitEdit();
  diskText_ = std::move(incoming);
  if (review.packet && !review.packet->info.archived) {
    // Archiving is just inbox housekeeping. If it fails, keep the proposal
    // visible and the accepted local edit intact.
    try {
      detail::moveProposalLocked(*this, review.packet->info.id, true);
    } catch (const std::exception&) {
      message_ = "Proposal applied. Could not archive it";
    }
  }
  if (review.merging) markDirty();
  else {
    recoveryText_.clear();
    saved_ = autosaved_ = values_;
    dirty_ = autosavedDirty_ = false;
  }
  return true;
}

bool Session::save(std::string& error) {
  if (name_.empty()) {
    error = "the project has no name";
    return false;
  }
  if (saver_) {
    auto text = toJson();
    if (sameProjectContent(diskText_, text)) return true;
    if (!saver_(text, error)) return false;
    diskText_ = std::move(text);
    return true;
  }
  ProjectGuard guard(paths_.projectDir(name_));
  if (guard.fd < 0) { error = "project folder busy or unavailable"; return false; }
  return saveLocked(error);
}

bool Session::saveLocked(std::string& error) {
  historyWarning_.clear();
  if (changedOnDisk()) { error = "Project changed on disk. Ctrl+G reviews edits, W saves a copy."; return false; }
  std::string recovery;
  if (hasRecovery(name_) && (!readFile(paths_.autosaveFile(name_), recovery) || recovery != recoveryText_)) {
    error = "Newer autosave found. Recover it or save under a new name.";
    return false;
  }
  auto text = toJson();
  if (!sameProjectContent(diskText_, text)) {
    const bool history = !diskText_.empty() && config_.previousSaves > 0;
    if (history) {
      try {
        detail::savePriorVersion(*this);
      } catch (const std::exception& e) {
        historyWarning_ = std::string("Could not archive previous save · ") + e.what();
      }
    }
    const auto write = diskText_.empty() ? writeNewFileAtomic : writeFileAtomic;
    if (!write(paths_.projectFile(name_), text, error)) return false;
    diskText_ = std::move(text);
    if (history && historyWarning_.empty()) {
      try {
        detail::trimVersions(*this);
      } catch (const std::exception& e) {
        historyWarning_ = std::string("Could not trim save history · ") + e.what();
      }
    }
  }
  conflictFile_.clear();
  conflictRevision_.clear();
  clearAutosave();
  saved_ = autosaved_ = values_;
  dirty_ = autosavedDirty_ = false;
  rememberLastProject();
  return true;
}

fs::path Session::freeConflictPath() const {
  const auto base = "project.conflict-" + std::to_string(getpid());
  std::error_code ec;
  for (int i = 0; i < 10000; ++i) {
    auto path = paths_.projectDir(name_) / (base + (i ? "-" + std::to_string(i) : "") + ".json");
    if (!fs::exists(fs::symlink_status(path, ec))) return path;
  }
  return {};
}

// After a save, the project holds the work of our own autosave. One from
// another session that nobody has looked at becomes a recovery file instead.
void Session::clearAutosave() {
  std::error_code ec;
  const auto path = paths_.autosaveFile(name_);
  if (std::string left; readFile(path, left) && left != recoveryText_ && !sameProjectContent(left, diskText_)) {
    const auto keep = freeConflictPath();
    if (!keep.empty()) fs::rename(path, keep, ec);
    if (keep.empty() || ec) historyWarning_ = "Kept an older autosave · " + path.string();
  } else {
    fs::remove(path, ec);
  }
  recoveryText_.clear();
  // Half-written files of a crash. A day is longer than any write takes.
  const auto old = fs::file_time_type::clock::now() - std::chrono::hours(24);
  for (const auto& entry : fs::directory_iterator(paths_.projectDir(name_), ec)) {
    std::error_code each;
    if (entry.path().filename().string().starts_with(".ion.writing-") && fs::is_regular_file(entry.symlink_status(each)) &&
        entry.last_write_time(each) < old && !each)
      fs::remove(entry.path(), each);
  }
}

bool Session::saveAs(const std::string& name, std::string& error) {
  if (!validProjectName(name)) {
    error = "names can use letters, digits, spaces, - _ and .";
    return false;
  }
  if (name == name_) return save(error);
  if (take_ || review_) {
    error = "finish the current take before saving a copy";
    return false;
  }
  const auto dest = paths_.projectDir(name);
  ProjectGuard guard(dest);
  if (guard.fd < 0) { error = "project folder busy or unavailable"; return false; }
  std::error_code ec;
  if (fs::exists(paths_.projectFile(name), ec) || fs::exists(paths_.autosaveFile(name), ec)) {
    error = "\"" + name + "\" already exists";
    return false;
  }
  const std::string old = name_;
  const auto source = paths_.projectDir(old);
  auto copy = [&](const fs::path& relative) {
    const auto from = source / relative;
    const auto to = dest / relative;
    if (fs::exists(to, ec)) {
      if (sameContent(from, to)) return true;
      error = "a different file already exists at " + to.string();
      return false;
    }
    return copyNewFile(from, to, error);
  };
  if (!old.empty()) {
    // Keep unreferenced takes, their sidecars and any collected samples too.
    for (const char* folder : {"samples", "recordings"}) {
      const auto from = source / folder;
      if (!fs::is_directory(from, ec)) continue;
      for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && !copy(it->path().lexically_relative(source))) return false;
      }
      if (ec) {
        error = "can't read " + from.string() + ": " + ec.message();
        return false;
      }
    }
    // An agent may keep relative media elsewhere in the project folder.
    auto media = [&](const std::string& path) {
      if (path.empty()) return true;
      const auto relative = expandHome(path).lexically_normal();
      if (relative.is_absolute() || *relative.begin() == ".." || *relative.begin() == "samples" ||
          *relative.begin() == "recordings" || !fs::is_regular_file(source / relative, ec)) return true;
      return copy(relative);
    };
    for (const auto& track : tracks_) {
      for (const auto& pad : track.pads) if (!builtinDrum(pad.sample) && !media(pad.sample)) return false;
      if (!media(track.frozen.file)) return false;
    }
    for (const auto& pattern : song().patterns)
      for (const auto& clip : pattern.clips) if (!media(clip.file)) return false;
    for (const auto& clip : song().clips) if (!media(clip.file)) return false;
  }
  name_ = name;
  auto original = std::exchange(diskText_, {});
  auto recovery = std::exchange(recoveryText_, {});
  if (!saveLocked(error)) {
    diskText_ = std::move(original);
    recoveryText_ = std::move(recovery);
    name_ = old;
    return false;
  }
  return true;
}

bool Session::writeAutosave(std::string& error) {
  ProjectGuard guard(paths_.projectDir(name_));
  if (guard.fd < 0) { error = "project folder busy or unavailable"; return false; }
  auto text = toJson();
  std::string recovery;
  if (changedOnDisk() || (hasRecovery(name_) && (!readFile(paths_.autosaveFile(name_), recovery) || recovery != recoveryText_))) {
    // Never reuse a previous session's recovery file, even after PID reuse.
    std::string existing;
    std::error_code ec;
    if (!conflictFile_.empty() &&
        (!fs::is_regular_file(fs::symlink_status(conflictFile_, ec)) || !readFile(conflictFile_, existing) ||
         revisionOf(existing) != conflictRevision_)) conflictFile_.clear();
    if (conflictFile_.empty()) {
      const auto path = freeConflictPath();
      if (path.empty()) {
        error = "Too many recovery files in the project folder";
        return false;
      }
      if (!writeNewFileAtomic(path, text, error)) return false;
      conflictFile_ = path;
    } else if (!writeFileAtomic(conflictFile_, text, error)) return false;
    conflictRevision_ = revisionOf(text);
    error = "external edit, preserved your work in " + conflictFile_.string() + " · Ctrl+T reviews versions";
    return true;
  }
  if (!writeFileAtomic(paths_.autosaveFile(name_), text, error)) return false;
  recoveryText_ = std::move(text);
  autosaved_ = values_;
  autosavedDirty_ = false;
  // So the next start comes back here and offers the recovery, even for a
  // sketch that was never saved.
  rememberLastProject();
  return true;
}

bool Session::hasRecovery(const std::string& name) const {
  if (saver_ && name == name_) return false;
  std::error_code ec;
  const fs::path autosave = paths_.autosaveFile(name);
  if (!fs::exists(autosave, ec)) return false;
  const fs::path project = paths_.projectFile(name);
  if (!fs::exists(project, ec)) return true;
  const auto recoveryTime = fs::last_write_time(autosave, ec);
  if (ec) return true;
  const auto savedTime = fs::last_write_time(project, ec);
  // Some removable drives round both updates to the same second. If
  // Studio completed a save it would have removed this recovery file.
  return ec || recoveryTime >= savedTime;
}

bool Session::recover(const std::string& name, std::string& error, const std::string* offered) {
  if (!validProjectName(name)) { error = "Invalid project name"; return false; }
  ProjectGuard guard(paths_.projectDir(name));
  if (guard.fd < 0) { error = "Project folder busy or unavailable"; return false; }
  std::string text;
  if (!readFile(paths_.autosaveFile(name), text)) {
    error = "no autosave for \"" + name + "\"";
    return false;
  }
  if (offered && (text != *offered || !hasRecovery(name) || changedOnDisk())) {
    error = "Project or autosave changed while the prompt was open";
    return false;
  }
  const std::string old = name_;
  name_ = name;  // name may be a reference to name_ on reload or recovery.
  if (!fromJson(text, error)) {
    name_ = old;
    return false;
  }
  diskText_.clear();
  readFile(paths_.projectFile(name), diskText_);
  recoveryText_ = std::move(text);
  // Recovered changes are unsaved: keep the project marked dirty.
  saved_ = Values(kValues);
  autosaved_ = values_;
  dirty_ = true;
  autosavedDirty_ = false;
  rememberLastProject();
  return true;
}

bool Session::discardRecovery(const std::string& offered, std::string& error) {
  if (name_.empty()) { error = "Choose a project first"; return false; }
  ProjectGuard guard(paths_.projectDir(name_));
  if (guard.fd < 0) { error = "Project folder busy or unavailable"; return false; }
  std::string current;
  const auto path = paths_.autosaveFile(name_);
  std::error_code ec;
  if (offered.empty() || changedOnDisk() || !hasRecovery(name_) || !fs::is_regular_file(fs::symlink_status(path, ec)) ||
      !readFile(path,current) || current != offered) {
    error = "Project or autosave changed · recovery file kept";
    return false;
  }
  if (!fs::remove(path, ec)) {
    error = "Could not remove recovery file · " + ec.message();
    return false;
  }
  recoveryText_.clear();
  return true;
}

std::vector<std::string> Session::listProjects() const {
  std::vector<std::pair<fs::file_time_type, std::string>> found;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(paths_.projectsDir, ec)) {
    if (!entry.is_directory()) continue;
    const std::string name = entry.path().filename().string();
    const fs::path f = paths_.projectFile(name);
    const fs::path a = paths_.autosaveFile(name);
    if (fs::exists(f, ec)) found.emplace_back(fs::last_write_time(f, ec), name);
    else if (fs::exists(a, ec)) found.emplace_back(fs::last_write_time(a, ec), name);
  }
  std::sort(found.begin(), found.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
  std::vector<std::string> names;
  for (auto& [time, name] : found) names.push_back(name);
  return names;
}

Session::ProjectSummary Session::projectSummary(const std::string& name) const {
  ProjectSummary out;
  std::string text;
  if (!readFile(paths_.projectFile(name), text) && !readFile(paths_.autosaveFile(name), text)) return out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return out;
  try {
    out.savedAt = j.value("saved_at", std::string());
    if (j.contains("tracks") && j["tracks"].is_array())
      for (const json& jt : j["tracks"]) {
        const int t = jt.value("track", 0) - 1;
        if (t < 0 || t >= kMaxTracks) continue;
        if (t >= static_cast<int>(out.tracks.size())) out.tracks.resize(static_cast<std::size_t>(t) + 1);
        auto& tr = out.tracks[static_cast<std::size_t>(t)];
        tr.engine = engineFromKey(jt.value("engine", std::string("none")).c_str());
        if (tr.engine != EngineType::None && jt.contains(engineKey(tr.engine)))
          tr.sound = jt[engineKey(tr.engine)].value("name", std::string());
      }
    if (j.contains("programs") && j["programs"].is_array()) out.programs = static_cast<int>(j["programs"].size());
    out.ok = true;
  } catch (const json::exception&) {
  }
  return out;
}

void Session::rememberLastProject() const {
  if (background_) return;
  toml::table t{{"last_project", name_}};
  std::ostringstream out;
  out << "# ion state; safe to delete.\n" << t << "\n";
  std::string error;
  writeFileAtomic(paths_.stateFile(), out.str(), error);
}

std::string Session::lastProject() const {
  toml::parse_result r = toml::parse_file(paths_.stateFile().string());
  if (!r) return {};
  return r.table()["last_project"].value_or(std::string());
}

std::string Session::freshName() const {
  const std::time_t t = std::time(nullptr);
  char date[16];
  std::tm local{};
  localtime_r(&t, &local);
  std::strftime(date, sizeof date, "%Y-%m-%d", &local);
  std::string base = std::string("sketch ") + date;
  std::string name = base;
  std::error_code ec;
  for (int n = 2; fs::exists(paths_.projectDir(name), ec); ++n) name = base + " " + std::to_string(n);
  return name;
}

}  // namespace ion
