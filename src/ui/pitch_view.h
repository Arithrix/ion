#pragma once
#include <ftxui/dom/elements.hpp>
#include <span>

namespace ion::ui {

// Render notes in their sounding register. With a reference voicing, mark
// which pitches were added, which went away, and which are still held.
ftxui::Element pitchView(std::span<const int> notes, std::span<const int> reference, int width);
}  // namespace ion::ui
