#include "ui/mix_panel.h"

#include <algorithm>
#include <cmath>

#include "ui/routing_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;

std::string partLabel(MixPart part) {
  switch (part) {
    case MixPart::All:
      return "All controls";
    case MixPart::Levels:
      return "Levels";
    case MixPart::Sends:
      return "Sends";
    case MixPart::Eq:
      return "EQ";
    case MixPart::Stereo:
      return "Stereo";
    case MixPart::Dynamics:
      return "Dynamics";
    case MixPart::Fx:
      return "Inserts";
    default:
      return "";
  }
}
auto key(char c) {
  return Event::Character(c);
}
int cycle(int value, int limit) {
  return (value % limit + limit) % limit;
}
std::string percent(float amount) {
  return std::to_string(std::lround(100 * amount)) + "%";
}
}  // namespace

void MixPanel::sync(Context& c) {
  if (generation_ != c.session.projectGeneration()) {
    generation_ = c.session.projectGeneration();
    range_ = {};
    index_ = offset_ = 0;
  }
  index_ = std::clamp(index_, 0, std::max(0, static_cast<int>(c.session.mixes().size()) - 1));
}
void MixPanel::leave(Context& c) {
  open_ = false;
  c.session.stopMixPreview();
}
void MixPanel::update(Context& c) {
  offset_ = 0;
  if (c.session.previewingMix() && !c.session.mixes().empty())
    c.session.previewMix(c.session.mixes()[index_].name, range_);
}
void MixPanel::select(Context& c, int index) {
  sync(c);
  const auto count = static_cast<int>(c.session.mixes().size());
  if (!count) return;
  index_ = cycle(index, count);
  update(c);
}
void MixPanel::enterName(Context& c, bool rename) {
  auto& s = c.session;
  if (rename && s.mixes().empty()) return;
  if (!rename && s.mixes().size() >= kMaxMixes) {
    c.flash = "All 16 mix slots are full · u replaces one";
    return;
  }
  const std::string previous = rename ? s.mixes()[index_].name : "";
  std::string automatic;
  for (int i = 1; automatic.empty(); ++i) {
    const auto candidate = "Mix " + std::to_string(i);
    if (mixIndex(s.mixes(), candidate) < 0) automatic = candidate;
  }
  s.stopMixPreview();
  prompt(c, rename ? "Rename " + previous : "Save current mix · blank for " + automatic, "",
         [this, previous, automatic, rename](Context& ctx, const std::string& input) {
           try {
             auto& session = ctx.session;
             const auto name = input.empty() && !rename ? automatic : input;
             if (rename)
               session.renameMix(previous, name);
             else
               session.storeMix(captureMix(session, name));
             select(ctx, mixIndex(session.mixes(), name));
             ctx.flash = std::string(rename ? "Renamed to " : "Stored ") + name + " · Ctrl+S saves the project";
           } catch (const std::exception& e) {
             ctx.flash = e.what();
           }
         });
}
void MixPanel::confirm(Context& c, bool erase) {
  auto& s = c.session;
  if (s.mixes().empty()) return;
  const auto name = s.mixes()[index_].name;
  s.stopMixPreview();
  prompt(c, (erase ? "Delete " : "Replace with current mix · ") + name + " · type YES", "",
         [this, erase, name](Context& ctx, const std::string& answer) {
           if (answer != "YES") {
             ctx.flash = "Mix unchanged";
             return;
           }
           try {
             if (erase)
               ctx.session.removeMix(name);
             else
               ctx.session.storeMix(captureMix(ctx.session, name), true);
             sync(ctx);
             update(ctx);
             ctx.flash = (erase ? "Removed " : "Replaced ") + name + " · Ctrl+Z undoes";
           } catch (const std::exception& e) {
             ctx.flash = e.what();
           }
         });
}

bool MixPanel::handle(Context& c, const Event& e) {
  if (!open_) {
    if (e != key('V')) return false;
    open_ = true;
    c.session.cancelLearn();
    sync(c);
    range_ = {};
    offset_ = 0;
    return true;
  }
  sync(c);
  auto& s = c.session;
  const auto& mixes = s.mixes();
  if (e == Event::Escape || e == key('V'))
    leave(c);
  else if (e == key('n'))
    enterName(c, false);
  else if (e == key('r'))
    enterName(c, true);
  else if (e == key('u') || e == key('x') || e == Event::Delete)
    confirm(c, e != key('u'));
  else if (e == Event::ArrowUp || e == Event::ArrowDown)
    select(c, index_ + (e == Event::ArrowDown ? 1 : -1));
  else if (e == Event::Home || e == Event::End)
    select(c, e == Event::Home ? 0 : -1);
  else if (e == Event::PageUp || e == Event::PageDown || e == key('j') || e == key('k')) {
    int jump = (e == key('j') || e == key('k')) ? 1 : std::max(1, c.height - 14);
    offset_ = std::max(0, offset_ + ((e == Event::PageUp || e == key('k')) ? -jump : jump));
  } else if (e == Event::Tab || e == Event::TabReverse) {
    const int tracks = c.session.trackCount();
    const int slot = range_.scope < 0 ? 0 : scopeSlot(range_.scope, tracks) + 1;
    const int next = cycle(slot + (e == Event::Tab ? 1 : -1), scopeSlots(tracks) + 1);
    range_.scope = next ? scopeAt(next - 1, tracks) : -1;
    update(c);
  } else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '0' && e.character()[0] <= '8') {
    const char ch = e.character()[0];
    range_.scope = ch == '0' ? kMasterScope : ch - '1';
    update(c);
  } else if (e == key('*')) {
    range_ = {};
    update(c);
  } else if (e == key('f') || e == key('[') || e == key(']')) {
    range_.part = static_cast<MixPart>(
        cycle(static_cast<int>(range_.part) + (e == key('[') ? -1 : 1), static_cast<int>(MixPart::Count)));
    update(c);
  } else if (auto n = nudgeOf(e); n.direction) {
    range_.amount =
        std::clamp(std::round(100 * range_.amount) + static_cast<float>(n.direction) * (n.coarse ? 20.f : 5.f), 0.f,
                   100.f) /
        100;
    update(c);
  } else if (e == key(' ') || e == key('a') || e == key('b') || e == Event::Return || e == key('!')) {
    if (mixes.empty()) {
      c.flash = "Press n to store your first mix";
      return true;
    }
    const auto name = mixes[index_].name;
    try {
      if (e == Event::Return || e == key('!')) {
        const auto diff = compareMix(s, mixes[index_], range_);
        if (!diff.skipped.empty() && e != key('!')) {
          c.flash = "Rack changed · ! applies matching controls only";
          return true;
        }
        s.recallMix(name, range_, e == key('!'));
        c.flash = diff.changes.empty() ? "No changes here"
                                       : std::to_string(diff.changes.size()) +
                                             (diff.changes.size() == 1 ? " setting from " : " settings from ") + name +
                                             " · Ctrl+Z undoes";
        offset_ = 0;
      } else if (e == key('a') || (s.previewingMix() && e == key(' ')))
        s.stopMixPreview();
      else
        s.previewMix(name, range_);
    } catch (const std::exception& ex) {
      c.flash = ex.what();
    }
  } else if (e == key('m') || e == key('s') || e == key('l') || e == key('v')) {
    c.flash = "Esc returns to the strip controls";
  } else
    return false;
  return true;
}

Hints MixPanel::hints() const {
  return {{"n", "Store"},   {"Spc", "A/B"},       {"↑↓", "Mix"},
          {"←→", "Blend"},  {"⏎", "Apply"},       {"Esc", "Exit"},
          {"Tab", "Scope"}, {"1–8", "Track"},     {"0", "Master"},
          {"[ ]", "Part"},  {"*", "All at 100%"}, {"j k", "Scroll changes"},
          {"a", "Current"}, {"b", "Preview"},     {"u", "Replace"},
          {"r", "Rename"},  {"x", "Delete"},      {"!", "Apply compatible controls"},
          {"F5", "Play"},   {"F8", "Stop"}};
}

Element MixPanel::render(Context& c) {
  sync(c);
  const auto& s = c.session;
  const auto& bank = s.mixes();
  const bool active = s.previewingMix();
  const auto ink = active ? palette::accent : palette::value;
  const int w = std::clamp(c.width / 3, 16, 36);
  const int visible = std::max(1, c.height - 12);
  const int count = static_cast<int>(bank.size());
  const int top = std::clamp(index_ - visible / 2, 0, std::max(0, count - visible));
  auto choice = [&](const std::string& label, char k, bool selected) {
    return c.button(badge((selected ? "● " : "○ ") + label, selected ? ink : palette::dim, selected), key(k));
  };
  Elements names;
  for (int i = top; i < std::min(count, top + visible); ++i) {
    auto row = hbox({text((index_ == i ? " › " : "   ") + padded(i + 1) + " "), text(bank[i].name) | flex});
    if (index_ == i)
      row = row | bold | color(palette::bg) | bgcolor(ink);
    else
      row = row | color(palette::text);
    names.push_back(c.item(std::move(row), [this, i](Context& ctx) { select(ctx, i); }, {}, key('b')));
  }
  if (bank.empty()) names.push_back(text("  No saved mixes") | color(palette::dim));
  names.push_back(filler());
  names.push_back(separator());
  names.push_back(c.button(text(" +  Store current") | bold | color(palette::green), key('n')));
  auto left = pane("Mixes " + std::to_string(count) + "/16", vbox(std::move(names)), ink) | size(WIDTH, EQUAL, w);

  Elements diffs;
  const int paneWidth = c.width - w - 2;
  const int rows = std::max(1, c.height - 13);
  if (bank.empty()) {
    diffs.push_back(text("  Get a balance you like in Mixer or Bus.") | color(palette::text));
    diffs.push_back(text("  n  Save those settings under a name.") | color(palette::value));
    diffs.push_back(text("  Esc  Tweak the mix, then V to compare.") | color(palette::value));
    diffs.push_back(filler());
    diffs.push_back(text("  F5 play   F7 loop   F8 stop") | color(palette::dim));
  } else {
    const auto diff = compareMix(s, bank[index_], range_);
    int total = static_cast<int>(diff.changes.size() + diff.skipped.size());
    offset_ = std::clamp(offset_, 0, std::max(0, total - rows));
    const int num = std::clamp(paneWidth / 4, 8, 13);
    const int field = std::max(7, paneWidth - num * 2 - 6);
    auto column = [num](std::string str, Color col) {
      return hbox({filler(), text(std::move(str)) | color(col)}) | size(WIDTH, EQUAL, num);
    };
    Elements lines;
    auto header = hbox({text("   Parameter") | color(palette::dim) | flex, column("Current", palette::value),
                        text(" → "), column("Result ", palette::accent)});
    diffs.push_back(header);
    for (int i = offset_; i < std::min(total, offset_ + rows); ++i) {
      if (i < static_cast<int>(diff.skipped.size())) {
        lines.push_back(text(" ! " + diff.skipped[i] + " · different insert, kept live") | color(palette::record));
        continue;
      }
      const auto& d = diff.changes[static_cast<std::size_t>(i) - diff.skipped.size()];
      const auto& pi = *s.paramInfo(d.ref);
      auto marker = text(d.automated ? " ∿ " : "   ") | color(palette::lilac);
      auto label = text(s.paramKey(d.ref)) | color(palette::text) | size(WIDTH, EQUAL, field);
      lines.push_back(
          hbox({marker, label, column(formatValue(pi, d.before), palette::value), text(" → ") | color(palette::dim),
                column(formatValue(pi, d.after) + " ", palette::accent)}));
    }
    if (total == 0) lines.push_back(text("   Matches current settings") | color(palette::green));
    diffs.push_back(vbox(std::move(lines)));
    diffs.push_back(filler());
    diffs.push_back(separator());
    const auto countText = std::to_string(diff.changes.size()) + (diff.changes.size() == 1 ? " change" : " changes");
    const auto automated =
        std::count_if(diff.changes.begin(), diff.changes.end(), [](const auto& change) { return change.automated; });
    auto info = text(active ? " Hearing B" : " Hearing A") | color(ink);
    if (automated) info = text(" ∿ " + std::to_string(automated) + " automated") | color(palette::lilac);
    if (!diff.skipped.empty()) info = c.button(text(" ! Apply matches") | color(palette::record), key('!'));
    diffs.push_back(
        hbox({text(" " + countText) | color(palette::text), filler(), info,
              text(total > rows ? "   j k " + std::to_string(offset_ + 1) + "/" + std::to_string(total) + " " : " ") |
                  color(palette::dim)}));
  }
  auto right =
      pane(bank.empty() ? "Compare balances" : "Compare · " + bank[index_].name, vbox(std::move(diffs)), false) | flex;
  std::string scope = range_.scope < 0 ? "All strips" : groupName(c.session, range_.scope);
  const auto& meter = c.module.status().programme;
  const auto& monitor = c.module.monitor();
  Elements head = {
      choice("A CURRENT", 'a', !active), text("  "), choice("B PREVIEW", 'b', active), filler(),
      text(" M " + (meter.momentary.load() <= -100 ? std::string("—") : decimal(meter.momentary.load(), 1)) +
           " LUFS ") |
          color(palette::dim)};
  if (monitor.dimmed() || monitor.mode() != Listen::Stereo) {
    constexpr const char* labels[]{"Stereo", "Mono", "Side", "Left", "Right"};
    head.push_back(text(std::string(labels[static_cast<int>(monitor.mode())]) + (monitor.dimmed() ? " DIM " : " ")) |
                   color(palette::record));
  } else if (c.width >= 82)
    head.push_back(text(" Peak " + dbText(meter.samplePeak.load()) + " dB ") | color(palette::dim));
  auto filter = c.button(badge(partLabel(range_.part), palette::lilac, false), key('f'));
  const int width = std::max(4, c.width - 57);
  Hit slider;
  slider.open.reset();
  slider.wheel = Hit::Wheel::Value;
  slider.at = slider.stroke = [this, width](Context& ctx, int x, int) {
    range_.amount =
        std::round(100.f * static_cast<float>(std::clamp(x, 0, width - 1)) / static_cast<float>(width - 1)) / 100.f;
    update(ctx);
  };
  // Keep the pointer scale fixed even as the readout goes from 100 to 0.
  auto blend = hbox({c.hit(valueBar(range_.amount, width, ink, false), std::move(slider)),
                     hbox({filler(), text(percent(range_.amount) + " ") | bold | color(ink)}) | size(WIDTH, EQUAL, 6)});
  return vbox({studioBar(c, "MIXES"), hbox(std::move(head)), hbox({std::move(left), std::move(right)}) | flex,
               hbox({text(" Tab ") | color(palette::dim), c.button(badge(scope, palette::value, false), Event::Tab),
                     text("  [ ] ") | color(palette::dim), std::move(filter), filler(),
                     text(" Blend ") | color(palette::dim), std::move(blend)}),
               text(c.width >= 76 ? "  F5 Play   F7 Loop   F8 Stop      r Rename   u Replace   x Delete   * All"
                                  : "  F5 Play   F8 Stop   r Rename   x Delete") |
                   color(palette::dim)});
}
}  // namespace ion::ui
