#include "ui/pitch_view.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <string>
#include <vector>

#include "core/params.h"
#include "ui/theme.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr bool black(int note) {
  const int pc = note % 12;
  return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}
struct Keyboard {
  std::bitset<128> now, before;
  int low = 127, high = 0;
  void include(std::span<const int> pitches, std::bitset<128>& set) {
    for (int n : pitches)
      if (n >= 0 && n < 128) {
        set[n] = true;
        low = std::min(low, n);
        high = std::max(high, n);
      }
  }
  bool marked(int n) const { return now[n] || before[n]; }
  Color keyColor(int n) const {
    if (now[n] && before[n]) return palette::lilac;
    if (now[n]) return palette::green;
    if (before[n]) return palette::accent;
    return black(n) ? palette::bg : palette::dim;
  }
  Color ink(int n) const { return !marked(n) && black(n) ? palette::dim : palette::bg; }
  Element key(int n, int width) const {
    auto name = noteName(n);
    if (static_cast<int>(name.size()) > width) name = black(n) ? "♯" : name.substr(0, 1);
    return vbox({hbox({filler(), text(marked(n) ? (now[n] ? (before[n] ? "●" : "+") : "−") : " ") | bold, filler()}),
                 hbox({filler(), text(marked(n) || n % 12 == 0 ? name : " "), filler()})}) |
           size(WIDTH, EQUAL, width) | color(ink(n)) | bgcolor(keyColor(n));
  }
};
}  // namespace

Element pitchView(std::span<const int> notes, std::span<const int> reference, int width) {
  Keyboard keys;
  keys.include(notes, keys.now);
  keys.include(reference, keys.before);
  if (keys.high < keys.low || width < 12) return text("");
  // Always start on a white key. Add one whole octave of context either
  // side when room permits. Keep low and high notes visible on small screens.
  int first = keys.low / 12 * 12, last = std::min(127, keys.high / 12 * 12 + 11);
  if ((last - first + 1) < 24 && width >= 64) {
    if (first >= 12 && keys.low - first < last - keys.high)
      first -= 12;
    else
      last = std::min(127, last + 12);
  }
  while (last > first && black(last)) --last;
  std::vector<int> whites;
  for (int n = first; n <= last; ++n)
    if (!black(n)) whites.push_back(n);
  int w = std::min(7, width / static_cast<int>(whites.size()));
  Elements upper, lower;
  if (w >= 3) {
    int half = w / 2;
    for (std::size_t i = 0; i < whites.size(); ++i) {
      int n = whites[i];
      bool sharp = i + 1 < whites.size() && black(n + 1);
      bool flat = i && black(n - 1);
      int gap = w - (sharp ? half : 0) - (flat ? half : 0);
      if (gap > 0) upper.push_back(vbox({text(""), text("")}) | size(WIDTH, EQUAL, gap) | bgcolor(keys.keyColor(n)));
      if (sharp) upper.push_back(keys.key(n + 1, 2 * half));
      lower.push_back(keys.key(n, w - 1));
      lower.push_back(text(" "));
    }
  } else {
    // A very wide voicing fits in a single chromatic band.
    const int span = last - first + 1;
    for (int i = 0; i < std::min(span, width); ++i) {
      const int a = first + i * span / std::min(width, span);
      const int b = first + (i + 1) * span / std::min(width, span);
      int n = a;
      for (int j = a; j < b; ++j)
        if (keys.marked(j)) n = j;
      lower.push_back(keys.key(n, std::max(1, width / span)));
    }
  }
  const bool small = width < 46;
  auto legend =
      hbox({text(" " + noteName(first)) | color(palette::dim), filler(),
            text((small ? "● " : "● Same ") + std::to_string((keys.now & keys.before).count())) | color(palette::lilac),
            text((small ? "  + " : "   + Added ") + std::to_string((keys.now & ~keys.before).count())) |
                color(palette::green),
            text((small ? "  − " : "   − Removed ") + std::to_string((keys.before & ~keys.now).count())) |
                color(palette::accent),
            filler(), text(noteName(last) + " ") | color(palette::dim)});
  return vbox({hbox(std::move(upper)) | hcenter, hbox(std::move(lower)) | hcenter, legend});
}
}  // namespace ion::ui
