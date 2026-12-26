#include "ui/check_panel.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <ftxui/screen/string.hpp>
#include <numeric>
#include <sstream>

#include "studio/polyphony.h"
#include "ui/review_text.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
Color ink(Severity level) {
  return level == Severity::Error ? palette::record : level == Severity::Warning ? palette::accent : palette::value;
}
const char* mark(Severity level) {
  return level == Severity::Error ? "×" : level == Severity::Warning ? "!" : "i";
}
std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string address(const CheckLocation& at, bool compact = false) {
  std::string label;
  auto join = [&](std::string part) {
    if (!label.empty()) label += "  ";
    label += part;
  };
  if (at.track >= 0) join("T" + std::to_string(at.track + 1));
  if (!at.pattern.empty()) join((compact ? "#" : "Pattern ") + at.pattern);
  if (at.globalLane) join("Song");
  const double row = at.row >= 0 ? at.row : at.absolute;
  if (row >= 0) join((compact ? "·" : "row ") + decimal(row, 2));
  if (!compact) {
    if (at.scope >= kMaxTracks) join(scopeKey(at.scope));
    if (at.order >= 0) join("order " + std::to_string(at.order + 1) + "." + std::to_string(at.repeat + 1));
    if (at.pad >= 0) join("pad " + std::to_string(at.pad + 1));
    if (at.clip >= 0) join("clip " + std::to_string(at.clip + 1));
    if (at.pitch >= 0) join("key " + std::to_string(at.pitch));
    if (at.source >= 0 && at.pitch < 0) join("note " + std::to_string(at.source + 1));
  }
  return label.empty() ? "Project" : label;
}
constexpr std::array<const char*, 3> levels = {"Errors", "Issues", "All"};
}  // namespace

void CheckPanel::open(Context& c) {
  destination.reset();
  repairFile.clear();
  through_ = 2;
  track_ = -1;
  typing_ = false;
  query_.clear();
  selected_ = 0;
  update(c);
}

void CheckPanel::update(Context& c) {
  message_.clear();
  try {
    report_ = checkProject(c.session);
  } catch (const std::exception& error) {
    report_ = {};
    message_ = error.what();
  }
  filter();
}

void CheckPanel::tick(Context& c) {
  if (report_.loading && !c.session.samplesLoading()) update(c);
}

void CheckPanel::filter() {
  filtered_.clear();
  std::istringstream in(lower(query_));
  std::vector<std::string> terms;
  for (std::string term; in >> term;) terms.push_back(std::move(term));
  for (int i = 0; i < static_cast<int>(report_.findings.size()); ++i) {
    const auto& f = report_.findings[i];
    if (static_cast<int>(f.level) > through_ || (track_ >= 0 && f.at.track != track_)) continue;
    if (!terms.empty()) {
      auto text = lower(f.code + " " + f.title + " " + f.action + " " + address(f.at) + " " + f.at.target + " " +
                        f.at.file + " " + severityName(f.level) + " " + checkPageName(f.page));
      if (!std::all_of(terms.begin(), terms.end(),
                       [&](const auto& word) { return text.find(word) != std::string::npos; }))
        continue;
    }
    filtered_.push_back(i);
  }
  select(selected_);
}

void CheckPanel::select(int index) {
  selected_ = std::clamp(index, 0, std::max(0, static_cast<int>(filtered_.size()) - 1));
  scroll_ = end_ = 0;
}
const Finding* CheckPanel::current() const {
  return filtered_.empty() ? nullptr : &report_.findings[filtered_[selected_]];
}
int CheckPanel::visited(int height) const {
  return std::max(2, height - 17);
}
bool CheckPanel::handle(Context& c, const Event& e) {
  auto is = [&](char k) { return e == Event::Character(k); };
  if (typing_ && e == Event::Return) {
    typing_ = false;
    return true;
  }
  if (e == Event::Escape) {
    if (!typing_ && query_.empty()) return false;
    typing_ = false;
    query_.clear();
    filter();
  } else if (e == Event::CtrlD) {
    update(c);
  } else if (e == Event::CtrlU || (typing_ && (e.is_character() || e == Event::Backspace))) {
    if (e == Event::CtrlU)
      query_.clear();
    else if (e == Event::Backspace) {
      eraseGlyph(query_);
    } else if (query_.size() + e.character().size() <= 80)
      query_ += e.character();
    selected_ = 0;
    filter();
  } else if (is('/'))
    typing_ = true;
  else if (e == Event::Tab || e == Event::TabReverse ||
           (e == Event::Character('0') || trackKey(c, e, track_))) {
    if (e == Event::Tab)
      through_ = (through_ + 2) % 3;
    else if (e == Event::TabReverse)
      through_ = (through_ + 1) % 3;
    else {
      int want = trackKey(c, e, track_).value_or(-1);
      track_ = track_ == want ? -1 : want;
    }
    selected_ = 0;
    filter();
  } else if (e == Event::ArrowUp || is('k'))
    select(selected_ - 1);
  else if (e == Event::ArrowDown || is('j'))
    select(selected_ + 1);
  else if (e == Event::Home)
    select(0);
  else if (e == Event::End)
    select(static_cast<int>(filtered_.size()) - 1);
  else if (e == Event::PageUp)
    select(selected_ - visited(c.height));
  else if (e == Event::PageDown)
    select(selected_ + visited(c.height));
  else if (e == Event::ArrowRight)
    scroll_ = std::min(end_, scroll_ + 1);
  else if (e == Event::ArrowLeft)
    scroll_ = std::max(0, scroll_ - 1);
  else if (e == Event::Return && current()) {
    destination = *current();
    return false;
  } else if (is('b') && current() && !current()->at.file.empty()) {
    repairFile = current()->at.file;
    return false;
  } else if (e == Event::F4 && current() && current()->canFit) {
    const int tr = current()->at.track;
    // Recheck after possible controller edits while the panel was open.
    auto fresh = checkProject(c.session);
    auto issue = std::find_if(fresh.findings.begin(), fresh.findings.end(),
                              [&](const auto& f) { return f.at.track == tr && f.canFit; });
    bool changed = issue != fresh.findings.end() && fitVoices(c.session, tr, issue->need);
    update(c);
    if (changed)
      c.flash = "Track " + std::to_string(tr + 1) + " · " + std::to_string(issue->need) + " voices · Ctrl+Z undoes";
    else
      c.flash = "Voice settings changed · check refreshed";
  } else if (e == Event::CtrlZ || e == Event::CtrlY) {
    const auto edit = e == Event::CtrlZ ? c.session.undo() : c.session.redo();
    c.flash = edit.empty() ? "No edit available" : (e == Event::CtrlZ ? "Undid " : "Redid ") + edit;
    update(c);
  } else if (is('q'))
    return false;
  return true;
}

Hints CheckPanel::hints() const {
  if (typing_) return {{"⏎", "Keep filter"}, {"^U", "Clear"}, {"Esc", "Cancel"}, {"↑↓", "Select"}};
  Hints h{{"⏎", "Go to"}, {"↑↓", "Select"}, {"Tab", "Level"}, {"/", "Find"}, {"^D", "Rescan"}, {"Esc", "Close"}};
  if (end_ > 0) h.insert(h.begin() + 2, {"←→", "Details"});
  if (current() && current()->canFit) h.insert(h.begin() + 1, {"F4", "Fit voices"});
  if (current() && !current()->at.file.empty()) h.insert(h.begin() + 1, {"b", "Relink"});
  h.push_back({"1–8", "Track"});
  h.push_back({"0", "All"});
  return h;
}

Element CheckPanel::render(Context& c) {
  const int width = c.width;
  auto toggle = [&](std::string label, Color col, Event key, bool on = false) {
    return c.button(badge(label, col, on), key);
  };
  const auto& counts = report_.counts;
  Elements heading{text(width < 70 ? " DOCTOR  " : " PROJECT DOCTOR  ") | bold | color(palette::accent)};
  const std::array<const char*, 3> names = {"error", "warning", "note"};
  for (int i = 0; i < 3; ++i) {
    const auto level = static_cast<Severity>(i);
    heading.push_back(text(" " + std::string(mark(level)) + " " + std::to_string(counts[i]) +
                           (width < 75 ? "" : " " + std::string(names[i]) + (counts[i] == 1 ? "" : "s")) + " ") |
                      bold | color(counts[i] ? ink(level) : palette::faint));
  }
  heading.push_back(filler());
  heading.push_back(toggle("Tab  " + std::string(levels[through_]), palette::lilac, Event::Tab, true));
  heading.push_back(text(" "));
  Elements strips{text(" "), toggle("0  All", palette::value, Event::Character('0'), track_ < 0)};
  const int bank = std::max(0, track_ < 0 ? c.track : track_) / 8 * 8;
  if (bank) strips.push_back(text(" …") | color(palette::dim));
  for (int i = bank; i < std::min(bank + 8, c.session.trackCount()); ++i) {
    const auto count = report_.attacks[i] + report_.clips[i];
    auto col = count ? palette::green : palette::dim;
    strips.push_back(text(" "));
    strips.push_back(toggle(std::to_string(i + 1) + (width < 94 ? "" : " " + fit(std::to_string(count), 5)), col,
                            Event::Character(static_cast<char>('1' + i - bank)), track_ == i));
  }
  if (bank + 8 < c.session.trackCount()) strips.push_back(text(" …") | color(palette::dim));
  strips.push_back(filler());
  if (width >= 100) strips.push_back(text("attacks + clips  ") | color(palette::dim));
  Elements top{hbox(heading), hbox(strips)};
  const auto* f = current();
  auto where = std::to_string(f ? selected_ + 1 : 0) + "/" + std::to_string(filtered_.size());
  std::string search =
      query_.empty() && !typing_ ? "Search findings" : fitTail(query_, width - 24) + (typing_ ? "▏" : "");
  top.push_back(hbox({text(" "), toggle("/", palette::accent, Event::Character('/'), typing_),
                      text(" " + search) | color(typing_ || !query_.empty() ? palette::text : palette::dim), filler(),
                      text(where + "  ") | color(palette::lilac)}));
  if (!f) {
    const bool filtered = !report_.findings.empty();
    auto status = !message_.empty() ? message_ : filtered ? "No findings match these filters" : "No issues found";
    auto help = filtered ? "0 shows all tracks · Tab sets severity · Esc clears search"
                         : "Use Export to measure the audio before delivery.";
    top.push_back(pane("Check",
                       vbox({filler(),
                             text(fit(status, width - 6)) | bold | hcenter |
                                 color(message_.empty() ? palette::green : palette::record),
                             text(""), text(fit(help, width - 6)) | hcenter | color(palette::dim), filler()}),
                       true) |
                  flex);
    return vbox(top);
  }
  Elements rows;
  auto count = static_cast<int>(filtered_.size());
  auto visible = visited(c.height);
  int first = std::clamp(selected_ - visible / 2, 0, std::max(0, count - visible));
  for (int i = first; i < std::min(count, first + visible); ++i) {
    const auto& finding = report_.findings[filtered_[i]];
    bool on = selected_ == i;
    auto col = ink(finding.level);
    int label = width < 80 ? 14 : width < 105 ? 17 : 24;
    int times = width < 75 ? 0 : 8;
    std::string n = times && finding.count > 1 ? "×" + std::to_string(finding.count) : "";
    auto line = hbox({text(on ? " › " : "   ") | color(on ? palette::bg : palette::faint),
                      text(std::string(mark(finding.level)) + " ") | bold | color(on ? palette::bg : col),
                      text(fit(address(finding.at, true), label - 1)) | size(WIDTH, EQUAL, label) |
                          color(on ? palette::bg : palette::lilac),
                      text(fit(finding.title, width - label - times - 9)) | bold | flex,
                      text(n + " ") | color(on ? palette::bg : palette::dim)});
    line = on ? line | color(palette::bg) | bgcolor(col) : line | color(palette::text);
    rows.push_back(c.item(line, [this, i](Context&) { select(i); }));
  }
  rows.push_back(filler());
  auto title = std::string("Findings");
  if (track_ >= 0) title += "  ·  " + trackLabel(c, track_);
  if (count > visible)
    title += "  " + std::to_string(first + 1) + "–" + std::to_string(std::min(first + visible, count));
  top.push_back(pane(title, vbox(rows), true) | flex);
  const int detail = std::max(1, c.height - 10 - visible);
  auto col = ink(f->level);
  std::vector<std::string> lines;
  auto add = [&](const std::string& s) { wrapLine(lines, s, width - 6); };
  add(f->title);
  int titleEnd = static_cast<int>(lines.size());
  add(address(f->at) + (f->count > 1 ? "  ×" + std::to_string(f->count) : ""));
  if (!f->at.target.empty()) add(f->at.target);
  int addrEnd = static_cast<int>(lines.size());
  add(f->action);
  if (!f->at.file.empty()) add(f->at.file);
  const int room = std::max(1, detail - 2);
  end_ = std::max(0, static_cast<int>(lines.size()) - room);
  scroll_ = std::clamp(scroll_, 0, end_);
  Elements details;
  for (int i = scroll_; i < std::min(scroll_ + room, static_cast<int>(lines.size())); ++i) {
    auto line = text(" " + lines[i]);
    details.push_back(i < titleEnd  ? line | color(col) | bold
                      : i < addrEnd ? line | color(palette::lilac)
                                    : line | color(palette::text));
  }
  details.push_back(filler());
  auto page = f->at.order < 0 && !f->at.pattern.empty() ? "Pool" : checkPageName(f->page);
  Elements actions{text(" "), toggle(std::string("Enter  ") + page, palette::green, Event::Return, true)};
  if (f->canFit) {
    actions.push_back(text(" "));
    actions.push_back(toggle("F4  Fit " + std::to_string(f->need), palette::accent, Event::F4));
  }
  if (!f->at.file.empty()) {
    actions.push_back(text(" "));
    actions.push_back(toggle("b Relink", palette::lilac, Event::Character('b')));
  }
  actions.push_back(filler());
  if (end_ > 0) {
    actions.push_back(toggle("‹", palette::value, Event::ArrowLeft));
    actions.push_back(toggle("›", palette::value, Event::ArrowRight));
    actions.push_back(text(" "));
  }
  details.push_back(hbox(actions));
  top.push_back(pane(f->code, vbox(details), col) | size(HEIGHT, EQUAL, detail + 1));
  return vbox(top);
}
}  // namespace ion::ui
