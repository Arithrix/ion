#include "ui/effect_panel.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "ui/routing_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
auto key(char c) {
  return Event::Character(c);
}
auto lower(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s;
}
}  // namespace

void EffectPanel::open(Context& c, int scope, int slot) {
  auto& s = c.session;
  const auto type = s.insert(scope, slot);
  if (type == EffectType::None) {
    c.flash = "Add an effect with a before choosing a preset";
    return;
  }
  c.module.insertMonitor().clear();
  s.cancelLearn();
  s.stopMixPreview();
  scope_ = scope;
  slot_ = slot;
  type_ = type;
  generation_ = s.projectGeneration();
  const auto defaults = factoryEffects(type);
  bank_.assign(defaults.begin(), defaults.end());
  factorySize_ = static_cast<int>(bank_.size());
  try {
    auto locals = localEffects(s.paths(), type, skipped_);
    for (auto& p : locals) bank_.push_back(std::move(p));
    if (skipped_) c.flash = "Skipped " + std::to_string(skipped_) + " invalid effect preset files";
  } catch (const std::exception& e) {
    c.flash = e.what();
  }
  blend_ = 100;
  open_ = true;
  filter(c, "");
}
void EffectPanel::filter(Context& c, const std::string& text) {
  std::vector<int> list;
  const auto query = lower(text);
  for (int i = 0; i < static_cast<int>(bank_.size()); ++i) {
    const auto& p = bank_[i];
    if (lower(p.name + " " + p.description + " " + p.id).find(query) != std::string::npos) list.push_back(i);
  }
  if (list.empty()) {
    c.flash = "No match · filter unchanged";
    return;
  }
  search_ = text;
  filtered_ = std::move(list);
  select(c, 0);
}
void EffectPanel::leave(Context& c) {
  if (open_) c.session.stopMixPreview();
  open_ = false;
}
bool EffectPanel::sync(Context& c) {
  if (!open_) return false;
  if (c.session.projectGeneration() == generation_ && c.session.insert(scope_, slot_) == type_) return true;
  leave(c);
  c.flash = "Insert changed · closed presets";
  return false;
}
void EffectPanel::save(Context& c, int scope, int slot) {
  const auto type = c.session.insert(scope, slot);
  if (type == EffectType::None) {
    c.flash = "Select an occupied slot to store its settings";
    return;
  }
  c.session.stopMixPreview();
  const auto generation = c.session.projectGeneration();
  prompt(c, "Store current " + std::string(effectLabel(type)) + " · new name", "",
         [this, scope, slot, type, generation](Context& ctx, const std::string& name) {
           if (generation != ctx.session.projectGeneration() || type != ctx.session.insert(scope, slot)) {
             ctx.flash = "Insert changed · nothing stored";
             return;
           }
           try {
             saveEffectPreset(ctx.session, scope, slot, name);
             if (open_) {
               open(ctx, scope, slot);
               for (int i = factorySize_; i < static_cast<int>(bank_.size()); ++i)
                 if (bank_[i].name == name) {
                   select(ctx, i);
                   break;
                 }
             }
             ctx.flash = "Stored " + name + " · available on any " + effectLabel(type);
           } catch (const std::exception& e) {
             ctx.flash = e.what();
           }
         });
}
void EffectPanel::preview(Context& c) {
  if (!sync(c)) return;
  c.session.previewEffectPreset(scope_, slot_, current(), static_cast<float>(blend_) * .01f);
}
void EffectPanel::select(Context& c, int index) {
  const int count = static_cast<int>(filtered_.size());
  index_ = (index % count + count) % count;
  offset_ = 0;
  if (c.session.previewingMix()) preview(c);
}
void EffectPanel::setBlend(Context& c, int value) {
  blend_ = std::clamp(value, 0, 100);
  if (c.session.previewingMix()) preview(c);
}
bool EffectPanel::handle(Context& c, const Event& e) {
  if (!sync(c)) return true;
  if (e == Event::Escape || e == key('h'))
    leave(c);
  else if (e == key('n'))
    save(c, scope_, slot_);
  else if (e == key('/'))
    prompt(c, "Find preset · blank shows all", search_, [this](Context& ctx, const std::string& query) {
      if (sync(ctx)) filter(ctx, query);
    });
  else if (e == key('x'))
    filter(c, "");
  else if (e.is_character() && e.character().size() == 1 &&
           std::string_view("012345678glvGms").find(e.character()[0]) != std::string_view::npos)
    c.flash = "Esc returns to the rack";
  else if (e == Event::ArrowUp || e == Event::ArrowDown)
    select(c, index_ + (e == Event::ArrowDown ? 1 : -1));
  else if (e == Event::Home || e == Event::End)
    select(c, e == Event::Home ? 0 : -1);
  else if (e == Event::Tab || e == Event::TabReverse) {
    if (static_cast<int>(bank_.size()) == factorySize_) {
      c.flash = "n stores your current settings";
      return true;
    }
    const bool fromFactory = filtered_[index_] < factorySize_;
    if (!search_.empty()) filter(c, "");
    select(c, fromFactory ? factorySize_ : 0);
  } else if (e == key('a') || (e == key(' ') && c.session.previewingMix()))
    c.session.stopMixPreview();
  else if (e == key('b') || e == key(' '))
    preview(c);
  else if (e == key('*'))
    setBlend(c, 100);
  else if (e == key('j') || e == key('k') || e == Event::PageUp || e == Event::PageDown) {
    const int step = (e == key('j') || e == key('k')) ? 1 : std::max(1, c.height - 13);
    offset_ = std::max(0, offset_ + (e == key('j') || e == Event::PageDown ? step : -step));
  } else if (const auto n = nudgeOf(e); n.direction)
    setBlend(c, blend_ + n.direction * (n.coarse ? 20 : 5));
  else if (e == Event::Return) {
    const auto amount = static_cast<float>(blend_) * .01f;
    const auto count = effectDifferences(c.session, scope_, slot_, current(), amount).size();
    c.session.recallEffectPreset(scope_, slot_, current(), amount);
    c.flash =
        count ? current().name + " · " + std::to_string(count) + " settings · Ctrl+Z undoes" : "No setting changes";
    leave(c);
  } else
    return false;
  return true;
}

Hints EffectPanel::hints() const {
  return {{"↑↓", "Preset"}, {"Spc", "A/B"}, {"←→", "Blend"}, {"⏎", "Apply"},    {"Esc", "Exit"},
          {"n", "Store A"}, {"/", "Find"},  {"Tab", "Mine"}, {"j k", "Scroll"}, {"x", "Clear filter"},
          {"*", "100%"},    {"F5", "Play"}, {"F8", "Stop"}};
}

Element EffectPanel::render(Context& c) {
  auto& s = c.session;
  const bool previewing = s.previewingMix();
  const bool bypassed = !s.insertFixed(scope_, slot_) && s.param(insertOnRef(scope_, slot_)) < .5f;
  const Color ink = previewing ? palette::accent : palette::value;
  const int leftWidth = std::clamp(c.width / 3, 18, 36);
  const int w = c.width - leftWidth - 2;
  const int count = static_cast<int>(filtered_.size());
  const int visible = std::max(1, c.height - 12);
  const int first = std::clamp(index_ - visible / 2, 0, std::max(0, count - visible));
  auto pick = [&](std::string title, bool selected, char ch) {
    return c.button(badge((selected ? "● " : "○ ") + title, selected ? ink : palette::dim, selected), key(ch));
  };
  auto head =
      hbox({pick("A CURRENT", !previewing, 'a'), text("  "), pick("B PREVIEW", previewing, 'b'), filler(),
            text(bypassed ? "BYPASSED  " : fit(groupName(s, scope_), std::max(5, c.width - 48)) + "  ") |
                color(bypassed ? palette::record : palette::text),
            text(std::string(effectLabel(type_)) + " · " + std::to_string(slot_ + 1) + " ") | bold | color(ink)});
  Elements names;
  for (int i = first; i < std::min(first + visible, count); ++i) {
    const auto& p = bank_[filtered_[i]];
    auto row = hbox({text((i == index_ ? std::string("›") : " ") + (p.id.empty() ? "★ " : "  ")),
                     text(fit(p.name, leftWidth - 6)), filler()});
    if (i == index_)
      row = row | bold | color(palette::bg) | bgcolor(ink);
    else
      row = row | color(p.id.empty() ? palette::green : palette::text);
    names.push_back(c.item(row, [this, i](Context& ctx) { select(ctx, i); }, {}, key('b')));
  }
  names.push_back(filler());
  names.push_back(separator());
  names.push_back(c.button(text(" + Store current") | bold | color(palette::green), key('n')));
  auto where = search_.empty() ? std::to_string(index_ + 1) + "/" + std::to_string(count) : "/ " + search_;
  auto list = pane(fit("Presets " + where, leftWidth - 6), vbox(std::move(names)), ink) | size(WIDTH, EQUAL, leftWidth);

  auto changes = effectDifferences(s, scope_, slot_, current(), static_cast<float>(blend_) * .01f);
  const int rows = std::max(1, c.height - 14);
  const int total = static_cast<int>(changes.size());
  offset_ = std::clamp(offset_, 0, std::max(0, total - rows));
  auto column = [width = std::clamp((w - 16) / 2, 8, 14)](const std::string& label, Color col) {
    return hbox({filler(), text(fit(label, width)) | color(col)}) | size(WIDTH, EQUAL, width);
  };
  Elements lines;
  lines.push_back(text(" " + fit(current().description, w - 2)) | color(palette::dim));
  lines.push_back(separator());
  lines.push_back(hbox({text("   Control") | color(palette::dim) | flex, column("Current", palette::value), text(" → "),
                        column("Result ", palette::accent)}));
  for (int i = offset_; i < std::min(offset_ + rows, total); ++i) {
    const auto& change = changes[i];
    const auto& info = *s.paramInfo(change.ref);
    lines.push_back(
        hbox({text(change.automated ? " ∿ " : "   ") | color(palette::lilac),
              text(info.label) | flex | color(palette::text), column(formatValue(info, change.before), palette::value),
              text(" → ") | color(palette::dim), column(formatValue(info, change.after) + " ", palette::accent)}));
  }
  if (!total) lines.push_back(text("   Matches current settings") | color(palette::green));
  lines.push_back(filler());
  const auto automated =
      std::count_if(changes.begin(), changes.end(), [](const auto& change) { return change.automated; });
  lines.push_back(hbox(
      {text(" " + std::to_string(total) + (total == 1 ? " change" : " changes")) | color(palette::dim),
       text(automated ? "   ∿ " + std::to_string(automated) + " automated" : "") | color(palette::lilac), filler(),
       text(total > rows
                ? " j k " + std::to_string(offset_ + 1) + "–" + std::to_string(std::min(total, offset_ + rows)) + " "
                : "") |
           color(ink)}));
  auto info = pane(fit(current().name, w - 4), vbox(std::move(lines)), false) | flex;
  const int scale = std::clamp(c.width - 43, 8, 40);
  Hit slider;
  slider.open.reset();
  slider.wheel = Hit::Wheel::Value;
  slider.at = slider.stroke = [this, scale](Context& ctx, int x, int) {
    setBlend(ctx, static_cast<int>(std::lround(100. * std::clamp(x, 0, scale - 1) / (scale - 1))));
  };
  auto blend =
      hbox({text(" / Find  Tab ★ Mine") | color(palette::dim), filler(), text(" Blend ") | color(palette::dim),
            c.hit(valueBar(static_cast<float>(blend_) * .01f, scale, ink, false), std::move(slider)),
            hbox({filler(), text(std::to_string(blend_) + "% ") | color(ink) | bold}) | size(WIDTH, EQUAL, 6)});
  return vbox({studioBar(c, "FX PRESETS"), std::move(head), hbox({std::move(list), std::move(info)}) | flex,
               std::move(blend),
               text(c.width >= 74 ? "  F5 Play   F7 Loop   F8 Stop      n Store A   * Full blend   x Clear filter"
                                  : "  F5 Play   F8 Stop   n Store A   * Full blend") |
                   color(palette::dim)});
}
}  // namespace ion::ui
