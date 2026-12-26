#pragma once

#include <nlohmann/json_fwd.hpp>

#include "studio/song.h"

namespace ion {
nlohmann::json grooveReport(const Song& song, const nlohmann::json& options);
void grooveEdit(Song& song, const nlohmann::json& op);
}  // namespace ion
