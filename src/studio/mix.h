#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "engine/fx/effect.h"

namespace ion {
class Session;

inline constexpr int kMaxMixes = 16;
enum class MixPart { All, Levels, Sends, Eq, Stereo, Dynamics, Fx, Count };
std::string_view mixPartKey(MixPart part);
MixPart mixPartFor(ParamRef ref);
struct MixSelection {
  int scope = -1;  // -1 selects all scopes
  MixPart part = MixPart::All;
  float amount = 1;
};
using MixValues = std::array<std::array<float, kEngineParamBase>, kScopeCount>;
struct SavedMix {
  std::string name;
  int tracks = kNewTracks;  // how many the song had
  std::array<std::array<EffectType, kInsertSlots>, kScopeCount> inserts{};
  MixValues params{};
  bool operator==(const SavedMix&) const = default;
};
using MixBank = std::vector<SavedMix>;

struct MixDifference {
  ParamRef ref;
  float before, after;
  bool automated;
};
struct MixComparison {
  std::vector<MixDifference> changes;
  std::vector<std::string> skipped;
};

SavedMix captureMix(const Session& session, const std::string& name);
int mixIndex(const MixBank& bank, std::string_view name);
MixComparison compareMix(const Session& session, const SavedMix& mix, MixSelection range = {});
nlohmann::json writeMixes(const MixBank& bank);
MixBank readMixes(const nlohmann::json& array);
void patchMix(SavedMix& mix, const nlohmann::json& params);
float mixValue(const ParamInfo& info, float a, float b, float amount) noexcept;

// Immutable control-thread data. A NaN means the live control still owns
// this value. Neither an audition nor its removal touches the parameter store.
struct MixPreview {
  MixValues targets;
  float amount = 1;
  MixPreview* next = nullptr;  // only used after retirement
};
std::unique_ptr<MixPreview> makeMixPreview(const Session& session, const SavedMix& mix, MixSelection range);

class MixAudition {
 public:
  ~MixAudition();
  MixPreview* exchange(MixPreview* next) noexcept;
  void retire(MixPreview* old) noexcept;
  void reclaim() noexcept;
  const MixPreview* current() const noexcept { return current_; }

 private:
  MixPreview* current_ = nullptr;
  std::atomic<MixPreview*> retired_{nullptr};
};
}  // namespace ion
