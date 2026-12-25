#pragma once
#include <optional>
#include <string>

#include "core/params.h"

namespace ion {
class Session;
struct Polyphony {
  int current = 0, maximum = 0;
  std::optional<ParamRef> voices, mono;
  std::string warning(int needed) const;
};
Polyphony polyphony(const Session& s, int track);
// Raise, never reduce, the user's voice allocation. No change if the requested
// count isn't possible on this instrument.
bool fitVoices(Session& s, int track, int needed);
}  // namespace ion
