#pragma once

#include <nlohmann/json_fwd.hpp>

#include "studio/chord_read.h"

namespace ion {
// Both the CLI and a staged edit resolve sources using the same bounds.
ChordSource chordSource(const Song& song, const nlohmann::json& fields);
nlohmann::json chordReadReport(const Song& song, const nlohmann::json& fields);
void chordReadEdit(Song& song, const nlohmann::json& op);
}  // namespace ion
