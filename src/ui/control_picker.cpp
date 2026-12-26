#include "ui/control_picker.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <sstream>
#include <unordered_set>

#include "studio/controls.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
enum Page { All, Mixer, Instrument, Eq, Inserts, Mod, Mapped, Written, Pages };
constexpr std::array<const char*, Pages> groups = {"All",     "Mixer",      "Instrument", "EQ",
                                                   "Inserts", "Modulation", "Mapped",     "Lanes"};
int family(ParamRef ref) {
  if (ref.isEngine()) return Instrument;
  if (ref.isInsert()) return Inserts;
  if (ref.isMod()) return Mod;
  if (ref.index >= kEqBypass && ref.index <= kLpFreq) return Eq;
  return Mixer;
}
std::string lower(std::string s) {
  for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s;
}
int pageSize(int height) {
  return std::max(1, height - 11);
}
}  // namespace

void ControlPicker::open(Context& c, const std::string& current) {
  search_.clear();
  group_ = All;
  scope_ = -1;
  open_ = true;
  rows_.clear();
  const auto mappings = c.session.ccMappings();
  std::unordered_set<std::string> local, song;
  for (const auto& lane : pattern(c).lanes) local.insert(lane.target);
  for (const auto& lane : c.session.song().lanes) song.insert(lane.target);
  for (auto ref : controlCatalog(c.session)) {
    auto& row = rows_.emplace_back();
    row.ref = ref;
    row.group = family(ref);
    row.key = c.session.paramKey(ref);
    row.label = c.session.paramLabel(ref);
    row.local = local.contains(row.key);
    row.song = song.contains(row.key);
    row.search = row.key + " " + row.label + " " + groups[row.group];
    if (ref.scope < kMaxTracks) row.search += " " + trackLabel(c, ref.scope);
    if (row.local) row.search += " pattern";
    if (row.song) row.search += " song";
    for (const auto& entry : mappings)
      if (entry.mapping.target == ref) {
        row.cc = entry.mapping.cc;
        row.search += " cc" + std::to_string(row.cc);
        break;
      }
    row.search = lower(std::move(row.search));
  }
  // Keep all scopes searchable but present the current strip first.
  std::stable_partition(rows_.begin(), rows_.end(), [&](const Row& r) { return r.ref.scope == c.track; });
  filter();
  for (int i = 0; i < static_cast<int>(filtered_.size()); ++i)
    if (rows_[filtered_[i]].key == current) {
      selection_ = i;
      break;
    }
}

void ControlPicker::filter() {
  selection_ = 0;
  filtered_.clear();
  auto text = lower(search_);
  std::istringstream input(text);
  std::vector<std::string> words;
  for (std::string word; input >> word;) words.push_back(word);
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    const auto& row = rows_[i];
    if (scope_ >= 0 && row.ref.scope != scope_) continue;
    if (group_ == Mapped    ? row.cc < 0
        : group_ == Written ? !row.local && !row.song
                            : group_ != All && group_ != row.group)
      continue;
    if (std::all_of(words.begin(), words.end(),
                    [&](const auto& word) { return row.search.find(word) != std::string::npos; }))
      filtered_.push_back(i);
  }
  if (!text.empty())
    std::stable_partition(filtered_.begin(), filtered_.end(), [&](int i) { return rows_[i].key == text; });
}

std::string ControlPicker::handle(Context& c, const Event& e) {
  int count = static_cast<int>(filtered_.size());
  if (e == Event::Escape)
    close();
  else if (e == Event::Return) {
    if (selection_ >= 0 && selection_ < count) {
      const auto& row = rows_[filtered_[selection_]];
      if (findControl(c.session, row.key) == row.ref) {
        close();
        return row.key;
      }
      c.flash = "Controls changed · refreshed the list";
      open(c, {});
    }
  } else if (e == Event::ArrowUp)
    --selection_;
  else if (e == Event::ArrowDown)
    ++selection_;
  else if (e == Event::PageUp)
    selection_ -= pageSize(c.height);
  else if (e == Event::PageDown)
    selection_ += pageSize(c.height);
  else if (e == Event::Home)
    selection_ = 0;
  else if (e == Event::End)
    selection_ = count - 1;
  else if (e == Event::ArrowLeft || e == Event::ArrowRight) {
    const int tracks = c.session.trackCount(), places = scopeSlots(tracks) + 1;
    const int slot = (scope_ < 0 ? 0 : scopeSlot(scope_, tracks) + 1) + (e == Event::ArrowRight ? 1 : places - 1);
    scope_ = slot % places ? scopeAt(slot % places - 1, tracks) : -1;
    filter();
  } else if (e == Event::Tab || e == Event::TabReverse) {
    group_ = (group_ + Pages + (e == Event::Tab ? 1 : -1)) % Pages;
    filter();
  } else if (e == Event::CtrlU) {
    search_.clear();
    group_ = All;
    scope_ = -1;
    filter();
  } else if (e == Event::Backspace) {
    if (!search_.empty()) {
      eraseGlyph(search_);
      filter();
    }
  } else if (e.is_character() && search_.size() + e.character().size() <= 96) {
    search_ += e.character();
    filter();
  }
  selection_ = std::clamp(selection_, 0, std::max(0, static_cast<int>(filtered_.size()) - 1));
  return {};
}

Hints ControlPicker::hints() const {
  return {{"↑↓", "Choose"},
          {"⏎", "Target"},
          {"Tab", "Group"},
          {"←→", "Strip"},
          {"^U", "Reset"},
          {"Esc", "Back"},
          {"PgUp PgDn", "Scroll by page"},
          {"Home End", "First or last result"},
          {"Backspace", "Delete character"}};
}

Element ControlPicker::render(Context& c) {
  const int count = static_cast<int>(filtered_.size());
  const int page = pageSize(c.height);
  const int start = std::clamp(selection_ - page / 2, 0, std::max(0, count - page));
  const int w = std::max(c.width, 36);
  const bool showKey = w >= 96;
  const int keyWidth = std::min(w / 3, 40);
  const int labelWidth = std::max(7, w - 28 - (showKey ? keyWidth : 0));
  const std::string filterText = search_.empty() ? "Find by name, strip, parameter key or CC" : search_;
  Elements controls = {
      studioBar(c, "AUTOMATION"),
      hbox({text(" / ") | color(palette::accent) | bold,
            text(search_.empty() ? fit(filterText, w - 22) : fitTail(filterText, w - 22)) | color(search_.empty() ? palette::dim : palette::text),
            text("▎") | color(palette::accent), filler(),
            text(std::to_string(count) + (count == 1 ? " result " : " results ")) | color(palette::dim)}),
      hbox({c.button(badge(scope_ < 0 ? "All strips" : scopeLabel(scope_), palette::accent, false), Event::ArrowRight),
            text("  "), c.button(badge(groups[group_], palette::lilac, false), Event::Tab), filler(),
            text(w >= 68 ? "P  Pattern   S  Song   CC  Knob " : "P  S  CC ") | color(palette::dim)})};
  Elements lines;
  if (!count) lines.push_back(text(" No matches · Ctrl+U clears all filters") | color(palette::dim));
  for (int i = start; i < std::min(count, start + page); ++i) {
    const auto& row = rows_[filtered_[i]];
    const auto* pi = c.session.paramInfo(row.ref);
    const bool selected = i == selection_;
    Color labelColor = selected ? palette::bg : palette::text;
    Color secondary = selected ? palette::bg : palette::dim;
    Elements fields;
    fields.reserve(7);
    fields.push_back(text(selected ? " › " : "   ") | color(labelColor));
    fields.push_back(text(fit(row.label, labelWidth - 1)) | size(WIDTH, EQUAL, labelWidth) | color(labelColor));
    if (showKey) fields.push_back(text(fit(row.key, keyWidth - 1)) | size(WIDTH, EQUAL, keyWidth) | color(secondary));
    fields.push_back(text(pi ? fit(formatValue(*pi, c.session.param(row.ref)), 11) : "—") |
                     color(selected ? palette::bg : palette::value) | size(WIDTH, EQUAL, 12));
    fields.push_back(filler());
    fields.push_back(text(std::string(row.local ? "P " : "· ") + (row.song ? "S " : "· ")) |
                     color(selected                ? palette::bg
                           : row.local || row.song ? palette::lilac
                                                   : palette::dim));
    fields.push_back(text(row.cc < 0 ? "—" : "CC" + std::to_string(row.cc)) | color(secondary) | size(WIDTH, EQUAL, 6));
    Element line = hbox(fields);
    if (selected) line = line | bgcolor(palette::accent) | bold;
    lines.push_back(c.item(line, [this, i](Context&) { selection_ = i; }));
  }
  lines.push_back(filler());
  controls.push_back(pane("Choose a parameter", vbox(lines), true) | flex);
  std::string detail, info;
  if (count && selection_ < count) {
    const auto& row = rows_[filtered_[selection_]];
    detail = row.key;
    if (row.ref.scope < kMaxTracks) detail += "  ·  " + trackLabel(c, row.ref.scope);
    if (const auto* pi = c.session.paramInfo(row.ref)) {
      info = std::string(groups[row.group]) + "   " + formatValue(*pi, pi->min) + " … " + formatValue(*pi, pi->max);
      if (pi->curve == Curve::Toggle || pi->curve == Curve::Choice)
        info += "  ·  Hold only";
      else
        info += "  ·  Hold / linear / smooth";
    }
  }
  controls.push_back(text(" " + fit(detail, w - 2)) | color(palette::value) | bold);
  controls.push_back(text(" " + fit(info, w - 2)) | color(palette::dim));
  return vbox(controls);
}
}  // namespace ion::ui
