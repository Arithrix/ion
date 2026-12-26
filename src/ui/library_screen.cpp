// Library (L): projects, the FM library and drum kits (mockups/Library).
// Recordings join in Phase 6.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <map>
#include <set>

#include "engine/drum/drum_engine.h"
#include "library/fm_library.h"
#include "project/paths.h"
#include "project/session.h"
#include "ui/fm_browse.h"
#include "ui/screens.h"

namespace ion::ui {
namespace {

using namespace ftxui;

std::string thousands(std::size_t n) {
  std::string s = std::to_string(n);
  for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<std::size_t>(i), ",");
  return s;
}

std::string when(int64_t t) {
  if (!t) return "";
  char buf[32];
  const std::time_t tt = static_cast<std::time_t>(t);
  std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", std::localtime(&tt));
  return buf;
}

class LibraryScreen final : public Screen {
 public:
  Element render(Context& ctx) override {
    Session& s = ctx.session;
    if (const auto now = std::chrono::steady_clock::now(); now - readAt_ > std::chrono::seconds(1) || openName_ != s.name()) {
      readAt_ = now;
      openName_ = s.name();
      readDisk(s);
    }
    sel_ = std::clamp(sel_, 0, std::max(0, rowCount(ctx) - 1));
    if (ctx.narrow()) return (pane_ == 0 ? sections(ctx) : middle(ctx)) | flex;
    const int detailWidth = std::max(34, ctx.width * 36 / 100);
    return hbox({sections(ctx) | size(WIDTH, EQUAL, 24), middle(ctx) | flex, detail(ctx) | size(WIDTH, EQUAL, detailWidth)});
  }

  bool onEvent(Context& ctx, const Event& e) override {
    Session& s = ctx.session;
    if (e == Event::Tab || e == Event::TabReverse) {
      pane_ = 1 - pane_;
      pending_ = Action::None;
      return true;
    }
    if (e == Event::Escape && pending_ != Action::None) {
      pending_ = Action::None;
      return true;
    }
    if (e == Event::Character('i')) {
      requestImport(ctx);
      return true;
    }
    if (pane_ == 0) {
      if (e == Event::ArrowUp) { section_ = (section_ + kSections - 1) % kSections; sel_ = 0; return true; }
      if (e == Event::ArrowDown) { section_ = (section_ + 1) % kSections; sel_ = 0; return true; }
      if (e == Event::Return || e == Event::ArrowRight) { pane_ = 1; return true; }
      return false;
    }
    const int rows = rowCount(ctx);
    if (e == Event::ArrowUp) { sel_ = std::max(0, sel_ - 1); pending_ = Action::None; return true; }
    if (e == Event::ArrowDown) { sel_ = std::min(rows - 1, sel_ + 1); pending_ = Action::None; return true; }
    if (e == Event::ArrowLeft) { pane_ = 0; return true; }

    if (section_ == kFm) {
      if (e == Event::Return) {
        ctx.fm->setView(sel_);
        ctx.fm->setFilter({});
        if (s.track(ctx.track).engine != EngineType::Fm) {
          ctx.flash = "track " + std::to_string(ctx.track + 1) + " isn't FM: pick an FM track to browse onto";
          return true;
        }
        ctx.request = Context::Request::ShowInstrument;
        return true;
      }
      return false;
    }
    if (section_ == kKits) {
      if (e == Event::Return && !kits_.empty()) {
        const std::string& name = kits_[static_cast<std::size_t>(sel_)];
        if (s.track(ctx.track).engine != EngineType::Drum) {
          ctx.flash = "track " + std::to_string(ctx.track + 1) + " isn't a drum track: pick one, or ⏎ an empty one on Tracks";
          return true;
        }
        std::string error;
        if (s.loadKit(ctx.track, s.paths().kitFile(name), error)) {
          ctx.flash = "kit " + name + " loaded onto track " + std::to_string(ctx.track + 1);
          ctx.request = Context::Request::ShowInstrument;
        } else {
          ctx.flash = "kit not loaded: " + error;
        }
        return true;
      }
      return false;
    }

    Action act = Action::None;
    if (e == Event::Return && !projects_.empty()) act = Action::Load;
    if (e == Event::Character('n')) act = Action::New;
    if (act == Action::None) return false;
    if (s.take() || s.review()) {
      ctx.flash = "Finish your take in R before changing projects";
      return true;
    }
    // Confirm leaving, then preserve any edits in the previous project.
    if (s.dirty() && pending_ != act) {
      pending_ = act;
      return true;
    }
    pending_ = Action::None;
    std::string notice;
    if (!s.autosaveIfNeeded(&notice)) {
      ctx.flash = "Still here · autosave failed · " + notice;
      return true;
    }
    if (act == Action::New) {
      s.newProject(s.freshName());
      ctx.flash = "new project: " + s.name();
      return true;
    }
    const std::string name = projects_[static_cast<std::size_t>(sel_)];
    std::string error;
    if (s.hasRecovery(name) ? s.recover(name, error) : s.load(name, error))
      ctx.flash = (s.dirty() ? "recovered unsaved changes in " : "loaded ") + name;
    else
      ctx.flash = "can't load: " + error;
    return true;
  }

  Hints hints(Context&) override {
    if (pane_ == 0) return {{"↑↓", "Section"}, {"⏎", "Open"}, {"b","Samples"}, {"Tab", "Pane"}, {"i", "Import FM"}, {"Esc", "Back"}};
    if (section_ == kFm) return {{"↑↓", "Move"}, {"⏎", "Browse"}, {"Tab", "Pane"}, {"i", "Import"}, {"Esc", "Back"}};
    if (section_ == kKits) return {{"↑↓", "Move"}, {"⏎", "Load onto track"}, {"Tab", "Pane"}, {"Esc", "Back"}};
    return {{"↑↓", "Move"}, {"⏎", "Load"}, {"n", "New"}, {"w", "Save"}, {"W", "Save as"}, {"i", "Import FM"}, {"Esc", "Back"}};
  }

 private:
  enum Section { kProjects = 0, kFm = 1, kKits = 2, kSections = 3 };
  enum class Action { None, Load, New };

  // The list is newest first, so a save anywhere reorders it. The selection
  // stays on its name, and Enter opens the project that was highlighted.
  void readDisk(Session& s) {
    auto swap = [&](std::vector<std::string>& list, std::vector<std::string> fresh, bool shown) {
      if (shown && sel_ >= 0 && sel_ < static_cast<int>(list.size()))
        if (const auto at = std::find(fresh.begin(), fresh.end(), list[static_cast<std::size_t>(sel_)]); at != fresh.end())
          sel_ = static_cast<int>(at - fresh.begin());
      list = std::move(fresh);
    };
    swap(projects_, s.listProjects(), section_ == kProjects);
    swap(kits_, s.listKits(), section_ == kKits);
    summaries_.clear();
    kitSummaries_.clear();
    recoverable_.clear();
    for (const auto& name : projects_)
      if (s.hasRecovery(name)) recoverable_.insert(name);
  }

  int rowCount(Context&) const {
    if (section_ == kKits) return static_cast<int>(kits_.size());
    return section_ == kProjects ? static_cast<int>(projects_.size()) : static_cast<int>(FmBrowse::views().size());
  }

  Element sections(Context& ctx) {
    const Session& s = ctx.session;
    const FmLibrary* lib = s.library();
    std::size_t favourites = 0;
    if (lib)
      for (const FmPatch& p : lib->patches()) favourites += p.favourite;
    auto row = [&](int index, const std::string& name, const std::string& count) {
      const bool on = section_ == index;
      Element r = hbox({text(" " + name) | flex, text(count + " ") | color(on ? palette::accent : palette::dim)});
      return ctx.item(on ? r | color(palette::accent) | bgcolor(palette::raised) : r, [this, index](Context&) {
        pane_ = 0;
        if (section_ != index) sel_ = 0;
        section_ = index;
      }, [this](Context&) { pane_ = 0; });
    };
    Elements rows = {row(kProjects, "Projects", std::to_string(projects_.size())),
                     row(kFm, "FM patches", lib ? thousands(lib->patches().size()) : "—")};
    rows.push_back(hbox({text("  ★ favourites") | flex, text(thousands(favourites) + " ")}) | color(palette::dim));
    rows.push_back(row(kKits, "Drum kits", std::to_string(kits_.size())));
    rows.push_back(text(""));
    // Kept elsewhere: presets are opened from the Plaits screen (o), recordings from the sample browser.
    // Both read the disk: every couple of seconds, not every frame.
    if (const auto now = std::chrono::steady_clock::now(); now - countedAt_ > std::chrono::seconds(2)) {
      countedAt_ = now;
      presetCount_ = s.listPlaitsPresets().size();
      recordingCount_ = s.recordings(999).size();
    }
    rows.push_back(hbox({text(" Plaits presets") | flex, text(std::to_string(presetCount_) + " ")}) | color(palette::dim));
    rows.push_back(hbox({text(" Recordings") | flex, text(std::to_string(recordingCount_) + " ")}) | color(palette::dim));
    rows.push_back(filler());
    return pane("Browse", vbox(rows), pane_ == 0);
  }

  // Mouse: a click on a row of the middle list selects it.
  std::function<void(Context&)> pick(int i) {
    return [this, i](Context&) {
      pane_ = 1;
      if (sel_ != i) pending_ = Action::None;
      sel_ = i;
    };
  }
  std::function<void(Context&)> toList() {
    return [this](Context&) { pane_ = 1; };
  }

  Element middle(Context& ctx) {
    Session& s = ctx.session;
    const bool focused = pane_ == 1;
    Elements rows;
    if (section_ == kFm) {
      const FmLibrary* lib = s.library();
      rows.push_back(hbox({text("   view") | flex, text("patches ")}) | color(palette::dim));
      const auto& views = FmBrowse::views();
      // Counting means filtering the whole library once per view: only when it changed.
      if (lib && lib->generation() != countsFor_) {
        countsFor_ = lib->generation();
        counts_.assign(views.size(), 0);
        for (std::size_t i = 0; i < views.size(); ++i)
          counts_[i] = lib->filter({}, views[i].category, views[i].kind == FmBrowse::View::Kind::Favourites,
                                   views[i].kind == FmBrowse::View::Kind::Recent)
                           .size();
      }
      for (int i = 0; i < static_cast<int>(views.size()); ++i) {
        const auto& v = views[static_cast<std::size_t>(i)];
        std::size_t n = i < static_cast<int>(counts_.size()) ? counts_[static_cast<std::size_t>(i)] : 0;
        if (v.kind == FmBrowse::View::Kind::Programs) n = s.programs().size();
        const bool on = i == sel_;
        Element r = hbox({text("   " + v.label) | flex, text(thousands(n) + " ") | color(on ? palette::bg : palette::dim)});
        rows.push_back(ctx.item(on ? r | color(palette::bg) | bgcolor(focused ? palette::accent : palette::raised) : r, pick(i), toList()));
      }
      rows.push_back(filler());
      rows.push_back(text(" categories come from patch names and are rough: tags (t) are better") | color(palette::faint));
      return pane("FM library", vbox(rows), focused);
    }

    if (section_ == kKits) {
      rows.push_back(hbox({text("   name") | flex, text("pads  ")}) | color(palette::dim));
      for (int i = 0; i < static_cast<int>(kits_.size()); ++i) {
        const std::string& name = kits_[static_cast<std::size_t>(i)];
        const bool on = i == sel_;
        int pads = 0;
        if (on || i < 40)
          for (const std::string& smp : kitFor(s, name).samples) pads += !smp.empty();
        const bool current = s.track(ctx.track).engine == EngineType::Drum && s.track(ctx.track).kit == name;
        Element row = hbox({text(current ? " ● " : "   ") | color(on ? palette::bg : palette::accent), text(name) | flex,
                            text(std::to_string(pads) + "     ") | color(on ? palette::bg : palette::dim)});
        rows.push_back(ctx.item(on ? row | color(palette::bg) | bgcolor(focused ? palette::accent : palette::raised) : row, pick(i), toList()));
      }
      if (kits_.empty()) rows.push_back(text("   no kits yet: k on a drum track saves one") | color(palette::faint));
      rows.push_back(filler());
      rows.push_back(text(" " + abbreviateHome(s.paths().kitsDir.string())) | color(palette::faint));
      return pane("Drum kits", vbox(rows), focused);
    }

    rows.push_back(hbox({text("   name") | flex, text("tracks  ")}) | color(palette::dim));
    for (int i = 0; i < static_cast<int>(projects_.size()); ++i) {
      const std::string& name = projects_[static_cast<std::size_t>(i)];
      const bool current = name == s.name();
      const bool on = i == sel_;
      int used = 0;
      if (on || i < 40) {
        const auto summary = summaryFor(s, name);
        for (const auto& t : summary.tracks) used += t.engine != EngineType::None;
      }
      Element row = hbox({text(current ? " ● " : "   ") | color(on ? palette::bg : palette::accent), text(name) | flex,
                          text(recoverable_.contains(name) ? "autosave " : "") | color(on ? palette::bg : palette::record),
                          text(std::to_string(used) + "       ") | color(on ? palette::bg : palette::dim)});
      rows.push_back(ctx.item(on ? row | color(palette::bg) | bgcolor(focused ? palette::accent : palette::raised) : row, pick(i), toList()));
    }
    if (projects_.empty()) rows.push_back(text("   no saved projects yet: w saves this one") | color(palette::faint));
    rows.push_back(filler());
    rows.push_back(text(" " + s.paths().projectsDir.string()) | color(palette::faint));
    return pane("Projects", vbox(rows), focused);
  }

  Element detail(Context& ctx) {
    Session& s = ctx.session;
    Elements info;
    if (section_ == kFm) {
      const FmLibrary* lib = s.library();
      if (!lib) {
        info.push_back(text("The FM library couldn't be opened.") | color(palette::record));
      } else if (const auto last = lib->lastImport()) {
        info.push_back(text("last FM import") | color(palette::dim));
        info.push_back(text(thousands(static_cast<std::size_t>(last->banks)) + " banks → " +
                            thousands(static_cast<std::size_t>(last->voices)) + " voices → " +
                            thousands(static_cast<std::size_t>(last->added)) + " new") |
                       color(palette::text));
        info.push_back(text(fit(last->folder, 60)) | color(palette::faint));
        info.push_back(text(when(last->time)) | color(palette::faint));
        if (last->corrupt) info.push_back(text(std::to_string(last->corrupt) + " corrupt banks skipped · see import log") | color(palette::record));
        info.push_back(text(""));
        info.push_back(text(thousands(lib->patches().size()) + " unique patches · duplicates hidden") | color(palette::value));
      } else {
        info.push_back(text("Nothing imported yet.") | color(palette::dim));
      }
      if (ctx.importTotal > 0)
        info.push_back(text("importing… " + std::to_string(ctx.importDone) + " of " + std::to_string(ctx.importTotal)) |
                       color(palette::accent));
      else if (!ctx.importMessage.empty())
        info.push_back(paragraph(ctx.importMessage) |
                       color(ctx.importMessage.rfind("imported", 0) == 0 ? palette::green : palette::record));
      info.push_back(text(""));
      info.push_back(paragraph("i imports a folder of .syx banks, sub-folders included. Importing again is safe: "
                               "duplicates are merged and only new voices are added.") |
                     color(palette::dim));
      info.push_back(text(""));
      info.push_back(text(fit("log: " + s.paths().importLog().string(), 60)) | color(palette::faint));
      return pane("Import", vbox(info), false);
    }

    if (section_ == kKits) {
      if (kits_.empty()) {
        info.push_back(paragraph("A kit is 16 pads: each sample (where it is on disk) and every pad setting. "
                                 "k on a drum track's Instrument screen saves one.") |
                       color(palette::dim));
        return pane("Kit", vbox(info), false);
      }
      const std::string& name = kits_[static_cast<std::size_t>(sel_)];
      const auto& kit = kitFor(s, name);
      info.push_back(text(name) | bold | color(palette::lilac));
      info.push_back(text(""));
      for (int p = 0; p < DrumEngine::kPads; ++p) {
        const std::string& smp = kit.samples[static_cast<std::size_t>(p)];
        std::error_code ec;
        const bool missing = !smp.empty() && !std::filesystem::exists(expandHome(smp), ec);
        char num[16];
        std::snprintf(num, sizeof num, " %2d  ", p + 1);
        info.push_back(hbox({text(num) | color(palette::dim),
                             text(smp.empty() ? "—" : std::filesystem::path(smp).stem().string() + (missing ? "  missing" : "")) |
                                 color(smp.empty() ? palette::faint : missing ? palette::record : palette::text)}));
      }
      info.push_back(text(""));
      info.push_back(paragraph("⏎ loads it onto the selected drum track (all 16 pads)") | color(palette::dim));
      return pane("Kit", vbox(info), false);
    }

    const std::string name = projects_.empty() ? s.name() : projects_[static_cast<std::size_t>(sel_)];
    info.push_back(text(name) | bold | color(palette::value));
    if (name == s.name())
      info.push_back(text(s.dirty() ? "● open · unsaved changes" : "● open · saved") | color(s.dirty() ? palette::accent : palette::dim));
    const auto summary = summaryFor(s, name);
    if (summary.ok) {
      if (!summary.savedAt.empty()) info.push_back(text("saved " + summary.savedAt.substr(0, 16)) | color(palette::faint));
      info.push_back(text(""));
      info.push_back(text("tracks") | color(palette::dim));
      const int tracks = static_cast<int>(summary.tracks.size()), room = std::max(4, ctx.height - 18);
      for (int t = 0; t < tracks; ++t) {
        if (tracks > room && t == room - 1) {
          info.push_back(text(" … " + std::to_string(tracks - t) + " more") | color(palette::dim));
          break;
        }
        const auto& tr = summary.tracks[static_cast<std::size_t>(t)];
        info.push_back(hbox({text(" " + std::to_string(t + 1) + "  "), text(tr.engine == EngineType::None ? "—   " : engineLabel(tr.engine)) |
                                                                             size(WIDTH, EQUAL, 6) | color(engineColor(tr.engine)),
                             text(tr.engine == EngineType::None ? "" : (tr.sound.empty() ? "INIT VOICE" : tr.sound)) | color(palette::text)}));
      }
      if (summary.programs) info.push_back(text("program list " + std::to_string(summary.programs)) | color(palette::dim));
    }
    info.push_back(text(""));
    info.push_back(paragraph("⏎ loads it · n starts a new one · w saves · W saves under a new name") | color(palette::dim));
    if (pending_ != Action::None)
      info.push_back(paragraph(std::string("unsaved changes: ") + (pending_ == Action::New ? "n" : "⏎") +
                               " again to autosave and switch, Esc to cancel") |
                     color(palette::record));
    return pane("Project", vbox(info), false);
  }

  // Reading every project file each frame would be wasteful; cached, and
  // dropped about once a second in render().
  const Session::ProjectSummary& summaryFor(Session& s, const std::string& name) {
    auto it = summaries_.find(name);
    if (it == summaries_.end()) it = summaries_.emplace(name, s.projectSummary(name)).first;
    return it->second;
  }

  const Session::KitSummary& kitFor(Session& s, const std::string& name) {
    auto it = kitSummaries_.find(name);
    if (it == kitSummaries_.end()) it = kitSummaries_.emplace(name, s.kitSummary(name)).first;
    return it->second;
  }

  std::vector<std::string> projects_, kits_;
  std::map<std::string, Session::ProjectSummary> summaries_;
  std::map<std::string, Session::KitSummary> kitSummaries_;
  std::set<std::string> recoverable_;
  std::string openName_;
  std::chrono::steady_clock::time_point readAt_{};
  std::vector<std::size_t> counts_;
  uint64_t countsFor_ = ~0ull;
  int section_ = kProjects;
  int pane_ = 1;
  int sel_ = 0;
  std::chrono::steady_clock::time_point countedAt_{};
  std::size_t presetCount_ = 0, recordingCount_ = 0;
  Action pending_ = Action::None;
};

}  // namespace

std::unique_ptr<Screen> makeLibraryScreen() { return std::make_unique<LibraryScreen>(); }

}  // namespace ion::ui
