#include "ui/routing_panel.h"

#include <algorithm>

#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
ParamRef output(int track) {
  return {static_cast<uint16_t>(track), kOutput};
}
int assigned(Context& c, int track) {
  return static_cast<int>(c.session.param(output(track)));
}
std::string nameAt(const Session& s, int dest) {
  return dest ? groupName(s, kFirstGroup + dest - 1) : "Master";
}
int around(int n, int size) {
  return (n + size) % size;
}
auto key(char k) {
  return Event::Character(k);
}
}  // namespace

std::string groupName(const Session& session, int scope) {
  if (!isGroup(scope)) return scopeLabel(scope);
  const auto& name = session.song().groupNames[scope - kFirstGroup];
  return name.empty() ? scopeLabel(scope) : name;
}
void RoutingPanel::enter(Context& c) {
  open_ = true;
  checked_.reset();
  generation_ = c.session.projectGeneration();
  pick(c, c.track);
}
void RoutingPanel::pick(Context& c, int track) {
  c.track = around(track, c.session.trackCount());
  dest_ = assigned(c, c.track);
}
void RoutingPanel::sync(Context& c) {
  if (generation_ != c.session.projectGeneration()) enter(c);
}
void RoutingPanel::apply(Context& c) {
  auto tracks = checked_;
  if (tracks.none()) tracks.set(c.track);
  int changed = 0;
  for (int t = 0; t < c.session.trackCount(); ++t) {
    if (!tracks.test(t) || assigned(c, t) == dest_) continue;
    c.session.setParam(output(t), static_cast<float>(dest_));
    ++changed;
  }
  if (changed) c.session.commitEdit(c.session.newEditGroup());
  checked_.reset();
  c.flash = changed ? "Routed " + std::to_string(changed) + (changed == 1 ? " track to " : " tracks to ") +
                          nameAt(c.session, dest_)
                    : "Already routed to " + nameAt(c.session, dest_);
}
void RoutingPanel::name(Context& c) {
  if (!dest_) {
    c.flash = "Select a group column first";
    return;
  }
  int group = dest_ - 1;
  prompt(c, "Group " + std::to_string(dest_) + " name", c.session.song().groupNames[group],
         [group](Context& ctx, const std::string& value) {
           auto copy = ctx.session.song();
           copy.groupNames[group] = value;
           change(ctx, std::move(copy), "Group name");
         });
}
bool RoutingPanel::handle(Context& c, const Event& e) {
  sync(c);
  if (e == Event::Escape || e == key('o'))
    leave();
  else if (e == Event::ArrowUp || e == Event::ArrowDown)
    pick(c, c.track + (e == Event::ArrowDown ? 1 : -1));
  else if (trackKey(c, e))
    pick(c, trackKey(c, e).value_or(-1));
  else if (e == Event::ArrowLeft || e == Event::TabReverse)
    dest_ = around(dest_ - 1, kGroupCount + 1);
  else if (e == Event::ArrowRight || e == Event::Tab)
    dest_ = around(dest_ + 1, kGroupCount + 1);
  else if (e == key('0') || e == Event::Home)
    dest_ = 0;
  else if (e == Event::End)
    dest_ = kGroupCount;
  else if (e == key('x'))
    checked_.flip(c.track);
  else if (e == key('*')) {
    if (checked_.any())
      checked_.reset();
    else
      for (int t = 0; t < c.session.trackCount(); ++t) checked_.set(t);
  } else if (e == key('n'))
    name(c);
  else if (e == Event::Return)
    apply(c);
  else
    return false;
  return true;
}
Hints RoutingPanel::hints() const {
  return {{"↑↓", "Track"},
          {"←→", "Destination"},
          {"⏎", "Route"},
          {"x", "Mark"},
          {"*", "All / clear"},
          {"n", "Name group"},
          {"g", "Destination fader"},
          {"0", "Direct to master"},
          {"1–8", "Track"},
          {"m", "Mute track"},
          {"s", "Solo track"},
          {"U", "Automate output"},
          {"l", "Learn CC"},
          {"Spc", "Play"},
          {"o", "Close routing"},
          {"Esc", "Back"}};
}
Element RoutingPanel::render(Context& c) {
  sync(c);
  auto& s = c.session;
  const int label = std::clamp(c.width / 4, 13, 32);
  const int column = std::max(6, (c.width - label - 5) / (kGroupCount + 1));
  const bool wide = c.width >= 96;
  auto entry = [&](std::string content, Color ink, bool selected) {
    Element el = text(fit(content, column - 1)) | center | size(WIDTH, EQUAL, column);
    if (selected) return el | bold | bgcolor(ink) | color(palette::bg);
    return el | color(ink);
  };
  Elements matrix;
  Elements columns = {text("  From") | size(WIDTH, EQUAL, label) | color(palette::dim)};
  for (int i = 0; i <= kGroupCount; ++i) {
    auto el = entry(nameAt(s, i), i == dest_ ? palette::accent : palette::lilac, i == dest_);
    columns.push_back(
        c.item(el, [this, i](Context&) { dest_ = i; }, {}, i ? std::optional<Event>(key('n')) : std::nullopt));
  }
  matrix.push_back(hbox(std::move(columns)));
  Elements lines;
  std::array<std::string, kGroupCount> members;
  for (int t = 0; t < c.session.trackCount(); ++t) {
    int route = assigned(c, t);
    if (route) {
      auto& list = members[route - 1];
      if (!list.empty()) list += ' ';
      list += std::to_string(t + 1);
    }
    const bool current = c.track == t;
    const bool muted = s.param({static_cast<uint16_t>(t), kMute}) >= .5f;
    const bool solo = s.param({static_cast<uint16_t>(t), kSolo}) >= .5f;
    const auto shortName = s.song().names[t].empty() ? std::string(engineLabel(s.track(t).engine)) : s.song().names[t];
    const std::string line = std::string(checked_[t] ? "✓ "
                                         : current   ? "› "
                                                     : "  ") +
                             std::to_string(t + 1) + " " +
                             (muted  ? "M "
                              : solo ? "S "
                                     : "") +
                             shortName;
    const auto ink = checked_[t] ? palette::green : current ? palette::accent : muted ? palette::faint : palette::text;
    auto title = text(fit(line, label - 1)) | size(WIDTH, EQUAL, label) | color(ink);
    Elements cells = {c.item(title, [this, t](Context& ctx) { pick(ctx, t); }, {}, key('x'))};
    const int live = c.module.status().outputs[t].load(std::memory_order_relaxed);
    for (int i = 0; i <= kGroupCount; ++i) {
      const bool saved = route == i;
      const bool active = live == i && c.module.caughtUp() && !saved;
      auto mark = saved ? "●" : active ? "◆" : "·";
      const auto tint = current && dest_ == i ? palette::accent
                        : saved               ? palette::value
                        : active              ? palette::green
                                              : palette::border;
      auto dot = entry(mark, tint, current && dest_ == i);
      cells.push_back(c.item(dot, [this, t, i](Context& ctx) {
        ctx.track = t;
        dest_ = i;
      }));
    }
    auto row = hbox(std::move(cells));
    if (current || checked_[t]) row = row | bgcolor(palette::raised);
    lines.push_back(std::move(row));
  }
  matrix.push_back(scrollList(std::move(lines), c.track, first_));
  auto selected =
      checked_.any() ? std::to_string(checked_.count()) + " marked" : "Track " + std::to_string(c.track + 1);
  auto labelText = " " + selected + " → " + nameAt(s, dest_) + "   ·   Enter to route";
  auto banner = hbox({text(fit(labelText, c.width - (wide ? 44 : 1))) | color(palette::accent), filler(),
                      wide ? text("● saved     ◆ live     x mark     * all ") | color(palette::dim) : text("")});
  Elements groups;
  const int nameWidth = std::clamp(c.width / 5, 11, 28);
  for (int i = 0; i < kGroupCount; ++i) {
    const auto scope = static_cast<uint16_t>(kFirstGroup + i);
    bool mute = s.param({scope, kMute}) >= .5f, solo = s.param({scope, kSolo}) >= .5f;
    const float peak =
        std::max(c.module.status().groups[i].peakLeft.load(), c.module.status().groups[i].peakRight.load());
    const auto state = mute ? "M" : solo ? "S" : " ";
    int meter = std::clamp(c.width - nameWidth - 50, 6, 60);
    auto row = hbox(
        {text(" G" + std::to_string(i + 1) + " ") | bold | color(dest_ == i + 1 ? palette::accent : palette::lilac),
         text(fit(nameAt(s, i + 1), nameWidth - 1)) | size(WIDTH, EQUAL, nameWidth),
         text(members[i].empty() ? "—" : fit(members[i], 16)) | size(WIDTH, EQUAL, 17) | color(palette::dim),
         text(std::string(state) + " ") | color(mute ? palette::record : palette::green),
         text(formatValue(mixerParam(kFader), s.param({scope, kFader}))) | size(WIDTH, EQUAL, 11),
         levelBar({peak, peak, peak}, meter), filler(), text(" " + dbText(peak) + " ") | color(palette::value)});
    groups.push_back(c.item(std::move(row), [this, i](Context&) { dest_ = i + 1; }, {}, key('g')));
  }
  auto hint = c.width >= 84 ? " Click to choose · double-click to route   n name   g destination fader   o close"
                            : " ● saved  ◆ live   x mark   n name   g fader   o close";
  return vbox({studioBar(c, "ROUTING"), banner, pane("Track outputs", vbox(std::move(matrix)), true) | flex_shrink,
               pane("Groups · members / fader / peak", vbox(std::move(groups)), false), filler(),
               text(fit(hint, c.width - 1)) | color(palette::dim)});
}
}  // namespace ion::ui
