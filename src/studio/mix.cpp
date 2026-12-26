#include "studio/mix.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <utility>

#include "project/session.h"
#include "studio/controls.h"

namespace ion {
using nlohmann::json;
namespace {
void check(bool ok, const std::string& message) {
  if (!ok) throw std::invalid_argument(message);
}
void checkName(std::string_view name) {
  check(!name.empty() && name.size() <= 48 && name.front() != ' ' && name.back() != ' ' &&
            std::none_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }),
        "Mix name needs 1–48 bytes without outer spaces or control characters");
}
void checkRange(MixSelection range) {
  check(range.scope >= -1 && range.scope < kScopeCount && range.part >= MixPart::All && range.part < MixPart::Count &&
            range.amount >= 0 && range.amount <= 1,
        "Invalid mix scope, part or amount");
}

std::string slotKey(int scope, int slot) {
  return scopeKey(scope) + ".fx" + std::to_string(slot + 1);
}

// Enumerate by the layout stored with a mix, even if the active rack has changed.
template <typename F>
void eachControl(const SavedMix& mix, F f) {
  for (int i = 0; i < kScopeCount; i = nextScope(i, mix.tracks)) {
    for (uint16_t k = 0; k < kMixerParamCount; ++k)
      if (const ParamRef ref{static_cast<uint16_t>(i), k}; routedControl(ref)) f(ref, mixerParams()[k]);
    for (int slot = 0; slot < kInsertSlots; ++slot) {
      auto type = mix.inserts[i][slot];
      if (type == EffectType::None) continue;
      const bool fixed = isReturn(i) && slot == 0;
      if (!fixed) f(insertOnRef(i, slot), insertOnInfo());
      int k = 0;
      for (const auto& info : effectParams(type)) {
        const auto ref = insertParamRef(i, slot, k++);
        if (!fixed || std::string_view(info.key) != "mix") f(ref, info);
      }
    }
  }
}

template <typename F>
void matching(const Session& s, const SavedMix& mix, MixSelection range, F f) {
  checkRange(range);
  eachControl(mix, [&](ParamRef ref, const ParamInfo& info) {
    if (range.scope != -1 && range.scope != ref.scope) return;
    if (isTrack(ref.scope) && ref.scope >= s.trackCount()) return;
    if (range.part != MixPart::All && range.part != mixPartFor(ref)) return;
    if (ref.isInsert() && s.insert(ref.scope, ref.slot()) != mix.inserts[ref.scope][ref.slot()]) return;
    f(ref, info, mix.params[ref.scope][ref.index]);
  });
}
void assignValues(SavedMix& mix, const json& values, bool complete) {
  check(values.is_object(), "Mix params must be an object");
  // A mix written before groups has none of the new controls. Fill in an
  // exact neutral extension. A partially missing current mix is still invalid.
  bool legacy = complete;
  if (legacy) {
    for (auto it = values.begin(); it != values.end(); ++it)
      if (it.key().starts_with("group") || it.key().ends_with(".output")) {
        legacy = false;
        break;
      }
    for (int i = kFirstGroup; i < kScopeCount; ++i)
      for (auto type : mix.inserts[i])
        if (type != EffectType::None) legacy = false;
  }
  std::size_t count = 0;
  eachControl(mix, [&](ParamRef ref, const ParamInfo& info) {
    const auto key = paramKey(ref, info);
    auto it = values.find(key);
    if (it == values.end()) {
      if (legacy && (isGroup(ref.scope) || ref.index == kOutput)) {
        mix.params[ref.scope][ref.index] = info.def;
        return;
      }
      if (complete) throw std::invalid_argument("Missing mix value " + key);
      return;
    }
    check(it->is_number(), "Expected a number for mix parameter " + key);
    float value = it->get<float>();
    check(std::isfinite(value) && clampValue(info, value) == value, "Invalid mix value for " + key);
    mix.params[ref.scope][ref.index] = value;
    ++count;
  });
  if (count != values.size()) {
    std::set<std::string> names;
    eachControl(mix, [&](ParamRef ref, const ParamInfo& info) { names.insert(paramKey(ref, info)); });
    for (auto it = values.begin(); it != values.end(); ++it)
      check(names.contains(it.key()), "Unknown mix parameter " + it.key());
    throw std::invalid_argument("Invalid mix parameters");
  }
}
}  // namespace

std::string_view mixPartKey(MixPart part) {
  constexpr std::string_view keys[]{"all", "levels", "sends", "eq", "stereo", "dynamics", "fx"};
  static_assert(std::size(keys) == static_cast<int>(MixPart::Count));
  return part >= MixPart::All && part < MixPart::Count ? keys[static_cast<int>(part)] : "";
}
MixPart mixPartFor(ParamRef ref) {
  if (ref.isInsert()) return MixPart::Fx;
  if (ref.index >= kEqBypass && ref.index <= kLpFreq) return MixPart::Eq;
  if ((ref.index >= kSendA && ref.index <= kSendPre) || ref.index == kOutput) return MixPart::Sends;
  if (ref.index >= kWidth && ref.index <= kPolarity) return MixPart::Stereo;
  if (ref.index >= kDuckSource) return MixPart::Dynamics;
  return MixPart::Levels;
}
int mixIndex(const MixBank& bank, std::string_view name) {
  for (std::size_t i = 0; i < bank.size(); ++i)
    if (bank[i].name == name) return static_cast<int>(i);
  return -1;
}
SavedMix captureMix(const Session& s, const std::string& name) {
  checkName(name);
  SavedMix result;
  result.name = name;
  result.tracks = s.trackCount();
  for (int i = 0; i < kScopeCount; i = nextScope(i, result.tracks))
    for (int j = 0; j < kInsertSlots; ++j) result.inserts[i][j] = s.insert(i, j);
  eachControl(result, [&](ParamRef ref, const ParamInfo&) { result.params[ref.scope][ref.index] = s.param(ref); });
  return result;
}
void patchMix(SavedMix& mix, const json& params) {
  auto next = mix;
  assignValues(next, params, false);
  mix = std::move(next);
}

float mixValue(const ParamInfo& info, float a, float b, float amount) noexcept {
  if (amount <= 0 || a == b) return a;
  if (amount >= 1) return b;
  if (info.curve == Curve::Choice || info.curve == Curve::Toggle) return amount < .5f ? a : b;
  if (info.curve == Curve::Linear) return std::lerp(a, b, amount);
  // Follow the same control travel as the faders and frequency knobs.
  float value = fromNormalized(info, std::lerp(toNormalized(info, a), toNormalized(info, b), amount));
  return std::clamp(value, std::min(a, b), std::max(a, b));
}
MixComparison compareMix(const Session& s, const SavedMix& mix, MixSelection range) {
  MixComparison result;
  if (range.part == MixPart::All || range.part == MixPart::Fx)
    for (int i = 0; i < kScopeCount; i = nextScope(i, std::min(mix.tracks, s.trackCount()))) {
      if (range.scope != -1 && range.scope != i) continue;
      for (int j = 0; j < kInsertSlots; ++j)
        if (s.insert(i, j) != mix.inserts[i][j]) result.skipped.push_back(slotKey(i, j));
    }
  std::set<std::string_view> automated;
  auto scan = [&](const auto& lanes) {
    for (const auto& lane : lanes)
      if (lane.enabled && !lane.points.empty()) automated.insert(lane.target);
  };
  scan(s.song().lanes);
  for (const auto& p : s.song().patterns) scan(p.lanes);
  matching(s, mix, range, [&](ParamRef ref, const ParamInfo& info, float to) {
    const float from = s.param(ref), value = mixValue(info, from, to, range.amount);
    if (value != from)
      result.changes.push_back({ref, from, value, !automated.empty() && automated.contains(paramKey(ref, info))});
  });
  return result;
}
std::unique_ptr<MixPreview> makeMixPreview(const Session& s, const SavedMix& mix, MixSelection range) {
  auto preview = std::make_unique<MixPreview>();
  for (auto& strip : preview->targets) strip.fill(std::numeric_limits<float>::quiet_NaN());
  preview->amount = range.amount;
  matching(s, mix, range,
           [&](ParamRef ref, const ParamInfo&, float to) { preview->targets[ref.scope][ref.index] = to; });
  return preview;
}

json writeMixes(const MixBank& bank) {
  auto result = json::array();
  for (const auto& mix : bank) {
    auto inserts = json::object();
    for (int i = 0; i < kScopeCount; i = nextScope(i, mix.tracks))
      for (int j = 0; j < kInsertSlots; ++j)
        if (mix.inserts[i][j] != EffectType::None) inserts[slotKey(i, j)] = effectKey(mix.inserts[i][j]);
    auto params = json::object();
    eachControl(mix, [&](ParamRef ref, const ParamInfo& info) {
      params[paramKey(ref, info)] = mix.params[ref.scope][ref.index];
    });
    result.push_back({{"name", mix.name}, {"inserts", std::move(inserts)}, {"params", std::move(params)}});
  }
  return result;
}
MixBank readMixes(const json& array) {
  check(array.is_array() && array.size() <= kMaxMixes, "Expected at most 16 saved mixes");
  MixBank result;
  result.reserve(array.size());
  for (const auto& item : array) {
    SavedMix mix;
    check(item.is_object() && item.size() == 3 && item.contains("name") && item.contains("inserts") &&
              item.contains("params"),
          "A saved mix needs name, inserts and params");
    mix.name = item.at("name").get<std::string>();
    checkName(mix.name);
    check(mixIndex(result, mix.name) < 0, "Duplicate saved mix " + mix.name);
    const auto& inserts = item.at("inserts");
    mix.tracks = 1;
    for (const auto& [key, value] : item.at("params").items())
      if (const auto dot = key.find('.'); key.starts_with("track") && dot != key.npos)
        mix.tracks = std::max(mix.tracks, trackNumber(std::string_view(key).substr(5, dot - 5)));
    check(inserts.is_object(), "Mix inserts must be an object");
    std::size_t count = 0;
    for (int i = 0; i < kScopeCount; i = nextScope(i, mix.tracks))
      for (int j = 0; j < kInsertSlots; ++j) {
        const auto key = slotKey(i, j);
        if (!inserts.contains(key)) continue;
        const auto type = inserts.at(key).get<std::string>();
        const auto effect = effectFromKey(type.c_str());
        check(effect != EffectType::None && type == effectKey(effect), "Invalid mix effect " + type);
        mix.inserts[i][j] = effect;
        ++count;
      }
    check(count == inserts.size() && mix.inserts[kDelayScope][0] == EffectType::Delay &&
              mix.inserts[kReverbScope][0] == EffectType::Reverb,
          "Invalid saved mix rack");
    assignValues(mix, item.at("params"), true);
    result.push_back(std::move(mix));
  }
  return result;
}

MixAudition::~MixAudition() {
  delete current_;
  reclaim();
}
MixPreview* MixAudition::exchange(MixPreview* next) noexcept {
  return std::exchange(current_, next);
}
void MixAudition::retire(MixPreview* old) noexcept {
  if (!old) return;
  old->next = retired_.load();
  while (!retired_.compare_exchange_weak(old->next, old)) {
  }
}
void MixAudition::reclaim() noexcept {
  auto* p = retired_.exchange(nullptr);
  while (p) {
    auto* next = p->next;
    delete p;
    p = next;
  }
}

const SavedMix& Session::savedMix(const std::string& name) const {
  const int index = mixIndex(*mixes_, name);
  if (index < 0) throw std::invalid_argument("No saved mix named " + name);
  return (*mixes_)[index];
}
void Session::storeMix(SavedMix mix, bool replace) {
  checkName(mix.name);
  const int index = mixIndex(*mixes_, mix.name);
  check(index < 0 || replace, "Mix already exists. Use a new name or replace explicitly");
  if (index >= 0 && (*mixes_)[index] == mix) return;
  check(index >= 0 || mixes_->size() < kMaxMixes, "All 16 mix slots are occupied");
  auto bank = std::make_shared<MixBank>(*mixes_);
  editLabel("Store mix · " + mix.name);
  if (index < 0)
    bank->push_back(std::move(mix));
  else
    (*bank)[index] = std::move(mix);
  stopMixPreview();
  mixes_ = std::move(bank);
  markDirty();
}
void Session::renameMix(const std::string& name, const std::string& next) {
  checkName(next);
  savedMix(name);
  if (name == next) return;
  check(mixIndex(*mixes_, next) < 0, "Mix name already in use");
  auto bank = std::make_shared<MixBank>(*mixes_);
  (*bank)[mixIndex(*mixes_, name)].name = next;
  editLabel("Rename mix · " + name);
  stopMixPreview();
  mixes_ = std::move(bank);
  markDirty();
}
void Session::removeMix(const std::string& name) {
  savedMix(name);
  auto bank = std::make_shared<MixBank>(*mixes_);
  bank->erase(bank->begin() + mixIndex(*mixes_, name));
  editLabel("Delete mix · " + name);
  stopMixPreview();
  mixes_ = std::move(bank);
  markDirty();
}
void Session::recallMix(const std::string& name, MixSelection range, bool allowPartial) {
  const auto result = compareMix(*this, savedMix(name), range);
  if (!allowPartial && !result.skipped.empty())
    throw std::invalid_argument("Different insert at " + result.skipped.front() +
                                ". Select a narrower scope or part, or enable allow_partial");
  if (!result.changes.empty()) {
    editLabel("Recall mix · " + name);
    for (const auto& change : result.changes) setParam(change.ref, change.after);
  }
  stopMixPreview();
}
void Session::previewMix(const std::string& name, MixSelection range) {
  startMixPreview(makeMixPreview(*this, savedMix(name), range));
}
void Session::startMixPreview(std::unique_ptr<MixPreview> preview) {
  Command cmd;
  cmd.type = Command::Type::MixPreview;
  cmd.mix = preview.release();
  send(cmd);
  previewMix_ = true;
}
void Session::stopMixPreview() {
  if (!previewMix_) return;
  Command cmd;
  cmd.type = Command::Type::MixPreview;
  send(cmd);
  previewMix_ = false;
}
void Session::swapMixInserts(int scope, int a, int b) {
  if (mixes_->empty()) return;
  auto bank = std::make_shared<MixBank>(*mixes_);
  for (auto& mix : *bank) {
    std::swap(mix.inserts[scope][a], mix.inserts[scope][b]);
    auto& values = mix.params[scope];
    for (int i = 0; i < kInsertStride; ++i)
      std::swap(values[insertOnRef(scope, a).index + i], values[insertOnRef(scope, b).index + i]);
  }
  if (*bank != *mixes_) mixes_ = std::move(bank);
}
}  // namespace ion
