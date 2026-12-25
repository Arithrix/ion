#include "ui/repair_panel.h"

#include <algorithm>
#include <stdexcept>

#include "ui/sample_view.h"
#include "ui/studio.h"

namespace ion::ui {
using namespace ftxui;
namespace {
auto key(char k) {
  return k == 9 ? Event::Tab : Event::Character(k);
}
std::string amount(std::size_t n) {
  return std::to_string(n);
}
int first(int active, int visible, int n) {
  return std::clamp(active - visible / 2, 0, std::max(0, n - visible));
}
auto item(const std::string& label, bool selected, Color tone, int width) {
  auto line = hbox({text(" " + fit(label, width - 2)), filler()});
  return selected ? line | bgcolor(tone) | color(palette::bg) | bold : line | color(tone);
}
std::string destination(const MediaUse& use) {
  auto track = "T" + std::to_string(use.track + 1);
  if (use.pad >= 0) return track + "  pad " + std::to_string(use.pad + 1);
  return track + (use.pattern.empty() ? "  song" : "  pattern " + use.pattern) + "  row " + decimal(use.row, 3) +
         "  clip " + std::to_string(use.clip + 1);
}
}  // namespace

void RepairPanel::open(Context& c, std::span<const SampleEntry> rows, const std::string& focus) {
  rows_ = rows;
  index_.emplace(rows_);
  staged_.clear();
  pending_ = false;
  mode_ = Mode::Files;
  onlyBroken_ = true;
  refresh(c, focus);
}
const MediaAsset* RepairPanel::current() const {
  return visible_.empty() ? nullptr : &files_[visible_[selected_]];
}
void RepairPanel::refresh(Context& c, const std::string& focus) {
  files_ = projectMedia(c.session);
  missing_ = 0;
  loading_ = false;
  for (auto& asset : files_) {
    if (asset.needsRepair()) ++missing_;
    loading_ |= asset.loading;
    if (asset.file == focus && !asset.needsRepair()) onlyBroken_ = false;
  }
  if (!missing_) onlyBroken_ = false;
  filter(c, focus);
}

void RepairPanel::filter(Context& c, const std::string& focus) {
  visible_.clear();
  int target = 0;
  for (int i = 0; i < static_cast<int>(files_.size()); i++) {
    const auto& file = files_[i];
    if (onlyBroken_ && !file.needsRepair()) continue;
    if (file.file == focus) target = static_cast<int>(visible_.size());
    visible_.push_back(i);
  }
  select(c, target);
}
void RepairPanel::select(Context& c, int pos) {
  selected_ = std::clamp(pos, 0, std::max(0, static_cast<int>(visible_.size()) - 1));
  use_ = 0;
  query_.clear();
  find(c);
}
void RepairPanel::choose(Context& c, int pos) {
  match_ = std::clamp(pos, 0, std::max(0, static_cast<int>(candidates_.size()) - 1));
  c.session.stopPreview();
  if (!candidates_.empty()) {
    const auto& e = rows_[candidates_[match_].index];
    if (currentSample(e))
      c.session.preview(e.path, false);
    else
      message_ = "File changed · refresh the index before using it";
  }
}
void RepairPanel::find(Context& c) {
  pending_ = false;
  candidates_.clear();
  message_.clear();
  const auto* asset = current();
  int selected = 0;
  if (asset) {
    try {
      if (query_.empty())
        candidates_ = index_->find(*asset);
      else {
        SampleFilter search;
        search.query = query_;
        for (int i : findSamples(rows_, search)) {
          const auto& e = rows_[i];
          if (e.status() == "ready" && e.path != asset->resolved && asset->accepts(e.info))
            candidates_.push_back({i, 0, false, e.name == asset->resolved.filename().string(),
                                   e.info.seconds + .5 / kSampleRate < asset->windowEnd});
        }
      }
      if (auto it = staged_.find(asset->file); it != staged_.end()) {
        auto here =
            std::find_if(candidates_.begin(), candidates_.end(), [&](auto a) { return a.index == it->second.index; });
        if (here != candidates_.end()) selected = static_cast<int>(here - candidates_.begin());
      }
    } catch (const std::exception& e) {
      message_ = e.what();
    }
  }
  choose(c, selected);
}
void RepairPanel::tick(Context& c, bool settle) {
  if (loading_ && !c.session.samplesLoading() && mode_ == Mode::Files) {
    std::string focus = current() ? current()->file : "";
    refresh(c, focus);
  }
  if (pending_ && (settle || std::chrono::steady_clock::now() - lastKey_ >= std::chrono::milliseconds(30))) find(c);
}

void RepairPanel::stage(Context& c, const MediaAsset& a, const MediaMatch& match) {
  if (staged_.size() >= kMaxMediaLinks && !staged_.contains(a.file))
    throw std::invalid_argument("Apply this batch first");
  const auto& e = rows_[match.index];
  if (!currentSample(e)) throw std::invalid_argument("File changed · refresh the index before using it");
  staged_[a.file] = {match.index, static_cast<int>(a.uses.size()), projectReference(c.session, e.path),
                     match.shortWindow};
}
void RepairPanel::unique(Context& c) {
  int added = 0;
  for (const auto& a : files_) {
    if (!a.needsRepair() || staged_.contains(a.file)) continue;
    auto options = index_->find(a);
    if (options.size() != 1 || options[0].shortWindow) continue;
    stage(c, a, options.front());
    ++added;
  }
  message_ = std::to_string(added) + (added == 1 ? " unique match" : " unique matches") +
             " staged · W to review · listen first";
}
bool RepairPanel::apply(Context& c) {
  std::vector<MediaLink> links;
  for (const auto& [file, choice] : staged_) {
    if (!currentSample(rows_[choice.index])) throw std::invalid_argument("File changed · refresh the sample index");
    links.push_back({file, choice.to, choice.uses});
  }
  c.session.relinkMedia(links);
  c.session.stopPreview();
  c.flash =
      "Relinked " + amount(links.size()) + (links.size() == 1 ? " file" : " files") + " · Ctrl+Z undoes · Ctrl+S saves";
  return true;
}

RepairPanel::Result RepairPanel::handle(Context& c, const Event& e) {
  try {
    tick(c);
    if (mode_ == Mode::Discard) {
      if (e == Event::Return) {
        c.session.stopPreview();
        return Result::Browser;
      }
      mode_ = Mode::Files;
      message_.clear();
      return Result::Stay;
    }
    if (mode_ == Mode::Review) {
      if (e == Event::Escape || e == key('w') || e == key('W'))
        mode_ = Mode::Files;
      else if (e == Event::ArrowDown || e == Event::ArrowUp || e == Event::PageDown || e == Event::PageUp) {
        int move = (e == Event::ArrowDown || e == Event::ArrowUp) ? 1 : std::max(1, (c.height - 12) / 3);
        review_ = std::clamp(review_ + (e == Event::ArrowDown || e == Event::PageDown ? move : -move), 0,
                             static_cast<int>(staged_.size()) - 1);
      } else if (e == key(' ') || e == Event::Delete || e == key('x')) {
        auto it = std::next(staged_.begin(), review_);
        if (e == key(' ')) {
          if (currentSample(rows_[it->second.index]))
            c.session.preview(rows_[it->second.index].path, true);
          else
            throw std::invalid_argument("File changed · refresh the sample index");
        } else {
          staged_.erase(it);
          review_ = std::max(0, std::min(review_, static_cast<int>(staged_.size()) - 1));
          if (staged_.empty()) mode_ = Mode::Files;
        }
      } else if (e == Event::Return && apply(c))
        return Result::Applied;
      return Result::Stay;
    }
    if (mode_ == Mode::Query) {
      if (e == Event::Escape || e == Event::Return) {
        mode_ = Mode::Files;
        if (e == Event::Escape) query_ = savedQuery_;
        find(c);
      } else if (e == Event::ArrowUp || e == Event::ArrowDown) {
        tick(c, true);
        choose(c, match_ + (e == Event::ArrowUp ? -1 : 1));
      } else if (e.is_character() || e == Event::CtrlU || e == Event::Backspace) {
        if (e == Event::Backspace)
          eraseGlyph(query_);
        else if (e == Event::CtrlU)
          query_.clear();
        else if (e.character().size() + query_.size() <= 512)
          query_ += e.character();
        lastKey_ = std::chrono::steady_clock::now();
        pending_ = true;
      }
      return Result::Stay;
    }
    const auto* file = current();
    if (e == Event::Escape || e == key('q') || e == Event::CtrlB || e == key('l')) {
      if (!query_.empty()) {
        query_.clear();
        find(c);
      } else if (!staged_.empty())
        mode_ = Mode::Discard;
      else {
        c.session.stopPreview();
        return Result::Browser;
      }
    } else if (e == Event::Tab || e == Event::TabReverse) {
      onlyBroken_ = !onlyBroken_;
      filter(c, file ? file->file : "");
    } else if (e == key('r')) {
      auto retried = c.session.retryUnavailableMedia();
      std::string focus = file ? file->file : "";
      refresh(c, focus);
      message_ = "Retried " + std::to_string(retried) + " offline sources · no project changes";
    } else if (e == key('a'))
      unique(c);
    else if (e == key('W') || e == key('w')) {
      if (staged_.empty())
        message_ = "Stage a replacement first · Enter picks one · a stages unique matches";
      else {
        c.session.stopPreview();
        review_ = 0;
        mode_ = Mode::Review;
      }
    } else if (file) {
      const auto n = static_cast<int>(visible_.size());
      if (e == Event::ArrowDown || e == Event::ArrowUp)
        select(c, selected_ + (e == Event::ArrowDown ? 1 : -1));
      else if (e == Event::PageDown || e == Event::PageUp)
        select(c, selected_ + ((e == Event::PageDown) ? 1 : -1) * std::max(1, c.height - 15));
      else if (e == Event::Home || e == Event::End)
        select(c, e == Event::Home ? 0 : n - 1);
      else if (e == Event::ArrowLeft || e == Event::ArrowRight)
        choose(c, match_ + (e == Event::ArrowRight ? 1 : -1));
      else if (e == key('[') || e == key(']')) {
        auto uses = static_cast<int>(file->uses.size());
        use_ = (use_ + uses + (e == key(']') ? 1 : -1)) % uses;
      } else if (e == key('/')) {
        savedQuery_ = query_;
        mode_ = Mode::Query;
        message_.clear();
      } else if (e == key('x') || e == Event::Delete) {
        message_ = staged_.erase(file->file) ? "Removed this replacement" : "No replacement staged here";
      } else if (!candidates_.empty()) {
        const auto& match = candidates_[match_];
        if (e == Event::Return) {
          stage(c, *file, match);
          message_ = match.shortWindow ? "Staged · shorter than a source window · W to review"
                                       : "Staged · ↑↓ next file · W to review before applying";
        } else if (e == key(' ')) {
          if (c.module.status().previewing.load(std::memory_order_relaxed))
            c.session.stopPreview();
          else if (currentSample(rows_[match.index]))
            c.session.preview(rows_[match.index].path, true);
          else
            message_ = "File changed · refresh the sample index";
        }
      } else if (e == Event::Return)
        message_ = "Use / for another filename or Esc and i to scan a folder";
    }
  } catch (const std::exception& error) {
    message_ = error.what();
    mode_ = Mode::Files;
  }
  return Result::Stay;
}

Hints RepairPanel::hints() const {
  if (mode_ == Mode::Discard) return {{"⏎", "Discard staged links"}, {"Esc", "Keep reviewing"}};
  if (mode_ == Mode::Review)
    return {{"⏎", "Apply all"}, {"↑↓", "Review"}, {"Spc", "Hear"}, {"x", "Remove"}, {"Esc", "Back"}};
  if (mode_ == Mode::Query) return {{"⏎", "Keep search"}, {"↑↓", "Choose"}, {"^U", "Clear"}, {"Esc", "Cancel"}};
  return {{"↑↓", "File"},  {"←→", "Match"}, {"Spc", "Hear"},  {"⏎", "Stage"}, {"W", "Review"}, {"/", "Find"},
          {"Esc", "Back"}, {"a", "Unique"}, {"x", "Unstage"}, {"[]", "Uses"}, {"r", "Retry"},  {"Tab", "All"}};
}
Element RepairPanel::review(Context& c) {
  int n = static_cast<int>(staged_.size()), page = std::max(1, (c.height - 11) / 3);
  int start = first(review_, page, n), count = 0;
  Elements list;
  for (const auto& [from, link] : staged_) {
    int i = count++;
    if (i < start) continue;
    if (i >= start + page) break;
    const bool on = i == review_;
    auto label = amount(i + 1) + "  ·  " + amount(link.uses) + (link.uses == 1 ? " use" : " uses") +
                 (link.shortWindow ? "  ·  shorter than source window" : "");
    auto line = item(label, on, link.shortWindow ? palette::record : palette::accent, c.width - 3);
    list.push_back(c.item(std::move(line), [this, i](Context&) { review_ = i; }));
    list.push_back(text("  − " + fitTail(abbreviateHome(from), c.width - 7)) | color(palette::dim));
    list.push_back(text("  + " + fitTail(abbreviateHome(link.to), c.width - 7)) | color(palette::green));
  }
  list.push_back(filler());
  return vbox(
      {studioBar(c, "RELINK"),
       text(n == 1 ? " Review this replacement before applying"
                   : " Review all " + amount(n) + " replacements · paths change together") |
           color(palette::text),
       pane("Review  " + amount(review_ + 1) + " / " + amount(n), vbox(std::move(list)), palette::accent) | flex,
       text(" Same names can contain different audio · Space to listen") | color(palette::accent),
       text(" Enter applies one undoable edit · Ctrl+S saves later") | color(palette::green)});
}

Element RepairPanel::references(Context& c, int width) {
  const int page = std::max(1, c.height - 14);
  const int n = static_cast<int>(visible_.size()), start = first(selected_, page, n);
  Elements lines;
  for (int i = start; i < std::min(start + page, n); ++i) {
    const auto& f = files_[visible_[i]];
    bool marked = staged_.contains(f.file);
    auto number = amount(f.uses.size());
    auto flag = marked ? "✓ " : f.needsRepair() ? "! " : f.loading ? "… " : "· ";
    auto label =
        flag + number + "× " + fitTail(f.resolved.filename().string(), width - 10 - static_cast<int>(number.size()));
    auto line = item(label, i == selected_,
                     marked            ? palette::green
                     : f.needsRepair() ? palette::record
                                       : palette::value,
                     width - 2);
    if (mode_ == Mode::Files) line = c.item(std::move(line), [this, i](Context& ctx) { select(ctx, i); });
    lines.push_back(std::move(line));
  }
  if (!n) {
    lines.push_back(text(onlyBroken_ ? " No offline files" : " No media in use") | color(palette::dim));
  }
  lines.push_back(filler());
  auto title = std::string(onlyBroken_ ? "Offline " : "Files ") + amount(n ? selected_ + 1 : 0) + "/" + amount(n);
  return pane(title, vbox(std::move(lines)), palette::value) | size(WIDTH, EQUAL, width);
}
Element RepairPanel::replacements(Context& c, int width) {
  const int page = std::max(1, c.height - 18);
  const int n = static_cast<int>(candidates_.size()), start = first(match_, page, n);
  Elements info;
  auto label = [&](const std::string& s, Color tone) { info.push_back(text(" " + fit(s, width - 4)) | color(tone)); };
  if (n) {
    auto staged = staged_.find(current()->file);
    for (int i = start; i < std::min(start + page, n); i++) {
      const auto& candidate = candidates_[i];
      const auto& e = rows_[candidate.index];
      bool selected = staged != staged_.end() && staged->second.index == candidate.index;
      auto name = fitTail(abbreviateHome(e.path.string()), width - 8);
      auto line = item((selected ? "✓ " : "  ") + name, i == match_,
                       candidate.shortWindow ? palette::record : palette::green, width - 2);
      if (mode_ == Mode::Files) line = c.item(std::move(line), [this, i](Context& ctx) { choose(ctx, i); });
      info.push_back(std::move(line));
    }
    info.push_back(filler());
    const auto& match = candidates_[match_];
    const auto& e = rows_[match.index];
    label(secondsText(e.info.seconds) + "  " + rateText(e.info.rate) + "  " + std::to_string(e.info.channels) + "ch",
          palette::text);
    if (match.shortWindow)
      label("Shorter than a clip's source window", palette::record);
    else if (query_.empty()) {
      std::string hints = match.sameSize ? "Same size · " : "";
      hints += match.exactName ? "Same name" : "Case differs";
      if (match.commonParents) hints += " · " + std::to_string(match.commonParents) + " folders";
      label(hints, palette::lilac);
    } else
      label("Manual search", palette::lilac);
    if (c.height >= 21) {
      if (auto s = c.session.previewed(e.path))
        label(waveformText(*s, width - 4), palette::value);
      else
        label(c.session.previewError(e.path), palette::record);
    }
  } else {
    label(rows_.empty() ? "No indexed audio" : "No matching audio", palette::accent);
    label("/  Search another name", palette::text);
    label("Esc  Back to samples", palette::dim);
    label("i  Scan a folder there", palette::dim);
    info.push_back(filler());
  }
  return pane("Matches " + amount(n ? match_ + 1 : 0) + "/" + amount(n), vbox(std::move(info)), palette::green) | flex;
}

Element RepairPanel::render(Context& c) {
  if (mode_ == Mode::Review) return review(c);
  auto btn = [&](std::string s, Color tone, char action) {
    auto t = text(std::move(s)) | color(tone);
    return mode_ == Mode::Files ? c.button(std::move(t), key(action)) : t;
  };
  int width = std::clamp(c.width * 42 / 100, 23, 60);
  auto panel = hbox({references(c, width), replacements(c, c.width - width)}) | flex;
  const auto* file = current();
  const auto status = file ? std::string(file->status()) : "";
  const auto address = file ? destination(file->uses[use_]) : "";
  const auto staged = file ? staged_.find(file->file) : staged_.end();
  auto from = file ? file->file : "";
  auto to = staged != staged_.end() ? staged->second.to : "";
  if (!query_.empty() || mode_ == Mode::Query) to = "";
  auto prompt = to.empty() ? "/  " : "✓  ";
  auto value = to.empty() ? (mode_ == Mode::Query ? query_ + "▏"
                             : query_.empty()     ? "Search another name or #tag"
                                                  : query_)
                          : abbreviateHome(to);
  auto usage = file ? "[ ]  " + amount(use_ + 1) + "/" + amount(file->uses.size()) + "  " + address : "";
  auto note = message_.empty() ? "Same names can differ · Space to check audio" : message_;
  if (mode_ == Mode::Discard) note = "Discard staged replacements? Enter discards · Esc keeps";
  if (mode_ == Mode::Query)
    note = message_.empty() ? "Search the index · Enter accepts search · Esc cancels" : message_;
  auto summary = hbox({text(" " + amount(missing_) + " offline") | color(missing_ ? palette::record : palette::dim),
                       text("  " + amount(staged_.size()) + " staged") | color(palette::green), filler(),
                       btn("a Unique  ", palette::value, 'a'), btn("W Review ", palette::accent, 'W')});
  auto detail = hbox({text(" " + status + "  ") | color(file && file->needsRepair() ? palette::record : palette::dim),
                      text(fitTail(abbreviateHome(from), c.width - 15)) | color(palette::text)});
  auto actions = hbox({btn(" Tab All / Offline  ", palette::lilac, '\t'), btn("r Retry  ", palette::value, 'r'),
                       btn("x Remove  ", palette::value, 'x'), filler(), text("[] Uses ") | color(palette::dim)});
  return vbox({studioBar(c, "RELINK"), summary, panel, detail,
               text(" " + fit(usage, c.width - 3)) | color(palette::dim),
               text(" " + std::string(prompt) + fitTail(value, c.width - 5)) |
                   color(to.empty() ? palette::value : palette::green),
               actions,
               text(" " + fit(note, c.width - 2)) | color(mode_ == Mode::Discard ? palette::record : palette::accent)});
}
}  // namespace ion::ui
