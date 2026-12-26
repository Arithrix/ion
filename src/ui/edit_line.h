#pragma once
#include <functional>

#include "ui/screens.h"

namespace ion::ui {
// Keep UTF-8 character boundaries intact. The owner checkpoints a local
// edit immediately before the first byte changes.
bool editLine(Context& c, const ftxui::Event& event, std::string& line, size_t& caret, size_t limit,
              const std::string& tooLong, const std::function<void()>& checkpoint);
ftxui::Element linePane(Context& c, std::string& line, size_t& caret, bool& editing, const std::string& title,
                        const std::string& prompt);
}  // namespace ion::ui
