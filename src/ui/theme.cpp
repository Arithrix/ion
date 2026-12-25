#include "ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>
#include <ftxui/screen/string.hpp>

namespace ion::ui {

using namespace ftxui;

Color engineColor(EngineType type) {
  switch (type) {
    case EngineType::Drum: return palette::accent;
    case EngineType::Fm: return palette::value;
    case EngineType::Sampler: return palette::lilac;
    case EngineType::Plaits: return palette::green;
    case EngineType::Acid: return palette::acid;
    case EngineType::Chip: return palette::chip;
    case EngineType::None: break;
  }
  return palette::faint;
}

Element pane(const std::string& title, Element content, Color borderColor) {
  const bool lit = !(borderColor == palette::border);
  return window(text(" " + title + " ") | bold | ftxui::color(lit ? borderColor : palette::dim),
                std::move(content) | ftxui::color(palette::text)) |
         ftxui::color(borderColor);
}

Element pane(const std::string& title, Element content, bool focused) {
  return pane(title, std::move(content), focused ? palette::accent : palette::border);
}

namespace {
class ScrollList : public Node {
 public:
  ScrollList(Elements rows, int selected, int& first) : Node(std::move(rows)), selected_(selected), first_(first) {}

  void ComputeRequirement() override {
    requirement_ = Requirement{};
    for (auto& row : children_) {
      row->ComputeRequirement();
      requirement_.min_x = std::max(requirement_.min_x, row->requirement().min_x);
      requirement_.min_y += row->requirement().min_y;
    }
    requirement_.flex_grow_y = requirement_.flex_shrink_y = 1;
  }

  void SetBox(Box box) override {
    Node::SetBox(box);
    const int count = static_cast<int>(children_.size());
    const int height = box.y_max - box.y_min + 1;
    const auto tall = [&](int i) { return children_[static_cast<std::size_t>(i)]->requirement().min_y; };
    if (requirement_.min_y <= height || height <= 0) {
      first_ = 0;
      last_ = height <= 0 ? 0 : count;
    } else {
      // The furthest row that still leaves the space full, then the selected
      // row with one of context on each side.
      int most = count, room = height;
      while (most > 0 && tall(most - 1) <= room) room -= tall(--most);
      const int at = std::clamp(selected_, 0, count - 1);
      int least = std::min(at + 2, count);
      room = height;
      while (least > 0 && tall(least - 1) <= room) room -= tall(--least);
      least = std::min(least, at);
      first_ = std::clamp(std::clamp(first_, least, std::max(least, at - 1)), 0, most);
      room = height;
      last_ = first_;
      while (last_ < count && tall(last_) <= room) room -= tall(last_++);
      --box.x_max;
    }
    for (int i = first_; i < last_; ++i) {
      box.y_max = box.y_min + tall(i) - 1;
      children_[static_cast<std::size_t>(i)]->SetBox(box);
      box.y_min = box.y_max + 1;
    }
  }

  void Render(Screen& screen) override {
    for (int i = first_; i < last_; ++i) children_[static_cast<std::size_t>(i)]->Render(screen);
    const int count = static_cast<int>(children_.size()), height = box_.y_max - box_.y_min + 1;
    if (last_ - first_ >= count || height <= 0) return;
    const int size = std::max(1, height * (last_ - first_) / count);
    const int top = (height - size) * first_ / std::max(1, count - (last_ - first_));
    for (int y = 0; y < height; ++y) {
      auto& cell = screen.CellAt(box_.x_max, box_.y_min + y);
      cell.character = y >= top && y < top + size ? "┃" : "│";
      cell.foreground_color = y >= top && y < top + size ? palette::dim : palette::borderSubtle;
    }
  }

 private:
  int selected_, last_ = 0;
  int& first_;
};
}  // namespace

Element scrollList(Elements rows, int selected, int& first) {
  return std::make_shared<ScrollList>(std::move(rows), selected, first);
}

float toDb(float linear) { return linear > 1e-6f ? 20.0f * std::log10(linear) : -120.0f; }

std::string dbText(float linear) {
  const float db = toDb(linear);
  if (db < -90.0f) return "−∞";
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(db));
  std::string s = buf;
  if (s[0] == '-') s = "−" + s.substr(1);
  return s;
}

namespace {

std::string bars(int eighths, int width, std::string& rest) {
  static const char* partial[] = {"", "▏", "▎", "▍", "▌", "▋", "▊", "▉"};
  std::string on;
  for (int i = 0; i < eighths / 8; ++i) on += "█";
  const int r = eighths % 8;
  if (r) on += partial[r];
  const int used = eighths / 8 + (r ? 1 : 0);
  rest.clear();
  for (int i = used; i < width; ++i) rest += "░";
  return on;
}

}  // namespace


Element valueBar(float n, int width, Color fill, bool selected, float marker) {
  std::string off;
  const std::string on =
      bars(static_cast<int>(std::lround(std::clamp(n, 0.0f, 1.0f) * static_cast<float>(width * 8))), width, off);
  if (marker < 0 || width < 2)
    return hbox({text(on) | ftxui::color(selected ? palette::bg : fill),
                 text(off) | ftxui::color(selected ? palette::selectedOff : palette::border)});
  // Where modulation has the value now: one cell, in the modulation colour (D-58).
  std::vector<std::string> cells;
  for (const std::string* part : std::initializer_list<const std::string*>{&on, &off})
    for (std::size_t i = 0; i < part->size();) {
      const std::size_t len = (static_cast<unsigned char>((*part)[i]) & 0xE0) == 0xE0 ? 3 : 1;
      cells.push_back(part->substr(i, len));
      i += len;
    }
  const int onCells = static_cast<int>(cells.size()) - static_cast<int>(off.size() / 3);
  const int m = std::clamp(static_cast<int>(std::lround(std::clamp(marker, 0.0f, 1.0f) * static_cast<float>(width - 1))), 0, width - 1);
  Elements row;
  for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
    if (i == m) {
      row.push_back(text("┃") | ftxui::color(palette::lilac));
      continue;
    }
    const bool lit = i < onCells;
    row.push_back(text(cells[static_cast<std::size_t>(i)]) |
                  ftxui::color(lit ? (selected ? palette::bg : fill) : (selected ? palette::selectedOff : palette::border)));
  }
  return hbox(row);
}

namespace {

float meterFrac(float linear) { return std::clamp((toDb(linear) + 48.0f) / 54.0f, 0.0f, 1.0f); }

double nowSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

MeterReading PeakHold::update(float rms, float peak) {
  const double now = nowSeconds();
  if (peak >= hold_ || now - heldAt_ > 1.5) {
    if (peak >= hold_) heldAt_ = now;
    // After the hold time, fall at ~20 dB/s toward the live peak.
    hold_ = peak >= hold_ ? peak : std::max(peak, hold_ * 0.93f);
  }
  return {rms, peak, hold_};
}

Element levelBar(const MeterReading& m, int width, bool selected) {
  static const char* partial[] = {"", "▏", "▎", "▍", "▌", "▋", "▊", "▉"};
  const int rmsE = static_cast<int>(std::lround(meterFrac(m.rms) * static_cast<float>(width * 8)));
  const int peakCell = static_cast<int>(std::lround(meterFrac(m.peak) * static_cast<float>(width)));
  const int holdCell = m.hold > 1e-5f ? std::clamp(static_cast<int>(std::lround(meterFrac(m.hold) * static_cast<float>(width))) - 1, 0, width - 1) : -1;
  const bool hot = toDb(m.peak) > -3.0f;
  const Color fill = selected ? palette::bg : (hot ? palette::accent : palette::value);
  const Color off = selected ? palette::selectedOff : palette::border;
  Elements cells;
  for (int i = 0; i < width; ++i) {
    const int lit = std::clamp(rmsE - i * 8, 0, 8);
    if (lit == 8) cells.push_back(text("█") | ftxui::color(fill));
    else if (i == holdCell) cells.push_back(text("▕") | ftxui::color(selected ? palette::bg : (toDb(m.hold) > -3.0f ? palette::record : palette::text)));
    else if (lit > 0) cells.push_back(text(partial[lit]) | ftxui::color(fill));
    else if (i < peakCell) cells.push_back(text("▒") | ftxui::color(fill));
    else cells.push_back(text("░") | ftxui::color(off));
  }
  return hbox(cells);
}

Element levelBar(float linear, int width, bool selected) { return levelBar(MeterReading{linear, linear, 0}, width, selected); }

Element verticalMeter(const MeterReading& m, int height) {
  static const char* partial[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  const int rmsE = static_cast<int>(std::lround(meterFrac(m.rms) * static_cast<float>(height * 8)));
  const int peakRow = static_cast<int>(std::lround(meterFrac(m.peak) * static_cast<float>(height)));
  const int holdRow = m.hold > 1e-5f ? std::clamp(static_cast<int>(std::lround(meterFrac(m.hold) * static_cast<float>(height))) - 1, 0, height - 1) : -1;
  Elements rows;
  for (int row = height - 1; row >= 0; --row) {
    const int lit = std::clamp(rmsE - row * 8, 0, 8);
    const float rowDb = -48.0f + 54.0f * static_cast<float>(row + 1) / static_cast<float>(height);
    const Color c = rowDb > 0.0f ? palette::record : (rowDb > -6.0f ? palette::accent : palette::value);
    if (lit == 8) rows.push_back(text("█") | ftxui::color(c));
    else if (row == holdRow) rows.push_back(text("▔") | ftxui::color(rowDb > -3.0f ? palette::record : palette::text));
    else if (lit > 0) rows.push_back(text(partial[lit]) | ftxui::color(c));
    else if (row < peakRow) rows.push_back(text("▒") | ftxui::color(c));
    else rows.push_back(text("·") | ftxui::color(palette::borderSubtle));
  }
  return vbox(rows);
}

Element hintBar(const Hints& hints, int width, const std::function<Element(Element, const Hint&)>& decorate) {
  Elements items;
  int used = 0;
  auto cells = [](const std::string& s) {
    int n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
  };
  for (const Hint& h : hints) {
    if (h.label.empty()) {  // a heading for what follows
      items.push_back(text(" " + h.key) | bold | ftxui::color(palette::accent));
      used += cells(h.key) + 1;
      continue;
    }
    const int w = cells(h.key) + cells(h.label) + 5;
    if (used + w > width) break;
    used += w;
    Element block = hbox({text(" " + h.key + " ") | bold | ftxui::color(palette::text),
                          text(" " + h.label + " ") | ftxui::color(palette::bg) | bgcolor(palette::value)});
    items.push_back(decorate ? decorate(std::move(block), h) : std::move(block));
    items.push_back(text(" "));
  }
  return hbox(items);
}

Element paramRow(const std::string& label, const std::string& value, bool focused, int labelWidth, Element extra) {
  Elements row = {text(fit(label, labelWidth)) | size(WIDTH, EQUAL, labelWidth) |
                      ftxui::color(focused ? palette::accent : palette::text),
                  text(" ")};
  if (extra) {
    row.push_back(std::move(extra));
    row.push_back(text(" "));
  }
  row.push_back(text(value) | ftxui::color(focused ? palette::text : palette::dim));
  Element e = hbox(row);
  return focused ? e | bgcolor(palette::raised) : e;
}

namespace {
std::string trimCells(const std::string& s, int width, bool tail) {
  if (width <= 0) return {};
  if (string_width(s) <= width) return s;
  const auto glyphs = Utf8ToGlyphs(s);
  // FTXUI reserves a second, empty cell after a wide character. Include
  // both cells together when cutting either end of a path or label.
  int room = width - 1;
  auto first = glyphs.begin(), end = glyphs.end();
  if (tail) {
    first = end;
    while (first != glyphs.begin()) {
      auto prev = first - 1;
      while (prev != glyphs.begin() && !string_width(*prev)) --prev;
      if ((room -= string_width(*prev)) < 0) break;
      first = prev;
    }
  } else {
    end = first;
    while (end != glyphs.end() && (room -= string_width(*end)) >= 0) ++end;
  }
  std::string result = tail ? "…" : "";
  for (; first != end; ++first) result += *first;
  if (!tail) result += "…";
  return result;
}
}  // namespace
std::string fit(const std::string& s, int width) { return trimCells(s,width,false); }
std::string fitTail(const std::string& s, int width) { return trimCells(s,width,true); }

void eraseGlyph(std::string& s) {
  std::size_t end = s.size();
  while (end > 0) {
    const auto before = end;
    --end;
    while (end && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80) --end;
    if (string_width(std::string_view(s).substr(end, before-end)) > 0) break;
  }
  s.resize(end);
}

}  // namespace ion::ui
