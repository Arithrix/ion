#include "ui/edit_line.h"

#include <algorithm>
#include <ftxui/screen/string.hpp>

namespace ion::ui {
namespace {
using namespace ftxui;
bool continuation(char ch) {
  return (static_cast<unsigned char>(ch) & 0xc0) == 0x80;
}
size_t previous(const std::string& text, size_t pos) {
  if (pos == 0) return 0;
  --pos;
  while (pos > 0 && continuation(text[pos])) --pos;
  return pos;
}
size_t next(const std::string& text, size_t pos) {
  if (pos >= text.size()) return text.size();
  ++pos;
  while (pos < text.size() && continuation(text[pos])) ++pos;
  return pos;
}
bool sep(char ch) {
  return ch == ' ' || ch == '|';
}
size_t prevWord(const std::string& text, size_t pos) {
  while (pos && sep(text[pos - 1])) --pos;
  while (pos && !sep(text[pos - 1])) --pos;
  return pos;
}
size_t nextWord(const std::string& text, size_t pos) {
  while (pos < text.size() && !sep(text[pos])) ++pos;
  while (pos < text.size() && sep(text[pos])) ++pos;
  return pos;
}
}  // namespace
bool editLine(Context& c, const Event& e, std::string& l, size_t& pos, size_t limit, const std::string& tooLong,
              const std::function<void()>& checkpoint) {
  if (e == Event::Home || e == Event::CtrlA)
    pos = 0;
  else if (e == Event::End || e == Event::CtrlE)
    pos = l.size();
  else if (e == Event::ArrowLeft)
    pos = previous(l, pos);
  else if (e == Event::ArrowRight)
    pos = next(l, pos);
  else if (e == Event::ArrowLeftCtrl || e == Event::ArrowUp)
    pos = prevWord(l, pos);
  else if (e == Event::ArrowRightCtrl || e == Event::ArrowDown)
    pos = nextWord(l, pos);
  else if (e == Event::CtrlU) {
    if (!l.empty()) {
      checkpoint();
      l.clear();
      pos = 0;
    }
  } else if ((e == Event::Backspace || e == Event::CtrlW) && pos > 0) {
    checkpoint();
    auto last = e == Event::CtrlW ? prevWord(l, pos) : previous(l, pos);
    l.erase(last, pos - last);
    pos = last;
  } else if (e == Event::Delete && pos < l.size()) {
    checkpoint();
    l.erase(pos, next(l, pos) - pos);
  } else if (e.is_character()) {
    auto bytes = e.character();
    if (l.size() + bytes.size() > limit)
      c.flash = tooLong;
    else if (!bytes.empty() &&
             std::none_of(bytes.begin(), bytes.end(), [](unsigned char ch) { return ch < 32 || ch == 127; })) {
      checkpoint();
      l.insert(pos, bytes);
      pos += bytes.size();
    }
  }
  return true;
}

Element linePane(Context& c, std::string& s, size_t& caret, bool& editing, const std::string& title,
                 const std::string& prompt) {
  const int width = std::max(8, c.width - 6);
  const auto cursor = caret;
  size_t first = cursor, last = next(s, cursor);
  auto glyph = [&](size_t i) { return s.substr(i, next(s, i) - i); };
  std::string cursorGlyph = cursor < s.size() ? glyph(cursor) : " ";
  int room = width - std::max(1, string_width(cursorGlyph));
  while (first > 0) {
    auto prev = previous(s, first);
    int w = string_width(glyph(prev));
    if (room - w < (cursor < s.size() ? width / 3 : 0)) break;
    first = prev;
    room -= w;
  }
  while (last < s.size()) {
    int w = string_width(glyph(last));
    if (w > room) break;
    last = next(s, last);
    room -= w;
  }
  while (room > 0 && first > 0) {
    auto prev = previous(s, first);
    int w = string_width(glyph(prev));
    if (w > room) break;
    first = prev;
    room -= w;
  }
  Elements row = {text(first ? "‹" : " ") | color(palette::dim),
                  text(s.substr(first, cursor - first)) | color(palette::text)};
  auto head = text(cursorGlyph);
  if (editing) head = head | bgcolor(palette::accent) | color(palette::bg);
  row.push_back(head);
  if (s.empty())
    row.push_back(text(fit(prompt, width - 1)) | color(palette::dim));
  else
    row.push_back(text(s.substr(next(s, cursor), last - next(s, cursor))) | color(palette::text));
  row.push_back(filler());
  row.push_back(text(last < s.size() ? "›" : " ") | color(palette::dim));
  ion::ui::Hit h;
  h.open.reset();
  h.wheel = Hit::Wheel::None;
  h.at = [&editing, &s, &caret, first, last](Context&, int x, int) {
    editing = true;
    const auto& line = s;
    auto pos = std::min(first, line.size());
    for (int i = 1; i < x && pos < std::min(last, line.size());) {
      auto end = next(line, pos);
      i += string_width(line.substr(pos, end - pos));
      if (i <= x) pos = end;
    }
    caret = pos;
  };
  return pane(title, c.hit(hbox(row), std::move(h)), editing);
}

}  // namespace ion::ui
