#include "studio/polyphony.h"

#include <algorithm>

#include "project/session.h"
#include "studio/controls.h"

namespace ion {
Polyphony polyphony(const Session& s, int track) {
  const auto type = s.track(track).engine;
  Polyphony result;
  if (type == EngineType::None || type == EngineType::Drum) return result;
  if (type == EngineType::Acid) {
    result.current = result.maximum = 1;
    return result;
  }
  auto prefix = scopeKey(track) + "." + engineKey(type) + ".";
  result.voices = findControl(s, prefix + "poly");
  result.mono = findControl(s, prefix + "mono");
  if (result.voices) {
    result.current = static_cast<int>(s.param(*result.voices));
    result.maximum = static_cast<int>(s.paramInfo(*result.voices)->max);
  }
  if (result.mono && s.param(*result.mono) >= .5f) result.current = 1;
  return result;
}
std::string Polyphony::warning(int needed) const {
  if (!current || current >= needed) return {};
  return std::to_string(needed) + " tones / " + std::to_string(current) + " voices · " +
         (needed > maximum ? "try FM or fewer tones" : "F4 fits voices");
}
bool fitVoices(Session& s, int track, int needed) {
  auto p = polyphony(s, track);
  if (!p.voices || needed <= p.current || needed > p.maximum) return false;
  if (p.mono) s.setParam(*p.mono, 0);
  s.setParam(*p.voices, std::max(s.param(*p.voices), static_cast<float>(needed)));
  return true;
}
}  // namespace ion
