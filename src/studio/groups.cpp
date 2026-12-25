#include "studio/groups.h"

#include <algorithm>
#include <cmath>

namespace ion {
namespace {
float crossfade(std::size_t i) noexcept {
  return static_cast<float>(i + 1) / static_cast<float>(kBlockSize);
}
}  // namespace

void GroupRouting::prepare(const Controls& values, int tracks) noexcept {
  // Solo is a union. Soloing a group opens its members, soloing a member
  // opens its parent, and explicit mutes still win on either strip.
  bool anySolo = false;
  std::array<bool, kGroupCount> groupSolo{}, childSolo{};
  for (int g = 0; g < kGroupCount; ++g) {
    inputs_[g] = {};
    groupSolo[g] = values[kFirstGroup + g][kSolo] >= .5f;
    anySolo |= groupSolo[g];
  }
  for (int t = 0; t < tracks; ++t) {
    auto& route = routes_[t];
    const float destination = values[t][kOutput];
    const auto next = std::isfinite(destination)
                          ? static_cast<int>(std::clamp(destination, 0.f, static_cast<float>(kGroupCount)) + .5f)
                          : 0;
    route.from = first_ ? next : route.to;
    route.to = next;
    if (values[t][kSolo] >= .5f) {
      anySolo = true;
      if (route.to) childSolo[route.to - 1] = true;
    }
  }
  first_ = false;
  for (int g = 0; g < kGroupCount; ++g) {
    const bool allowed = !anySolo || groupSolo[g] || childSolo[g];
    audible_[g] = allowed && values[kFirstGroup + g][kMute] < .5f;
  }
  for (int t = 0; t < tracks; ++t) {
    auto& route = routes_[t];
    const bool selected = !anySolo || values[t][kSolo] >= .5f || (route.to && groupSolo[route.to - 1]);
    route.audible = selected && values[t][kMute] < .5f;
    // Keep the parent's input and track meters alive while muting the group,
    // but don't leak a new wet signal via a child's pre-fader send.
    route.sends = route.audible && (!route.to || audible_[route.to - 1]);
  }
}

void GroupRouting::sum(int index, const float* l, const float* r, float* masterL, float* masterR) noexcept {
  const auto& route = routes_[index];
  float* toL = route.to ? inputs_[route.to - 1].left.data() : masterL;
  float* toR = route.to ? inputs_[route.to - 1].right.data() : masterR;
  if (route.from == route.to) {
    for (std::size_t i = 0; i < kBlockSize; ++i) {
      toL[i] += l[i];
      toR[i] += r[i];
    }
    return;
  }
  float* fromL = route.from ? inputs_[route.from - 1].left.data() : masterL;
  float* fromR = route.from ? inputs_[route.from - 1].right.data() : masterR;
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    const float mix = crossfade(i);
    toL[i] += l[i] * mix;
    toR[i] += r[i] * mix;
    fromL[i] += l[i] * (1.f - mix);
    fromR[i] += r[i] * (1.f - mix);
  }
}

void GroupRouting::directOnly(int index, float* stereo) const noexcept {
  const auto& route = routes_[index];
  if (!route.to && !route.from) return;
  if (route.to && route.from) {
    std::fill_n(stereo, 2 * kBlockSize, 0.f);
    return;
  }
  for (std::size_t i = 0; i < kBlockSize; ++i) {
    const float gain = route.to ? 1.f - crossfade(i) : crossfade(i);
    stereo[2 * i] *= gain;
    stereo[2 * i + 1] *= gain;
  }
}

}  // namespace ion
