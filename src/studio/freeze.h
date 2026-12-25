#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include "project/session.h"
#include "studio/print.h"

namespace ion {
// Records what a frozen track plays (see session_freeze.cpp): its instrument
// and clips over the whole song, before effects, with no other track sounding.
struct FreezeJob {
  int track = 0;
  std::string key, document;
  PrintSource source;
};
FreezeJob planFreeze(const Session& session, int track);  // throws with the reason if it can't be
// Runs away from the session, on any thread, in a process of its own.
FrozenAudio renderFreeze(const std::filesystem::path& renderer, const std::string& project,
                         const std::filesystem::path& folder, const FreezeJob& job, const std::atomic<bool>& cancel);
// Removes recordings no track uses any more, once undo is unlikely to want them.
void pruneFrozen(const Session& session);
}  // namespace ion
