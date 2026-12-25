#include "ui/proposal_panel.h"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "project/changes.h"
#include "project/document.h"
#include "ui/review_text.h"
#include "ui/theme.h"

namespace ion::ui {
using namespace ftxui;
void ProposalPanel::poll(Context& c, bool reset) {
  std::error_code ec;
  const auto stamp = std::filesystem::last_write_time(proposalDirectory(c.session), ec);
  if (!reset && stamp == time_) return;
  time_ = stamp;
  const auto count = pending_;
  pending_ = 0;
  if (ec) return;
  try {
    pending_ = static_cast<int>(listProposals(c.session).size());
    // A reload or accepted edit advances the generation. Keep its result
    // message visible even when the new document already has pending work.
    if (!reset && pending_ > count)
      c.flash = std::to_string(pending_) + (pending_ == 1 ? " proposal" : " proposals") + " waiting · Ctrl+P reviews";
  } catch (const std::exception&) { /* Show directory errors only on an explicit review. */
  }
}

void ProposalPanel::open(Context& c) {
  selected_ = 0;
  archived_ = false;
  details_ = false;
  refill(c);
}

void ProposalPanel::select(Context& c, int index) {
  player_.leave(c);
  selected_ = std::clamp(index, 0, std::max(0, static_cast<int>(items_.size()) - 1));
  offset_ = 0;
  wrappedWidth_ = 0;
  lines_.clear();
  detailRows_.clear();
  view_ = {};
  if (items_.empty()) return;
  error_.clear();
  const auto& info = items_[selected_];
  advanced_ = info.revision != c.session.revision();
  view_ = c.session.reviewProposal(info.id);
  const auto& changes = view_.changes;
  const auto includes = [&](std::string_view needle) {
    return std::any_of(changes.begin(), changes.end(), [&](const auto& row) { return row.starts_with(needle); });
  };
  player_.reset(
      c, (includes("Chord draft") || includes("Harmony  ")) && !includes("Pattern ") && !includes("Arrangement"));
  if (view_.proposal() && view_.proposal()->info.archived != archived_)
    view_.error = "Proposal moved · Ctrl+P refreshes";
  if (details_) updateDetails();
}

void ProposalPanel::refill(Context& c, bool keep) {
  const auto id = keep && !items_.empty() ? items_[selected_].id : std::string{};
  items_.clear();
  error_.clear();
  try {
    items_ = listProposals(c.session, archived_);
  } catch (const std::exception& e) {
    error_ = e.what();
  }
  if (!archived_) pending_ = static_cast<int>(items_.size());
  if (!id.empty())
    for (std::size_t i = 0; i < items_.size(); ++i)
      if (items_[i].id == id) selected_ = static_cast<int>(i);
  select(c, selected_);
}

void ProposalPanel::updateDetails() {
  detailRows_.clear();
  if (!view_.proposal()) return;
  try {
    auto before = view_.ready() ? std::string_view(view_.previewDocument(false)) : view_.proposal()->base();
    auto after = view_.ready() ? std::string_view(view_.previewDocument(true)) : view_.proposal()->proposed();
    detailRows_ = detailProject(parseDocument(before), parseDocument(after));
  } catch (const std::exception& e) {
    detailRows_.push_back(e.what());
  }
}

bool ProposalPanel::handle(Context& c, const Event& key) {
  if (key == Event::Escape || key == Event::Character('q')) {
    player_.leave(c);
    view_ = {};
    items_.clear();
    detailRows_.clear();
    return false;
  }
  if (key == Event::Tab || key == Event::TabReverse) {
    archived_ = !archived_;
    selected_ = 0;
    items_.clear();
    refill(c);
  } else if (key == Event::CtrlP || key == Event::Character('r')) {
    refill(c, true);
  } else if (!items_.empty()) {
    if (player_.handle(c, key, view_)) return true;
    if (key == Event::ArrowLeft || key == Event::ArrowRight) {
      select(c, selected_ + (key == Event::ArrowLeft ? -1 : 1));
    } else if (key == Event::ArrowUp)
      --offset_;
    else if (key == Event::ArrowDown)
      ++offset_;
    else if (key == Event::PageUp)
      offset_ -= std::max(1, c.height - 16);
    else if (key == Event::PageDown)
      offset_ += std::max(1, c.height - 16);
    else if (key == Event::Home)
      offset_ = 0;
    else if (key == Event::End)
      offset_ = 10000000;
    else if (key == Event::Character('d')) {
      details_ = !details_;
      wrappedWidth_ = 0;
      offset_ = 0;
      if (details_) updateDetails();
    } else if (key == Event::Character('x')) {
      try {
        archiveProposal(c.session, items_[selected_].id, !archived_);
        if (archived_) ++pending_;
        c.flash = archived_ ? "Restored to inbox" : "Archived · Tab opens the archive";
        refill(c);
      } catch (const std::exception& e) {
        error_ = e.what();
      }
    } else if (key == Event::Return && view_.ready()) {
      player_.leave(c);
      std::string error;
      const auto cursor = c.cursor;
      if (!c.session.acceptExternal(view_, error)) {
        view_.error = error;
        return true;
      }
      c.cursor = cursor;
      c.cursor.generation = c.session.projectGeneration();
      c.cursor.sync(c.session);
      if (!archived_) pending_ = std::max(0, pending_ - 1);
      c.flash = "Applied proposal · Ctrl+S saves · Ctrl+Z undoes";
      view_ = {};
      items_.clear();
      detailRows_.clear();
      return false;
    }
  }
  return true;
}

Hints ProposalPanel::hints() const {
  Hints result{{"Esc", "Close"}, {"Tab", archived_ ? "Inbox" : "Archive"}, {"^P", "Refresh"}};
  if (!items_.empty()) {
    result.push_back({"←→", "Choose"});
    result.push_back({"↑↓", "Scroll"});
    result.push_back({"d", details_ ? "Summary" : "Details"});
    result.push_back({"x", archived_ ? "Restore" : "Archive"});
  }
  return result;
}

Element ProposalPanel::render(Context& c) {
  int count = static_cast<int>(items_.size());
  auto key = [&](std::string name, Event event, Color ink, bool on = false) {
    return c.button(badge(name, ink, on), event);
  };
  auto bar = hbox({text(" PROPOSALS  ") | bold | color(palette::accent),
                   archived_ ? key("Inbox " + std::to_string(pending_), Event::Tab, palette::text)
                             : badge("Inbox " + std::to_string(pending_), palette::lilac),
                   text(" "), archived_ ? badge("Archive", palette::lilac) : key("Archive", Event::Tab, palette::text),
                   filler(), text(fit(c.session.name(), std::max(1, c.width - 40)) + " ") | color(palette::dim)});
  if (!count) {
    auto empty = !error_.empty() ? error_ : archived_ ? "No archived proposals" : "Your inbox is empty";
    Elements center{filler(), text(fit(empty, c.width - 6)) | bold |
                                  color(error_.empty() ? palette::text : palette::record) | hcenter};
    if (!archived_ && error_.empty()) {
      center.push_back(text(""));
      center.push_back(text(fit("An agent can submit an edit with ion-song propose.", c.width - 5)) |
                       color(palette::dim) | hcenter);
      center.push_back(text(fit("Review it here before it touches the song.", c.width - 5)) | color(palette::dim) |
                       hcenter);
    }
    center.push_back(text(""));
    center.push_back(key("Ctrl+P  Refresh", Event::CtrlP, palette::value) | hcenter);
    center.push_back(filler());
    return vbox({bar, pane(archived_ ? "Archive" : "Inbox", vbox(center), true) | flex});
  }
  const auto& info = items_[selected_];
  const bool wide = c.width >= 92;
  const int listWidth = wide ? std::clamp(c.width / 4, 26, 40) : 0;
  int width = std::max(20, c.width - listWidth - 4);
  auto position = std::to_string(selected_ + 1) + "/" + std::to_string(count);
  Elements content;
  if (wide) {
    Elements titles;
    int visible = std::max(1, (c.height - 7) / 3);
    int first = std::clamp(selected_ - visible / 2, 0, std::max(0, count - visible));
    for (int i = first; i < std::min(count, first + visible); ++i) {
      const auto& row = items_[i];
      auto title = hbox({text(i == selected_ ? " › " : "   "), text(fit(row.title, listWidth - 6)) | bold, filler()});
      auto desc = text("   " + fit(row.createdAt.substr(0, 16), listWidth - 6));
      auto item = vbox({title, desc | color(i == selected_ ? palette::bg : palette::dim)});
      item = i == selected_ ? item | color(palette::bg) | bgcolor(palette::lilac) : item | color(palette::text);
      titles.push_back(c.item(item, [this, i](Context& ctx) { select(ctx, i); }, {}, std::nullopt));
      titles.push_back(text(""));
    }
    titles.push_back(filler());
    content.push_back(pane("← →  " + position, vbox(titles), false) | size(WIDTH, EQUAL, listWidth));
  }
  const auto& review = view_;
  const bool ok = review.ready();
  const int conflicts = static_cast<int>(review.conflicts.size());
  std::string state = !error_.empty()         ? error_
                      : !review.error.empty() ? review.error
                      : conflicts             ? "Overlapping edits · resolve before applying"
                      : advanced_             ? "Ready · merged with newer work"
                      : c.session.dirty()     ? "Ready · your current edits stay"
                                              : "Ready to apply";
  const auto& edits = details_ ? detailRows_ : review.changes;
  if (wrappedWidth_ != width) {
    wrappedWidth_ = width;
    lines_.clear();
    if (!info.message.empty()) wrapLine(lines_, info.message, width - 2);
    messageEnd_ = static_cast<int>(lines_.size());
    for (const auto& row : review.conflicts) wrapLine(lines_, "! " + row, width - 2);
    conflictEnd_ = static_cast<int>(lines_.size());
    for (const auto& row : edits) wrapLine(lines_, row, width - 2);
  }
  const int total = static_cast<int>(lines_.size());
  const bool haveAudio = review.ready() || review.proposal();
  const int visible = std::max(1, c.height - 13 - (haveAudio ? player_.height(width) + 1 : 0));
  offset_ = std::clamp(offset_, 0, std::max(0, total - visible));
  Elements right;
  right.push_back(hbox({key("‹", Event::ArrowLeft, palette::lilac), text(" " + position + " ") | color(palette::dim),
                        key("›", Event::ArrowRight, palette::lilac),
                        text(" " + fit(info.title, width - 21)) | bold | color(palette::text), filler()}));
  auto since = info.createdAt + "   ·   base " + info.revision.substr(0, 8) + (wide ? "   ·   " + info.id : "");
  right.push_back(text(" " + fit(since, width - 2)) | color(palette::dim));
  right.push_back(text(" " + fit(state, width - 2)) | bold |
                  color(ok && error_.empty() ? palette::green : palette::record));
  right.push_back(separator());
  right.push_back(hbox(
      {text(" " + std::to_string(edits.size()) + (details_ ? " fields / cells" : " changes")) | bold |
           color(palette::lilac),
       filler(), key(details_ ? "d  Summary" : "d  Details", Event::Character('d'), palette::value),
       text(total > visible ? " " + std::to_string(offset_ + 1) + "–" +
                                  std::to_string(std::min(total, offset_ + visible)) + " / " + std::to_string(total)
                            : "") |
           color(palette::dim)}));
  Elements rows;
  for (int i = offset_; i < std::min(total, offset_ + visible); ++i)
    rows.push_back(text(" " + lines_[i]) | color(i < messageEnd_    ? palette::accent
                                                 : i < conflictEnd_ ? palette::record
                                                                    : palette::text));
  rows.push_back(filler());
  right.push_back(c.item(vbox(rows) | flex, {}, {}, std::nullopt));
  right.push_back(separator());
  if (haveAudio) {
    right.push_back(player_.render(c, width, !review.ready()));
    right.push_back(separator());
  }
  right.push_back(hbox(
      {ok ? key("Enter  Apply", Event::Return, palette::green, true) : key("r  Refresh", Event::CtrlP, palette::value),
       text(" "), key(archived_ ? "x  Restore" : "x  Archive", Event::Character('x'), palette::text), filler(),
       key("Esc  Close", Event::Escape, palette::dim)}));
  content.push_back(pane(archived_ ? "Archived proposal" : "Review", vbox(right), true) | flex);
  return vbox({bar, hbox(content) | flex});
}
}  // namespace ion::ui
