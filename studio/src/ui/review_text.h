#pragma once
#include <algorithm>
#include <ftxui/screen/string.hpp>
#include <string>
#include <vector>

namespace ion::ui {
// Split only between UTF-8 glyphs. A long label, path or entire stack must
// remain inspectable on a compact terminal, even without spaces.
inline void wrapLine(std::vector<std::string>& lines, const std::string& s, int width) {
  width = std::max(8, width);
  std::string line;
  int length = 0;
  for (const auto& glyph : ftxui::Utf8ToGlyphs(s)) {
    const auto size = ftxui::string_width(glyph);
    if (length + size > width) {
      lines.push_back(std::move(line));
      line = "  ";
      length = 2;
    }
    line += glyph;
    length += size;
  }
  lines.push_back(std::move(line));
}
}  // namespace ion::ui
