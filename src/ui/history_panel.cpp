#include "ui/history_panel.h"

#include <algorithm>
#include <array>
#include <ftxui/screen/string.hpp>
#include <nlohmann/json.hpp>

#include "project/changes.h"
#include "project/document.h"
#include "ui/review_text.h"
#include "ui/theme.h"

namespace ion::ui {
using namespace ftxui;
namespace {
constexpr std::array<const char*, 4> filters{"All", "Named", "Previous", "Conflicts"};
constexpr std::array<const char*, 4> scopes{"Project", "Song", "Chords", "Pattern"};
int group(VersionKind kind) {
  return kind == VersionKind::Named ? 1 : kind == VersionKind::Automatic ? 2 : 3;
}
std::string date(const VersionInfo& info) {
  auto stamp = info.createdAt.substr(0, 19);
  if (stamp.size() >= 11) stamp[10] = ' ';
  return stamp;
}
}  // namespace

void HistoryPanel::open(Context& c) {
  naming_ = expanded_ = false;
  selected_ = filter_ = 0;
  scope_ = {Recall::Project, pattern(c).id};
  refresh(c);
}

void HistoryPanel::refresh(Context& c, std::string id) {
  entries_.clear();
  message_.clear();
  try {
    entries_ = listVersions(c.session, true);
    if (filter_) std::erase_if(entries_, [&](const auto& entry) { return group(entry.kind) != filter_; });
    if (!id.empty())
      for (int i = 0; i < static_cast<int>(entries_.size()); ++i)
        if (entries_[i].id == id) selected_ = i;
  } catch (const std::exception& e) {
    message_ = e.what();
  }
  select(c, selected_);
}

void HistoryPanel::select(Context& c, int index) {
  selected_ = std::clamp(index, 0, std::max(0, static_cast<int>(entries_.size()) - 1));
  review(c);
}

void HistoryPanel::review(Context& c) {
  player_.reset(c, scope_.part == Recall::Harmony);
  view_ = {};
  details_.clear();
  lines_.clear();
  width_ = scroll_ = 0;
  if (entries_.empty()) return;
  message_.clear();
  view_ = c.session.reviewVersion(entries_[selected_].id, scope_, true);
  if (expanded_) updateDetails();
}

void HistoryPanel::changePattern(Context& c, int step) {
  if (!view_.version()) return;
  try {
    auto doc = parseDocument(view_.version()->document);
    if (!doc.contains("song")) return;
    const auto& patterns = doc.at("song").at("patterns");
    int n = static_cast<int>(patterns.size());
    if (n <= 0 || n > kMaxPatterns) return;
    int here = -1;
    for (int i = 0; i < n; ++i)
      if (patterns.at(i).at("id") == scope_.pattern) here = i;
    int to = here < 0 ? (step > 0 ? 0 : n - 1) : (here + step + n) % n;
    scope_ = {Recall::Pattern, patterns.at(to).at("id").get<std::string>()};
    review(c);
  } catch (const std::exception& e) {
    message_ = e.what();
  }
}

void HistoryPanel::updateDetails() {
  details_.clear();
  if (!view_.ready()) return;
  try {
    details_ = detailProject(parseDocument(view_.previewDocument(false)), parseDocument(view_.previewDocument(true)));
  } catch (const std::exception& e) {
    message_ = e.what();
  }
}

bool HistoryPanel::name(Context& c, const Event& key) {
  if (key == Event::Escape) {
    naming_ = false;
    message_.clear();
  } else if (key == Event::Return) {
    try {
      if (keep_ && !view_.version()) throw std::invalid_argument("Select a version to keep");
      auto entry = checkpoint(c.session, label_, true, keep_ ? view_.version() : nullptr);
      filter_ = 1;
      naming_ = false;
      scope_ = {Recall::Project, pattern(c).id};
      refresh(c, entry.id);
      c.flash = "Checkpoint saved · project file unchanged";
    } catch (const std::exception& e) {
      message_ = e.what();
    }
  } else if (key == Event::CtrlU) {
    label_.clear();
    message_.clear();
  } else if (key == Event::Backspace) {
    eraseGlyph(label_);
    message_.clear();
  } else if (key.is_character()) {
    auto s = key.character();
    if (label_.size() + s.size() > 96)
      message_ = "Name limit · 96 bytes";
    else if (s.find('/') != std::string::npos)
      message_ = "Choose a name without /";
    else {
      label_ += s;
      message_.clear();
    }
  }
  return true;
}

bool HistoryPanel::handle(Context& c, const Event& key) {
  if (naming_) return name(c, key);
  auto k = [&](char ch) { return key == Event::Character(ch); };
  if (key == Event::Escape || k('q')) {
    player_.leave(c);
    view_ = {};
    entries_.clear();
    return false;
  }
  if (k('n') || (k('p') && view_.version())) {
    player_.leave(c);
    naming_ = true;
    keep_ = k('p');
    label_.clear();
    message_.clear();
    return true;
  }
  if (key == Event::CtrlT || k('r')) {
    refresh(c, entries_.empty() ? "" : entries_[selected_].id);
  } else if (key == Event::Tab || key == Event::TabReverse) {
    filter_ = (filter_ + (key == Event::Tab ? 1 : 3)) % 4;
    selected_ = 0;
    refresh(c);
  } else if (!entries_.empty()) {
    if (player_.handle(c, key, view_)) return true;
    if (key == Event::ArrowLeft || key == Event::ArrowRight) {
      select(c, selected_ + (key == Event::ArrowRight ? 1 : -1));
    } else if (key == Event::Home)
      select(c, 0);
    else if (key == Event::End)
      select(c, static_cast<int>(entries_.size()) - 1);
    else if (key == Event::ArrowUp)
      --scroll_;
    else if (key == Event::ArrowDown)
      ++scroll_;
    else if (key == Event::PageDown)
      scroll_ += std::max(1, c.height - 17);
    else if (key == Event::PageUp)
      scroll_ -= std::max(1, c.height - 17);
    else if (k('d')) {
      expanded_ = !expanded_;
      scroll_ = width_ = 0;
      if (expanded_) updateDetails();
    } else if (k('j') || k('k'))
      changePattern(c, k('j') ? -1 : 1);
    else if (k('1') || k('2') || k('3') || k('4') || k('s')) {
      int part = k('s') ? (scope_.part + 1) % 4 : key.character()[0] - '1';
      scope_.part = static_cast<Recall::Part>(part);
      if (k('4')) scope_.pattern = pattern(c).id;
      review(c);
    } else if (key == Event::Return && view_.ready()) {
      player_.leave(c);
      const auto cursor = c.cursor;
      std::string error;
      if (!c.session.acceptExternal(view_, error)) {
        message_ = error;
        return true;
      }
      c.cursor = cursor;
      c.cursor.generation = c.session.projectGeneration();
      c.cursor.sync(c.session);
      c.flash = "Restored to working copy · Ctrl+Z undoes · Ctrl+S saves";
      entries_.clear();
      view_ = {};
      return false;
    }
  }
  return true;
}

Hints HistoryPanel::hints() const {
  if (naming_) return {{"⏎", "Keep"}, {"^U", "Clear"}, {"Esc", "Cancel"}};
  Hints result{{"n", "Checkpoint"}, {"Tab", "Filter"}, {"^T", "Refresh"}, {"Esc", "Close"}};
  if (!entries_.empty()) {
    result.insert(result.begin() + 1, {{"←→", "Version"}, {"↑↓", "Scroll"}, {"d", expanded_ ? "Summary" : "Details"}});
    if (scope_.part == Recall::Pattern) result.insert(result.begin() + 2, {"j k", "Pattern"});
  }
  return result;
}

Element HistoryPanel::render(Context& c) {
  auto badgeKey = [&](std::string text, Event event, Color col, bool active = false) {
    return c.button(badge(text, col, active), event);
  };
  auto key = [&](const std::string& label, char k, Color col, bool active = false) {
    return badgeKey(label, Event::Character(k), col, active);
  };
  if (naming_) {
    const auto title = keep_ ? "Keep the selected version" : "Name the current working copy";
    auto input = hbox({text("  › ") | color(palette::accent), text(fitTail(label_, c.width-9)) | bold | color(palette::text),
                       text("▎") | color(palette::value), filler()}) |
                 bgcolor(palette::raised);
    auto note = message_.empty() ? "Saves a checkpoint and leaves the project file alone." : message_;
    return pane(
        "Versions",
        vbox({filler(), text("  " + std::string(title)) | bold | color(palette::lilac), text(""), input, text(""),
              text("  " + fit(note, c.width - 6)) | color(message_.empty() ? palette::dim : palette::record), text(""),
              hbox({text("  "), badgeKey("Enter  Keep", Event::Return, palette::green, true), text("  "),
                    badgeKey("Esc  Cancel", Event::Escape, palette::dim)}),
              filler()}),
        true);
  }
  const int n = static_cast<int>(entries_.size());
  auto filter = std::string("Tab  ") + filters[filter_] + " " + std::to_string(n);
  auto bar =
      hbox({text(" VERSIONS  ") | color(palette::accent) | bold, badgeKey(filter, Event::Tab, palette::lilac, true),
            filler(), key(c.width < 72 ? "n  Checkpoint" : "n  Name working copy", 'n', palette::value), text(" ")});
  if (entries_.empty()) {
    Elements help{filler()};
    if (message_.empty()) {
      const auto status = filter_ == 3   ? "No conflicting autosaves"
                          : filter_ == 2 ? "No earlier saves"
                          : filter_ == 1 ? "No named checkpoints"
                                         : "Keep a version you like";
      help.push_back(text(status) | bold | hcenter);
      help.push_back(text(""));
      help.push_back(key("n  Name working copy", 'n', palette::green, true) | hcenter);
      help.push_back(text(""));
      std::string retention =
          c.session.config().previousSaves
              ? "Studio keeps up to " + std::to_string(c.session.config().previousSaves) + " previous saves."
              : "Automatic history is off in Settings.";
      help.push_back(text(fit(retention, c.width - 6)) | color(palette::dim) | hcenter);
      help.push_back(text(fit("Checkpoints stay until you remove their files.", c.width - 6)) | color(palette::dim) |
                     hcenter);
    } else
      help.push_back(text(fit(message_, c.width - 6)) | color(palette::record) | hcenter);
    help.push_back(filler());
    return vbox({bar, pane("History", vbox(help), true) | flex});
  }
  Elements content;
  const int left = c.width >= 86 ? std::clamp(c.width / 4, 25, 42) : 0;
  const int width = std::max(12, c.width - left - 4);
  const auto pos = std::to_string(selected_ + 1) + "/" + std::to_string(n);
  if (left) {
    Elements rows;
    const int visible = std::max(1, (c.height - 8) / 2);
    int first = std::clamp(selected_ - visible / 2, 0, std::max(0, n - visible));
    for (int i = first; i < std::min(n, first + visible); ++i) {
      const auto& item = entries_[i];
      bool on = i == selected_;
      auto ink = item.kind == VersionKind::Conflict ? palette::record
                 : item.kind == VersionKind::Named  ? palette::value
                                                    : palette::text;
      auto title = std::string(on ? " › " : "   ") + fit(item.title, left - 6);
      auto line =
          vbox({text(title) | bold, text("   " + fit(date(item), left - 6)) | color(on ? palette::bg : palette::dim)});
      line = on ? line | bgcolor(palette::lilac) | color(palette::bg) : line | color(ink);
      rows.push_back(c.item(line, [this, i](Context& ctx) { select(ctx, i); }, {}, std::nullopt));
    }
    rows.push_back(filler());
    content.push_back(pane("← →  " + pos, vbox(rows), false) | size(WIDTH, EQUAL, left));
  }

  const auto& info = entries_[selected_];
  Elements right{hbox({badgeKey("‹", Event::ArrowLeft, palette::lilac), text(" " + pos + " ") | color(palette::dim),
                       badgeKey("›", Event::ArrowRight, palette::lilac), text(" " + fit(info.title, width - 20)) | bold,
                       filler()})};
  auto when = date(info) + " UTC";
  auto rev = info.revision.empty() ? "local recovery" : info.revision.substr(0, 8);
  right.push_back(hbox({text(" " + when + "  ·  " + rev) | color(palette::dim), filler(),
                        key("p  Keep", 'p', view_.version() ? palette::value : palette::faint)}));
  right.push_back(separator());
  Elements parts;
  for (int i = 0; i < 4; ++i) {
    std::string label = std::to_string(i + 1) + " " + scopes[i];
    if (i == Recall::Pattern) label += " " + fit(scope_.pattern, std::clamp(width - 41, 3, 16));
    bool on = scope_.part == i;
    parts.push_back(key(label, static_cast<char>('1' + i), on ? palette::accent : palette::dim, on));
  }
  right.push_back(hbox(parts));
  const auto& changes = expanded_ ? details_ : view_.changes;
  if (width_ != width) {
    width_ = width;
    lines_.clear();
    for (const auto& line : changes) wrapLine(lines_, line, std::max(10, width - 2));
  }
  const bool ready = view_.ready() && view_.previewDocument(false) != view_.previewDocument(true);
  auto warning = !message_.empty() ? message_ : view_.error;
  const std::string summary = !warning.empty() ? warning
                              : !ready         ? "Matches working copy"
                                       : std::to_string(changes.size()) + (expanded_ ? " fields / cells" : " changes") +
                                             (scope_.part == Recall::Pattern ? " · j k choose pattern" : "");
  right.push_back(
      hbox({text(" " + fit(summary, width - 14)) | color(warning.empty() ? palette::lilac : palette::record), filler(),
            key(expanded_ ? "d  Summary" : "d  Details", 'd', palette::value)}));
  const auto total = static_cast<int>(lines_.size());
  const auto available = std::max(1, c.height - 15 - (ready ? player_.height(width) + 1 : 0));
  scroll_ = std::clamp(scroll_, 0, std::max(0, total - available));
  Elements rows;
  for (int i = scroll_; i < std::min(total, scroll_ + available); ++i)
    rows.push_back(text(" " + lines_[i]) | color(palette::text));
  rows.push_back(filler());
  right.push_back(c.item(vbox(rows) | flex, {}, {}, std::nullopt));
  right.push_back(separator());
  if (ready) {
    right.push_back(player_.render(c, width, false, "Version"));
    right.push_back(separator());
  }
  auto action = ready ? badgeKey("Enter  Restore", Event::Return, palette::green, true)
                      : badgeKey("r  Refresh", Event::CtrlT, palette::value);
  auto status = total > available
                    ? "↑↓ " + std::to_string(scroll_ + 1) + "–" + std::to_string(std::min(total, scroll_ + available)) +
                          " of " + std::to_string(total)
                : ready ? "Ctrl+Z undoes"
                        : "";
  right.push_back(hbox({action, text("  " + status) | color(palette::dim), filler(),
                        badgeKey("Esc Close", Event::Escape, palette::dim)}));
  content.push_back(pane("Compare with working copy", vbox(right), true) | flex);
  return vbox({bar, hbox(content) | flex});
}
}  // namespace ion::ui
