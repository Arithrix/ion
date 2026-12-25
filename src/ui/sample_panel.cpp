#include "ui/sample_panel.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <stdexcept>

#include "ui/sample_view.h"
#include "library/multisample.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
namespace fs = std::filesystem;
auto key(char k) {
  return Event::Character(k);
}
auto count(std::size_t n) {
  return std::to_string(n);
}
int cycle(int n, int size) {
  return (n % size + size) % size;
}
void complete(std::string& text) {
  const auto slash = text.find_last_of('/');
  const auto offset = slash == std::string::npos ? 0 : slash + 1;
  const auto word = text.substr(offset);
  const auto dir = offset ? expandHome(text.substr(0, offset)) : fs::path(".");
  std::error_code ec;
  std::optional<std::string> prefix;
  for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator{}; it.increment(ec)) {
    auto name = it->path().filename().string();
    if (!name.starts_with(word) || name.starts_with('.') || name.find_first_of("\n\r\t\x1b") != std::string::npos)
      continue;
    std::error_code kindError;
    const auto kind = it->symlink_status(kindError);
    if (kindError || fs::is_symlink(kind)) continue;
    if (fs::is_directory(kind))
      name += "/";
    else if (!fs::is_regular_file(kind) || !isAudioFile(it->path()))
      continue;
    if (!prefix) {
      prefix = name;
      continue;
    }
    auto& current = *prefix;
    std::size_t i = 0;
    while (i < name.size() && i < current.size() && name[i] == current[i]) ++i;
    while (i && i < current.size() && (static_cast<unsigned char>(current[i]) & 0xc0) == 0x80) --i;
    if (i <= word.size()) return;
    current.resize(i);
  }
  if (prefix && prefix->size() > word.size()) text += prefix->substr(word.size());
}
}  // namespace

SamplePanel::~SamplePanel() {
  if (progress_) progress_->cancel = true;
}

void SamplePanel::open(Context& c, bool forClips, const std::string& repairFile) {
  repairFile_ = repairFile;
  openRepair_ = !repairFile.empty();
  repairing_ = false;
  c.session.cancelLearn();
  c.session.stopPreview();
  c.cursor.sync(c.session);
  pattern_ = c.cursor.patternIndex(c.session);
  row_ = c.cursor.row;
  absolute_ = c.cursor.global(c.session);
  if (generation_ != c.session.projectGeneration()) {
    filter_ = {};
    category_ = 0;
    index_ = 0;
    generation_ = c.session.projectGeneration();
  }
  mode_ = Mode::Browse;
  jump = Jump::None;
  automatic_ = c.session.config().samplePreview;
  marked_.clear();
  target(c, c.track, forClips);
  if (forClips && c.cursor.songClips) target_ = Target::SongClip;
  if (!busy()) read(c);
}
void SamplePanel::repair(Context& c) {
  openRepair_ = true;
  if (busy()) return;
  openRepair_ = false;
  pending_ = false;
  repair_.open(c, rows_, repairFile_);
  repairFile_.clear();
  repairing_ = true;
}
bool SamplePanel::close(Context& c) {
  pending_ = false;
  repairing_ = openRepair_ = false;
  repair_ = {};
  c.session.stopPreview();
  mode_ = Mode::Browse;
  marked_.clear();
  return false;
}

void SamplePanel::read(Context& c, std::vector<fs::path> roots, bool refresh) {
  if (busy()) {
    notice_ = "A scan is already running · X cancels";
    return;
  }
  progress_ = std::make_shared<ScanProgress>();
  scanning_ = !roots.empty();
  notice_.clear();
  try {
    task_ = std::async(std::launch::async, [paths = c.session.paths(), progress = progress_, roots = std::move(roots),
                                            refresh, by = filter_.order] {
      Loaded result;
      if (!roots.empty()) {
        auto& r = result.report;
        r = scanSamples(paths, roots, *progress, refresh);
        if (!r.cancelled) listenSamples(paths, roots, *progress);
        if (r.cancelled)
          result.notice = "Scan cancelled · previous index intact";
        else {
          result.notice = "Scan complete · " + std::to_string(r.added) + " new · " + std::to_string(r.updated) +
                          " refreshed · " + std::to_string(r.kept) + " unchanged";
          if (r.missing) result.notice += " · " + std::to_string(r.missing) + " missing";
          if (r.invalid) result.notice += " · " + std::to_string(r.invalid) + " invalid";
          if (r.copies) result.notice += " · " + std::to_string(r.copies) + " copies left out";
          if (r.skipped) result.notice += " · " + std::to_string(r.skipped) + " skipped";
          if (!progress->visited && !r.problems.empty()) result.notice = r.problems.front();
        }
      }
      result.rows = indexedSamples(paths);
      result.by = by;
      result.ordering = sampleOrdering(result.rows, by);
      return result;
    });
  } catch (const std::exception& error) {
    notice_ = error.what();
  }
}
void SamplePanel::settle(Context& c) {
  if (task_.valid()) task_.wait();
  tick(c, true);
  if (repairing_) repair_.tick(c, true);
  if (pending_) update(c, false);
}
void SamplePanel::tick(Context& c, bool visiblePanel) {
  using namespace std::chrono_literals;
  if (visiblePanel && repairing_) return repair_.tick(c);
  if (visiblePanel && openRepair_ && !busy()) return repair(c);
  if (visiblePanel && pending_ && std::chrono::steady_clock::now() - lastKey_ >= 30ms) update(c, false);
  if (!busy() || task_.wait_for(0s) != std::future_status::ready) return;
  try {
    auto data = task_.get();
    const auto previous = selected() ? selected()->path : fs::path{};
    rows_ = std::move(data.rows);
    ordering_ = std::move(data.ordering);
    sounds_ = soundWords(rows_);
    by_ = data.by;
    hits_.clear();
    notice_ = std::move(data.notice);
    if (visiblePanel) {
      update(c, false, false);
      const auto prior = std::find_if(hits_.begin(), hits_.end(), [&](int i) { return rows_[i].path == previous; });
      choose(c, prior == hits_.end() ? 0 : static_cast<int>(prior - hits_.begin()));
    }
  } catch (const std::exception& error) {
    notice_ = error.what();
  }
  if (!visiblePanel && !notice_.empty()) c.flash = notice_;
  if (visiblePanel && openRepair_) repair(c);
}

SampleEntry* SamplePanel::selected() {
  return hits_.empty() ? nullptr : &rows_[hits_[index_]];
}
void SamplePanel::update(Context& c, bool keep, bool load) {
  pending_ = false;
  const int last = keep && !hits_.empty() ? hits_[index_] : -1;
  problem_.clear();
  try {
    if (by_ != filter_.order || ordering_.size() != rows_.size()) {
      by_ = filter_.order;
      ordering_ = sampleOrdering(rows_, by_);
    }
    hits_ = findSamples(rows_, filter_, ordering_);
    if (!like_.empty()) {
      const auto target = std::find_if(rows_.begin(), rows_.end(), [&](const auto& row) { return row.path == like_; });
      if (target != rows_.end()) hits_ = alikeSamples(rows_, *target, std::move(hits_));
    }
  } catch (const std::exception& e) {
    hits_.clear();
    problem_ = e.what();
  }
  auto hit = std::find(hits_.begin(), hits_.end(), last);
  const int next = hit == hits_.end() ? 0 : static_cast<int>(hit - hits_.begin());
  if (load)
    choose(c, next);
  else
    index_ = next;
}
void SamplePanel::choose(Context& c, int choice, bool play) {
  index_ = std::clamp(choice, 0, std::max(0, static_cast<int>(hits_.size()) - 1));
  preview(c, play);
}
void SamplePanel::preview(Context& c, bool play) {
  auto* row = selected();
  c.session.stopPreview();
  if (!row || row->status() != "ready") return;
  if (!fileCurrent(*row)) {
    if (play) notice_ = "File changed · rescan before loading";
    return;
  }
  c.session.preview(row->path, play);
}
void SamplePanel::target(Context& c, int track, bool forceClip) {
  track_ = track;
  const auto& t = c.session.track(track);
  target_ = forceClip                                          ? Target::Clip
            : t.engine == EngineType::Drum                     ? Target::Drums
            : t.engine == EngineType::Sampler                  ? Target::Sampler
            : t.engine == EngineType::None && !marked_.empty() ? Target::Drums
                                                               : Target::Clip;
  pad_ = 0;
  if (target_ == Target::Drums) {
    auto it = std::find_if(t.pads.begin(), t.pads.end(), [](auto& p) { return p.sample.empty(); });
    if (it != t.pads.end()) pad_ = static_cast<int>(it - t.pads.begin());
  }
}

std::string SamplePanel::destination(const Context& c) const {
  auto prefix = "T" + std::to_string(track_ + 1) + " ";
  if (target_ == Target::SongClip) return prefix + "Song @ " + padded(absolute_, 3);
  if (target_ == Target::Clip) {
    const auto& song = c.session.song();
    const std::string id =
        pattern_ >= 0 && pattern_ < static_cast<int>(song.patterns.size()) ? song.patterns[pattern_].id : "?";
    return prefix + "Clip " + id + " @ " + padded(row_, 3);
  }
  if (target_ == Target::Sampler) return prefix + "Sampler";
  return prefix + "Pads " + padded(pad_ + 1) +
         (marked_.size() > 1 ? "–" + padded(pad_ + static_cast<int>(marked_.size())) : "");
}

void SamplePanel::mark(Context& c) {
  auto* entry = selected();
  if (!entry) return;
  auto it = std::find(marked_.begin(), marked_.end(), entry->path);
  if (it != marked_.end())
    marked_.erase(it);
  else {
    if (entry->status() != "ready") {
      notice_ = "Only ready files can be loaded";
      return;
    }
    if (marked_.size() >= DrumEngine::kPads) {
      notice_ = "16 pads marked · M clears";
      return;
    }
    marked_.push_back(entry->path);
    target_ = Target::Drums;
  }
  notice_ = count(marked_.size()) + " marked in pad order · M clears";
  choose(c, index_ + 1, automatic_);
}
void SamplePanel::star(Context& c) {
  if (!selected()) return;
  auto& row = *selected();
  labelSample(c.session.paths(), row.path, !row.starred);
  row.starred = !row.starred;
  notice_ = row.starred ? "Added to favorites" : "Removed from favorites";
  update(c);
}
bool SamplePanel::apply(Context& c, bool confirm) {
  if (busy()) {
    notice_ = "Wait for the current scan or use X to cancel";
    return true;
  }
  auto& s = c.session;
  if (generation_ != s.projectGeneration()) {
    c.flash = "Project changed · nothing loaded";
    return close(c);
  }
  std::vector<fs::path> files = marked_;
  if (files.empty() && selected()) files.push_back(selected()->path);
  if (files.empty()) {
    notice_ = "Choose a ready file";
    return true;
  }
  if (target_ != Target::Drums && !marked_.empty()) {
    notice_ = "d loads marked pads · M clears the list";
    return true;
  }
  std::vector<std::string> stored;
  for (const auto& path : files) {
    auto row = std::find_if(rows_.begin(), rows_.end(), [&](const auto& entry) { return entry.path == path; });
    if (row == rows_.end() || row->status() != "ready" || !fileCurrent(*row)) {
      notice_ = "File changed or unavailable · rescan " + path.filename().string();
      return true;
    }
    auto value = projectReference(s, path);
    if (value.size() > 4096) {
      notice_ = "Path is too long to store";
      return true;
    }
    stored.push_back(std::move(value));
  }
  if (target_ == Target::Clip || target_ == Target::SongClip) {
    const bool global = target_ == Target::SongClip;
    auto copy = s.song();
    auto& p = copy.patterns.at(pattern_);
    const int pos = global ? absolute_ : row_;
    const int length = (global ? copy.totalRows() : p.rows) - pos;
    Clip placed{stored.front(), track_, static_cast<double>(pos), static_cast<double>(length)};
    const auto about = std::find_if(rows_.begin(), rows_.end(), [&](const auto& r) { return r.path == files.front(); });
    if (about->loop && about->bpm)
      if (const auto loop = loopLength(about->info.seconds, about->bpm)) {
        placed.mode = ClipMode::Stretch;  // in time with the song
        placed.beats = loop->beats;
        placed.span = loop->seconds;
        if (global) placed.length = std::min(placed.length, loop->beats * copy.rowsPerBeat);
      }
    const bool timed = placed.mode == ClipMode::Stretch;
    (global ? copy.clips : p.clips).push_back(std::move(placed));
    if (!change(c, std::move(copy), global ? "Insert sample into song" : "Insert sample as clip")) return true;
    c.cursor.songClips = global;
    c.cursor.seek(s, absolute_);
    c.flash = "Placed " + files.front().filename().string() + (timed ? " · follows the tempo" : "") + " · Ctrl+Z undoes";
    jump = Jump::Clips;
  } else {
    const auto kind = target_ == Target::Sampler ? EngineType::Sampler : EngineType::Drum;
    const auto& t = s.track(track_);
    if (t.engine != EngineType::None && t.engine != kind) {
      notice_ = "Choose an empty or " + std::string(engineLabel(kind)) + " track · c places a clip";
      return true;
    }
    const int start = kind == EngineType::Sampler ? 0 : pad_;
    if (start + static_cast<int>(files.size()) > DrumEngine::kPads) {
      notice_ = "Not enough pads · [ moves the first pad";
      return true;
    }
    bool occupied = false;
    for (std::size_t i = 0; i < stored.size(); ++i)
      occupied |= !t.pads[start + i].sample.empty() && t.pads[start + i].sample != stored[i];
    if (occupied && !confirm) {
      mode_ = Mode::Replace;
      return true;
    }
    if (t.engine == EngineType::None) s.setEngine(track_, kind);
    c.pad[track_] = start;
    // One note of a sampled instrument brings the others.
    const auto notes = kind == EngineType::Sampler ? findMultisample(s.paths(), files.front()) : Multisample{};
    if (!notes.zones.empty()) {
      std::vector<PadState> zones;
      for (const auto& zone : notes.zones) zones.push_back({projectReference(s, zone.file), zone.root});
      s.setZones(track_, zones, notes.name);
      c.flash = "Loaded " + notes.name + ", " + std::to_string(zones.size()) + " notes · Ctrl+Z undoes";
    } else {
      for (std::size_t i = 0; i < stored.size(); ++i) s.setPadSample(track_, start + static_cast<int>(i), stored[i]);
      c.flash = "Loaded " + count(files.size()) + (files.size() == 1 ? " sample" : " samples") + " · Ctrl+Z undoes";
    }
    jump = Jump::Instrument;
  }
  c.track = track_;
  return close(c);
}

void SamplePanel::type(Context& c, const Event& e) {
  const bool query = mode_ == Mode::Query;
  if (pending_ && (e == Event::Return || e == Event::ArrowUp || e == Event::ArrowDown)) update(c, false);
  if (e == Event::Escape) {
    if (query) {
      filter_.query = edit_;
      update(c, false);
    }
    mode_ = Mode::Browse;
    return;
  }
  auto& entry = query ? filter_.query : edit_;
  if (e == Event::Return) {
    if (mode_ == Mode::Folder) {
      if (entry.empty()) return;
      const auto root = expandHome(entry);
      if (!fs::is_directory(root) && (!fs::is_regular_file(root) || !isAudioFile(root))) {
        notice_ = "Choose a folder or a WAV, FLAC or AIFF file";
        return;
      }
      folder_ = entry;
      read(c, {root});
    } else if (mode_ == Mode::Tags && selected()) {
      auto& row = *selected();
      const auto tags = normalizeSampleTags(entry);
      labelSample(c.session.paths(), row.path, std::nullopt, tags);
      row.tags = tags;
      describeSample(row);
      if (by_ == SampleOrder::Tempo) ordering_.clear();
      update(c);
      notice_ = "Sample tags saved";
    } else if (query && !problem_.empty())
      return;
    mode_ = Mode::Browse;
    return;
  }
  if (e == Event::Tab && mode_ == Mode::Folder) {
    complete(entry);
    return;
  }
  if (query && (e == Event::ArrowDown || e == Event::ArrowUp)) {
    choose(c, index_ + (e == Event::ArrowDown ? 1 : -1), automatic_);
    return;
  }
  const std::size_t limit = query ? 512u : mode_ == Mode::Folder ? 4096u : 256u;
  if (e == Event::CtrlU)
    entry.clear();
  else if (e == Event::Backspace)
    eraseGlyph(entry);
  else if (e.is_character() && entry.size() + e.character().size() <= limit)
    entry += e.character();
  else
    return;
  if (query) {
    if (rows_.size() <= 4096)
      update(c, false);
    else {
      pending_ = true;
      lastKey_ = std::chrono::steady_clock::now();
    }
  }
}

bool SamplePanel::handle(Context& c, const Event& e) {
  try {
    tick(c, true);
    if (e == Event::F8) {
      c.session.stopPreview();
      c.session.stop();
      return true;
    }
    if (repairing_) {
      switch (repair_.handle(c, e)) {
        case RepairPanel::Result::Applied:
          return close(c);
        case RepairPanel::Result::Browser:
          repairing_ = false;
          repair_ = {};
          update(c);
          break;
        case RepairPanel::Result::Stay:
          break;
      }
      return true;
    }
    if (mode_ == Mode::Help) {
      if (e == Event::Return || e == Event::Escape || e == key('?')) mode_ = Mode::Browse;
      return true;
    }
    if (mode_ == Mode::Replace) {
      mode_ = Mode::Browse;
      if (e == Event::Return) return apply(c, true);
      notice_ = "Kept existing pad assignments";
      return true;
    }
    if (mode_ != Mode::Browse) {
      type(c, e);
      return true;
    }
    if (e == Event::Escape || e == key('q') || e == Event::CtrlB) return close(c);
    if (e == key('J') && selected()) {
      referenceFile = selected()->path;
      jump = Jump::Reference;
      return close(c);
    }
    if (e == Event::F5 || e == Event::F7) {
      if (e == Event::F5)
        c.session.play();
      else
        playCursor(c, LoopMode::Pattern);
      return true;
    }
    if (e == key('?')) {
      mode_ = Mode::Help;
      return true;
    }
    if (e == key('l')) {
      repair(c);
      return true;
    }
    if (e == Event::Return) return apply(c, false);
    if (e == key('X')) {
      if (busy()) {
        progress_->cancel = true;
        notice_ = "Cancelling scan";
      }
      return true;
    }
    if (e == key('i') || e == key('r') || e == key('R') || e == key('u') || e == key('t') || e == key('*')) {
      if (busy()) {
        notice_ = "Scan running · Esc keeps it going · X cancels";
        return true;
      }
      if (e == key('*'))
        star(c);
      else if (e == key('t') && selected()) {
        edit_ = selected()->tags;
        mode_ = Mode::Tags;
        notice_.clear();
      } else if (e == key('i')) {
        mode_ = Mode::Folder;
        edit_ = folder_;
        notice_.clear();
      } else if (e == key('r')) {
        std::vector<fs::path> roots;
        for (const auto& dir : c.session.config().sampleRoots)
          if (!dir.empty()) roots.push_back(expandHome(dir));
        if (!c.session.name().empty()) {
          auto base = c.session.paths().projectDir(c.session.name());
          for (auto dir : {"samples", "recordings"})
            if (fs::is_directory(base / dir)) roots.push_back(base / dir);
        }
        if (roots.empty()) {
          notice_ = "No sample roots configured · i scans a folder";
          return true;
        }
        read(c, std::move(roots));
      } else if (e == key('R') && selected())
        read(c, {selected()->path.parent_path()}, true);
      else if (e == key('u'))
        read(c);
      return true;
    }
    if (e == key('/')) {
      mode_ = Mode::Query;
      edit_ = filter_.query;
      notice_.clear();
    } else if (e == key('y')) {
      if (!like_.empty()) {
        const auto back = std::exchange(like_, {});
        update(c, false, false);
        const auto it = std::find_if(hits_.begin(), hits_.end(), [&](int i) { return rows_[i].path == back; });
        choose(c, it == hits_.end() ? 0 : static_cast<int>(it - hits_.begin()));
        notice_.clear();
      } else if (selected()) {
        if (!selected()->sound) {
          notice_ = "Not listened to yet · R rescans its folder";
          return true;
        }
        like_ = selected()->path;
        filter_.category = selected()->category;
        const auto keys = sampleCategories();
        category_ = static_cast<int>(std::find(keys.begin(), keys.end(), filter_.category) - keys.begin()) + 1;
        update(c, false);
        notice_ = "Closest to " + like_.filename().string() + " first · y goes back";
      }
    } else if (e == key('x')) {
      filter_ = {};
      like_.clear();
      category_ = 0;
      update(c, false);
    } else if (e == key(' ')) {
      if (c.module.status().previewing.load(std::memory_order_relaxed))
        c.session.stopPreview();
      else
        preview(c, true);
    } else if (e == key('a')) {
      automatic_ = !automatic_;
      preview(c, automatic_);
    } else if (e == key('m'))
      mark(c);
    else if (e == key('M')) {
      marked_.clear();
      notice_ = "Cleared pad selection";
    } else if (e == key('f')) {
      filter_.starred = !filter_.starred;
      update(c);
    } else if (e == key('o')) {
      filter_.order = static_cast<SampleOrder>(
          cycle(static_cast<int>(filter_.order) + 1, static_cast<int>(SampleOrder::Folder) + 1));
      update(c);
    } else if (e == key('v')) {
      filter_.status = filter_.status == "any" ? "ready" : "any";
      update(c);
    } else if (e == Event::Tab || e == Event::TabReverse) {
      const auto keys = sampleCategories();
      category_ = cycle(category_ + (e == Event::Tab ? 1 : -1), static_cast<int>(keys.size()) + 1);
      filter_.category = category_ ? keys[category_ - 1] : "";
      update(c, false);
    } else if (e == Event::ArrowUp || e == Event::ArrowDown)
      choose(c, index_ + (e == Event::ArrowDown ? 1 : -1), automatic_);
    else if (e == Event::PageUp || e == Event::PageDown)
      choose(c, index_ + (e == Event::PageDown ? 1 : -1) * visible(c.height), automatic_);
    else if (e == Event::Home || e == Event::End)
      choose(c, e == Event::Home ? 0 : static_cast<int>(hits_.size()) - 1, automatic_);
    else if (e == key('s'))
      target_ = Target::Sampler;
    else if (e == key('c') || e == key('C'))
      target_ = e == key('C') ? Target::SongClip : Target::Clip;
    else if (e == key('d'))
      target_ = Target::Drums;
    else if (e == key('[') || e == key(']') || e == Event::ArrowLeft || e == Event::ArrowRight) {
      target_ = Target::Drums;
      pad_ = cycle(pad_ + ((e == key(']') || e == Event::ArrowRight) ? 1 : -1), DrumEngine::kPads);
    } else if (trackKey(c, e))
      target(c, trackKey(c, e).value_or(-1));
  } catch (const std::exception& error) {
    notice_ = error.what();
  }
  return true;
}

int SamplePanel::visible(int height) const {
  return std::max(1, height - 12);
}

Hints SamplePanel::hints() const {
  if (repairing_) return repair_.hints();
  if (mode_ == Mode::Help) return {{"Esc", "Back"}, {"?", "Close"}};
  if (mode_ == Mode::Replace) return {{"⏎", "Replace assignments"}, {"Esc", "Cancel"}};
  if (mode_ == Mode::Folder) return {{"Tab", "Complete path"}, {"⏎", "Scan"}, {"^U", "Clear"}, {"Esc", "Cancel"}};
  if (mode_ == Mode::Tags) return {{"⏎", "Store tags"}, {"^U", "Clear"}, {"Esc", "Cancel"}};
  if (mode_ == Mode::Query) return {{"⏎", "Keep search"}, {"↑↓", "Preview"}, {"^U", "Clear"}, {"Esc", "Cancel"}};
  return {{"/", "Find"},          {"Spc", "Hear"}, {"⏎", "Load"},      {"i", "Scan"},    {"l", "Relink"},
          {"J", "Reference"},     {"m", "Mark"},   {"?", "Help"},      {"Esc", "Close"}, {"*", "Star"},
          {"t", "Tags"},          {"y", "Sounds like it"},          {"Tab", "Type"}, {"f", "Favorites"}, {"1–8", "Track"}, {"v", "Offline"},
          {"R", "Rescan folder"}, {"u", "Reload"}, {"x", "Reset"}};
}

Element SamplePanel::files(Context& c, int width) {
  const auto n = static_cast<int>(hits_.size());
  const int page = visible(c.height);
  const int start = std::clamp(index_ - page / 2, 0, std::max(0, n - page));
  const int nameWidth = width - 19 - (width >= 52 ? 11 : 0);
  Elements list;
  auto fields = [&](std::string flag, std::string name, std::string cat, std::string length, bool selectedRow,
                    bool heading, bool fav) {
    const auto fg = heading ? palette::dim : selectedRow ? palette::bg : palette::text;
    const auto muted = selectedRow ? palette::bg : palette::dim;
    Elements cells = {text(flag) | size(WIDTH, EQUAL, 6) |
                          color(selectedRow ? fg
                                : fav       ? palette::accent
                                            : palette::green),
                      text(fit(name, nameWidth)) | color(fg) | size(WIDTH, EQUAL, nameWidth)};
    if (width >= 52) cells.push_back(text(fit(cat, 10)) | size(WIDTH, EQUAL, 11) | color(muted));
    cells.push_back(filler());
    cells.push_back(text(fit(length, 9) + " ") | color(heading ? palette::dim : selectedRow ? fg : palette::value));
    auto line = hbox(std::move(cells));
    return selectedRow ? line | bgcolor(palette::value) | bold : line;
  };
  list.push_back(fields("", "File", "Type", "Length", false, true, false));
  if (rows_.empty()) {
    list.push_back(filler());
    list.push_back(text(busy() ? "  Reading index…" : "  No indexed audio yet") | color(palette::text));
    list.push_back(c.button(text("  i  Scan a folder") | color(palette::value), key('i')));
    list.push_back(c.button(text("  r  Use sample roots") | color(palette::value), key('r')));
  } else if (!n) {
    list.push_back(filler());
    list.push_back(text("  No matches") | color(palette::dim));
    list.push_back(c.button(text("  x  Clear filters") | color(palette::accent), key('x')));
  }
  for (int i = start; i < std::min(n, start + page); ++i) {
    const auto& row = rows_[hits_[i]];
    const auto it = std::find(marked_.begin(), marked_.end(), row.path);
    std::string flag = (i == index_ ? "›" : " ") + std::string(row.starred ? "★ " : "  ") +
                       (it == marked_.end() ? "  " : padded(static_cast<int>(it - marked_.begin()) + 1));
    auto time = row.status() == "ready" ? secondsText(row.info.seconds) : std::string(row.status());
    auto line = fields(flag, row.name, row.category, time, index_ == i, false, row.starred);
    if (mode_ == Mode::Browse) line = c.item(line, [this, i](Context& ctx) { choose(ctx, i, automatic_); });
    list.push_back(std::move(line));
  }
  list.push_back(filler());
  return pane("Files " + std::to_string(n ? index_ + 1 : 0) + "/" + std::to_string(n), vbox(std::move(list)),
              palette::value) |
         size(WIDTH, EQUAL, width);
}

Element SamplePanel::inspector(Context& c, int width) {
  auto* row = selected();
  const auto w = std::max(5, width - 4);
  Elements info;
  auto line = [&](const std::string& str, Color tone) { info.push_back(text(" " + fit(str, w)) | color(tone)); };
  if (row) {
    const auto& s = row->info;
    info.push_back(text(" " + fit(row->name, w)) | color(palette::text) | bold);
    const std::string channels = s.channels == 1   ? "Mono"
                                 : s.channels == 2 ? "Stereo"
                                                   : std::to_string(s.channels) + " ch";
    if (row->status() == "ready")
      line(channels + " · " + rateText(s.rate) + " · " + secondsText(s.seconds), palette::dim);
    else
      line(std::string(row->status()) + " · R rescans folder", palette::record);
    if (auto sample = c.session.previewed(row->path)) {
      info.push_back(text(" " + waveformText(*sample, w)) | color(palette::value));
      if (c.height >= 26) line("Peak " + dbText(sample->peak) + " dBFS", palette::dim);
    } else {
      auto err = c.session.previewError(row->path);
      line(err.empty() ? "" : err, palette::record);
    }
    info.push_back(separator());
    line("Type   " + row->category + (row->loop ? " loop" : ""), palette::green);
    line("Hint   " + (row->bpm ? std::to_string(row->bpm) + " bpm" : "—") + "   " + (row->key.empty() ? "—" : row->key),
         palette::lilac);
    if (row->sound) {
      std::string how;
      const auto names = sampleSoundWords();
      const auto bits = sounds_.size() == rows_.size() ? sounds_[hits_[index_]] : 0;
      for (std::size_t i = 0; i < names.size(); ++i)
        if (bits >> i & 1) how += (how.empty() ? "" : " ") + std::string(names[i]);
      if (row->sound->note >= 0 && !row->loop) {
        const int n = static_cast<int>(std::lround(row->sound->note));
        how = noteName(n) + (how.empty() ? "" : "  ") + how;
      }
      if (!how.empty()) line("Sound  " + how, palette::value);
    }
    if (!row->about.genres.empty()) {
      auto genres = row->about.genres;
      std::replace(genres.begin(), genres.end(), ';', ' ');
      line("Genre  " + genres, palette::dim);
    }
    line(row->tags.empty() ? "t  Add tags" : "Tags   " + row->tags, palette::text);
    if (c.height >= 25)
      line(row->starred ? "★ Favorite   * remove" : "*  Add to favorites",
           row->starred ? palette::accent : palette::dim);
    if (c.height >= 28 && !marked_.empty()) {
      info.push_back(separator());
      line("Marked · " + count(marked_.size()) + " / 16", palette::accent);
      const int n = static_cast<int>(marked_.size()), start = std::max(0, n - (c.height - 27));
      for (int i = start; i < n; ++i) line(padded(i + 1) + " " + marked_[i].filename().string(), palette::text);
    }
  } else {
    line("Search names and tags", palette::text);
    line("mono    stereo    #tag", palette::dim);
    line("bpm:90..120   key:Ab", palette::lilac);
    line("len:..2   -exclude", palette::lilac);
    line("is:dark   fits:Am  loop", palette::lilac);
    info.push_back(separator());
    line("c  Pattern   C  Song", palette::value);
    line("s  Sampler", palette::value);
    line("d  Drum pads", palette::value);
  }
  info.push_back(filler());
  info.push_back(c.button(text(automatic_ ? " a  Auto preview · on" : " a  Auto preview · off") |
                              color(automatic_ ? palette::value : palette::dim),
                          key('a')));
  const auto hearing = c.module.status().previewing.load(std::memory_order_relaxed);
  return pane(hearing ? "▶ Preview" : "Preview", vbox(std::move(info)), hearing ? palette::green : palette::border) |
         flex;
}

Element SamplePanel::help(Context& c) {
  Elements lines;
  auto line = [&](std::string keys, std::string action) {
    lines.push_back(hbox({text(" " + keys) | bold | color(palette::value) | size(WIDTH, EQUAL, 13),
                          text(fit(action, c.width - 17)) | color(palette::text)}));
  };
  line("i   r", "Scan a folder or the configured roots + project");
  line("l", "Relink project files · audition, stage, review");
  line("R   u   X", "Rescan current folder, reload index, cancel scan");
  line("/   x", "Find, clear filters. Combine words and -exclude");
  line("Search", "#tag  mono  stereo  ext:wav  rate:48000");
  line("Ranges", "len:..2  bpm:90..120  key:F#m  cat:snare");
  line("Sound", "is:dark  is:punchy  loop  one-shot  fits:Am  note:F");
  line("y", "List what sounds most like this file");
  line("Tab  ⇧Tab", "Next or previous category. o changes order");
  line("*   f   v", "Star, favorites, include unavailable files");
  line("t", "Set tags. bpm:120 key:Db cat:keys override hints");
  line("J", "Use one file for a level-matched comparison in Master");
  line("Spc   a", "Listen or stop. Toggle preview on movement");
  line("1–8  c C", "Choose track. c pattern clip · C song clip");
  line("s   d", "Use sampler or drum pads on an empty track");
  line("", "One note of a sampled instrument loads them all");
  line("m   M", "Mark in pad order or clear all marks");
  line("[   ]", "Choose first pad. Enter loads the selection");
  line("F5 F7 F8", "Play song, loop pattern, stop");
  line("Esc", "Close. Background scans continue");
  lines.push_back(filler());
  return pane("Sample index · ? returns", vbox(std::move(lines)), palette::accent) | flex;
}

Element SamplePanel::render(Context& c) {
  if (repairing_) return repair_.render(c);
  if (mode_ == Mode::Help) return help(c);
  const bool normal = mode_ == Mode::Browse;
  const bool typing = mode_ == Mode::Query || mode_ == Mode::Tags || mode_ == Mode::Folder;
  auto btn = [&](std::string s, Color col, char k) {
    auto view = text(std::move(s)) | color(col);
    return normal ? c.button(std::move(view), key(k)) : view;
  };
  std::string label = mode_ == Mode::Tags ? "Tags" : mode_ == Mode::Folder ? "Scan path" : "Find";
  std::string query = mode_ == Mode::Tags || mode_ == Mode::Folder ? edit_ : filter_.query;
  const auto line = typing ? query + "▏" : query.empty() ? "words  #tag  len:..2" : query;
  auto search = hbox({btn(" / " + label + "  ", typing ? palette::accent : palette::value, '/'),
                      text(fitTail(line, c.width - (typing ? 14 : 36))) | color(typing          ? palette::accent
                                                                                : query.empty() ? palette::dim
                                                                                                : palette::text),
                      filler()});
  if (!typing)
    search = hbox({std::move(search) | flex,
                   btn(filter_.starred ? " ★ only " : " ☆ all ", filter_.starred ? palette::accent : palette::dim, 'f'),
                   btn(" o " + std::string(sampleSortName(filter_.order)) + " ", palette::value, 'o')});
  const int width = std::max(29, c.width - std::clamp(c.width * 40 / 100, 27, 54));
  auto panes = hbox({files(c, width), inspector(c, c.width - width)}) | flex;
  auto path =
      text(" " + fitTail(selected() ? abbreviateHome(selected()->path.string()) : "No selection", c.width - 2)) |
      color(palette::dim);
  auto load = hbox({text(" 1–8 ") | color(palette::dim), text(destination(c)) | color(palette::green) | bold,
                    text(marked_.empty() ? "" : "  " + count(marked_.size()) + " marked") | color(palette::accent),
                    filler(), btn(" c Clip ", target_ == Target::Clip ? palette::green : palette::dim, 'c'),
                    btn(" C Song ", target_ == Target::SongClip ? palette::green : palette::dim, 'C'),
                    btn(" s Samp ", target_ == Target::Sampler ? palette::green : palette::dim, 's'),
                    btn(" d Pads ", target_ == Target::Drums ? palette::green : palette::dim, 'd')});
  auto scope = hbox(
      {c.button(text(" Tab " + (filter_.category.empty() ? "All types" : filter_.category)) | color(palette::lilac),
                Event::Tab),
       btn(filter_.status == "any" ? "  v All files" : "  v Ready", palette::dim, 'v'), filler(),
       btn(" * Star ", palette::accent, '*'), btn("t Tags ", palette::value, 't'), btn("r Roots ", palette::value, 'r'),
       btn("l Relink ", palette::lilac, 'l'), btn("u Reload ", palette::dim, 'u')});
  std::string note = notice_;
  if (note.empty())
    note = c.width >= 74 ? "Space Hear   a Auto   F5 Play   F8 Stop    m Mark   M Clear   [ ] First pad"
                         : "Spc Hear   a Auto    m Mark   M Clear   [ ] First pad";
  if (!problem_.empty()) note = problem_;
  if (mode_ == Mode::Folder && notice_.empty()) note = "Tab completes a path · scan a folder or one audio file";
  if (mode_ == Mode::Tags && notice_.empty()) note = "Use spaces · override hints with cat:kick  bpm:120  key:Eb";
  if (busy()) {
    note = !scanning_          ? "Loading sample index…"
           : progress_->cancel ? "Cancelling scan…"
           : progress_->toHear ? "Listening · " + std::to_string(progress_->heard.load()) + " of " +
                                     std::to_string(progress_->toHear.load()) + " · X cancels"
                               : "Scanning · " + std::to_string(progress_->visited.load()) + " files · " +
                                     std::to_string(progress_->examined.load()) + " examined · X cancels";
  }
  if (mode_ == Mode::Replace) note = "Replace " + destination(c) + "?  Enter confirms · Esc keeps current";
  auto msg = text(" " + fit(note, c.width - 2)) | color(mode_ == Mode::Replace || !problem_.empty() ? palette::record
                                                        : busy() || !notice_.empty()                ? palette::accent
                                                                                                    : palette::dim);
  return vbox({studioBar(c, "SAMPLES"), search, panes, path, scope, load, msg});
}
}  // namespace ion::ui
