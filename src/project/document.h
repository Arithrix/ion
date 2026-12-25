#pragma once

#include <string_view>
#include <nlohmann/json_fwd.hpp>

namespace ion {
// Reject duplicate object keys and excessive nesting at the parser boundary.
// Preflight the synth, mixer and recording sections before changing a Session.
// The song has a separate typed reader in studio/song_json.cpp.
nlohmann::json parseDocument(std::string_view text);
void validateProjectFields(const nlohmann::json& root);
}  // namespace ion
