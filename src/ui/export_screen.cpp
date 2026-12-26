#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <future>
#include <nlohmann/json.hpp>

#include "ui/profile_panel.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
using json = nlohmann::json;
namespace fs = std::filesystem;

// A separate renderer process isolates the live audio callback, including
// third-party synth libraries with process-wide state. No shell interpolation.
json runRenderer(std::vector<std::string> args) {
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  int pipefd[2];
  if (::pipe2(pipefd, O_CLOEXEC) != 0) return {{"error", std::strerror(errno)}};
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_adddup2(&files, pipefd[1], STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&files, pipefd[1], STDERR_FILENO);
  pid_t pid = 0;
  const int result = ::posix_spawn(&pid, argv[0], &files, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&files);
  ::close(pipefd[1]);
  if (result) {
    ::close(pipefd[0]);
    return {{"error", std::strerror(result)}};
  }
  std::string output;
  char buf[2048];
  while (true) {
    const auto n = ::read(pipefd[0], buf, sizeof buf);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    output.append(buf, static_cast<std::size_t>(n));
  }
  ::close(pipefd[0]);
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  auto parsed = json::parse(output, nullptr, false);
  if (!parsed.is_object()) return {{"error", "Renderer stopped without a report"}};
  return parsed;
}

class Export final : public Screen {
  int row_ = 0, bits_ = 24, range_ = 0;
  double tail_ = 2, target_ = -14, cap_ = -1;
  int stems_ = 0;
  int normalize_ = 0;
  uint64_t generation_ = 0;
  std::string path_;
  std::future<json> job_;
  json last_;
  std::chrono::steady_clock::time_point start_;
  bool detail_ = false, frequencies_ = false, showLR_ = false, dynamics_ = false;
  ProfilePanel profile_;
  bool history_ = false;
  int action_ = 0;
  int scope_ = kMasterScope, band_ = 0;
  json pinned_;
  uint64_t jobGeneration_ = 0;
  int selected_ = 0;
  std::shared_ptr<const Song> measured_;
  bool available() const { return last_.contains("levels") && !job_.valid(); }
  bool hasActions() const { return available() && last_.contains("dynamics") && !last_.at("dynamics").empty(); }
  int actionScope() const {
    const auto id = last_.at("dynamics").at(action_).at("scope").get<std::string>();
    for (int i = 0; i < kScopeCount; ++i)
      if (scopeKey(i) == id) return i;
    return kMasterScope;
  }
  const json& spot(int choice) const {
    if (choice < 3) return last_.at(choice == 0 ? "true_peak_at" : choice == 1 ? "sample_peak_at" : "max_reduction_at");
    return last_.at("levels").at(choice - 3).at("peak_at");
  }
  void jump(Context& c) {
    const auto& where = dynamics_ ? last_.at("dynamics").at(action_).at("strongest_at") : spot(selected_);
    if (where.is_null()) {
      c.flash = dynamics_ ? "No gain change in this band" : "No peak in this signal";
      return;
    }
    if (measured_ != c.session.songVersion()) {
      c.flash = "Song changed since measurement · Tab then a to analyze again";
      return;
    }
    int row = where["tail"].get<bool>() ? last_.at("end").get<int>() - 1 : static_cast<int>(where["row"].get<double>());
    const auto& song = c.session.song();
    int at = row;
    for (int i = 0; i < static_cast<int>(song.order.size()); ++i) {
      const auto& entry = song.order[i];
      int length = song.patterns[song.index(entry.pattern)].rows;
      if (at >= length * entry.repeat) {
        at -= length * entry.repeat;
        continue;
      }
      c.cursor.sync(c.session);
      c.cursor.order = i;
      c.cursor.repeat = at / length;
      c.cursor.row = at % length;
      c.cursor.follow = false;
      if (dynamics_) {
        const int scope = actionScope();
        if (scope < kMaxTracks) c.track = scope;
      } else if (selected_ >= 3 && selected_ - 3 < c.session.trackCount())
        c.track = selected_ - 3;
      c.request = Context::Request::ShowTracker;
      c.flash = (where["tail"].get<bool>() ? "Tail after row "
                 : dynamics_               ? "Dynamics · row "
                                           : "Measured peak · row ") +
                std::to_string(row) + " · " + decimal(where["seconds"].get<double>(), 4) + " s in mix";
      detail_ = false;
      dynamics_ = false;
      return;
    }
    c.flash = "Analyze again to refresh this location";
  }
  Element levels(Context& c) {
    auto number = [](const json& value, int digits = 1) {
      return value.is_null() ? std::string("—") : decimal(value.get<double>(), digits);
    };
    const auto& strips = last_.at("levels");
    auto field = [](std::string value, int width, Color ink) {
      return hbox({filler(), text(fit(value, width - 1) + " ")}) | size(WIDTH, EQUAL, width) | color(ink);
    };
    const int labelWidth = std::max(13, c.width - 58);
    Elements body;
    body.push_back(hbox({text(" Source") | size(WIDTH, EQUAL, labelWidth), field("Peak", 10, palette::dim),
                         field("RMS", 9, palette::dim), field("Corr", 8, palette::dim),
                         field("Time s", 13, palette::dim), field("Song row", 14, palette::dim)}) |
                   color(palette::dim));
    const int n = 3 + static_cast<int>(strips.size());
    const int visible = std::clamp(c.height - 9, 3, n);
    const int first = std::clamp(selected_ - visible / 2, 0, n - visible);
    for (int i = first; i < std::min(n, first + visible); ++i) {
      const auto& pos = spot(i);
      std::string name, peak, rms = "—", corr = "—";
      bool hot = false;
      if (i < 3) {
        name = i == 0 ? "Master · dBTP" : i == 1 ? "Master · dBFS" : "Limiter · GR";
        const auto& value = last_.at(i == 0 ? "estimated_dbtp" : i == 1 ? "sample_peak_dbfs" : "max_reduction_db");
        peak = number(value);
        hot = !value.is_null() && i != 2 && value.get<double>() >= 0;
      } else {
        const auto& item = strips[i - 3];
        auto key = item.at("scope").get<std::string>();
        name = i < 3 + c.session.trackCount()        ? "T" + std::to_string(i - 2) + "  " + item.at("name").get<std::string>()
               : key.starts_with("group") ? "G" + key.substr(5) + "  " + item.at("name").get<std::string>()
                                          : key + " return";
        peak = number(item.at("sample_peak_dbfs"));
        rms = number(item.at("rms_dbfs"));
        corr = number(item.at("correlation"), 2);
        hot = !pos.is_null() && item.at("sample_peak_dbfs").get<double>() >= 0;
      }
      const auto at = pos.is_null() ? std::string("—") : number(pos["seconds"], 4);
      const auto row = pos.is_null() ? std::string("—") : pos["tail"].get<bool>() ? "tail" : number(pos["row"], 4);
      const auto active = selected_ == i;
      auto ink = active ? palette::bg : i < 3 ? palette::lilac : palette::text;
      auto line = hbox({text(std::string(active ? " › " : "   ") + fit(name, labelWidth - 3)) |
                            size(WIDTH, EQUAL, labelWidth) | color(ink),
                        field(peak, 10,
                              active ? ink
                              : hot  ? palette::record
                                     : palette::value),
                        field(rms, 9, ink), field(corr, 8, ink), field(at, 13, ink),
                        field(row, 14, active ? ink : palette::green)});
      if (active) line = line | bold | bgcolor(palette::accent);
      body.push_back(c.item(std::move(line), [this, i](Context&) { selected_ = i; }));
    }
    body.push_back(filler());
    const bool changed = outdated(c);
    auto summary = " I " + number(last_["integrated_lufs"]) + " LUFS    LRA " + number(last_["lra_lu"]) +
                   " LU    PLR " + number(last_["plr_db"]) + " dB    Gain " + number(last_["gain_db"]) + " dB";
    return vbox({studioBar(c, "LEVELS"), text(fit(summary, c.width - 1)) | color(palette::value),
                 pane("Master and pre-master strips · peak locations", vbox(body), true) | flex,
                 text(fit(changed ? " Measured an earlier version · Tab then a to refresh"
                                  : " Enter jumps to the tracker · strip levels in dBFS · times from range start",
                          c.width - 1)) |
                     color(changed ? palette::accent : palette::dim)});
  }
  bool outdated(Context& c) const {
    return measured_ != c.session.songVersion() || c.session.dirty() ||
           (last_.contains("revision") && last_["revision"] != c.session.revision());
  }
  Element dynamics(Context& c) {
    const auto& rows = last_.at("dynamics");
    const bool small = c.width < 78;
    const bool wide = c.width >= 100;
    auto field = [](const std::string& label, int width, Color ink) {
      return hbox({filler(), text(fit(label, width - 1) + " ")}) | color(ink) | size(WIDTH, EQUAL, width);
    };
    auto labelWidth = std::max(12, c.width - (small ? 34 : wide ? 66 : 49));
    auto number = [](const json& v, int digits = 1) { return v.is_number() ? decimal(v.get<double>(), digits) : "—"; };
    const int total = static_cast<int>(rows.size());
    const int visible = std::min(total, std::max(1, c.height - 13));
    const int first = std::clamp(action_ - visible / 2, 0, total - visible);
    Elements headings = {text("  Processor") | size(WIDTH, EQUAL, labelWidth) | color(palette::dim)};
    if (wide) headings.push_back(field("Key", 8, palette::dim));
    headings.push_back(field("Cut", 7, palette::dim));
    headings.push_back(field("Lift", 7, palette::dim));
    if (!small) headings.push_back(field("Mean", 8, palette::dim));
    headings.push_back(field("Active", 9, palette::dim));
    headings.push_back(field("Row", 8, palette::dim));
    if (wide) headings.push_back(field("Seconds", 12, palette::dim));
    Elements body = {hbox(headings), separator()};
    for (int i = first; i < first + visible; ++i) {
      const auto& data = rows[i];
      const auto& spot = data["strongest_at"];
      auto label = data["scope"].get<std::string>() + " ";
      if (data["slot"].is_number()) label += "#" + number(data["slot"], 0) + " ";
      if (data["band"].is_string())
        label += "3-BAND " + data["band"].get<std::string>();
      else if (data["type"] == "duck")
        label += "Duck";
      else
        label += effectLabel(effectFromKey(data["type"].get<std::string>().c_str()));
      Elements parts = {text(std::string(i == action_ ? "› " : "  ") + fit(label, labelWidth - 2)) |
                        size(WIDTH, EQUAL, labelWidth) | color(i == action_ ? palette::accent : palette::text)};
      if (wide) parts.push_back(field(number(data["key_peak_dbfs"]), 8, palette::dim));
      parts.push_back(field(number(data["cut_db"]), 7, palette::accent));
      parts.push_back(field(number(data["lift_db"]), 7, palette::green));
      if (!small) parts.push_back(field(number(data["mean_db"]), 8, palette::text));
      parts.push_back(field(decimal(100. * data["active_fraction"].get<double>(), 1) + "%", 9, palette::value));
      parts.push_back(field(spot.is_null()             ? "—"
                            : spot["tail"].get<bool>() ? "Tail"
                                                       : std::to_string(static_cast<int>(spot["row"].get<double>())),
                            8, palette::lilac));
      if (wide) parts.push_back(field(spot.is_null() ? "—" : number(spot["seconds"], 3), 12, palette::dim));
      auto line = hbox(parts);
      if (i == action_) line = line | bgcolor(palette::raised) | bold;
      body.push_back(c.item(line, [this, i](Context&) { action_ = i; }));
    }
    const auto& row = rows[action_];
    auto tag = " " + std::to_string(action_ + 1) + "/" + std::to_string(total) + "   Key " +
               number(row["key_peak_dbfs"]) + " dBFS   Mean " + number(row["mean_db"], 2) + " dB";
    const bool older = outdated(c);
    body.push_back(filler());
    body.push_back(separator());
    body.push_back(text(fit(tag, c.width - 4)) | color(palette::value));
    body.push_back(text(fit(" Gain requested before makeup and mix · active at 0.1 dB", c.width - 4)) |
                   color(palette::dim));
    std::string caption =
        older ? " Earlier revision · d then a to refresh"
              : " Enter jumps to the strongest change · " + std::string(row["slot"].is_null() ? "B bus" : "F insert");
    return vbox({studioBar(c, "DYNAMICS"), pane("Gain change · dB", vbox(body), true) | flex,
                 text(fit(caption, c.width - 1)) | color(older ? palette::accent : palette::dim)});
  }
  Element frequencies(Context& c) {
    const auto& report = last_.at("spectrum");
    const auto& bands = report.at("bands");
    const auto& total = report.at("total");
    const bool comparing = pinned_.is_object();
    const bool compact = c.width < 78;
    const int labelWidth = compact ? 11 : 13;
    const int width = std::clamp(c.width - labelWidth - (compact ? 37 : 53) - (comparing ? 8 : 0), 4, 110);
    auto field = [](const std::string& value, int n, Color ink) {
      return hbox({filler(), text(fit(value, n - 1) + " ")}) | size(WIDTH, EQUAL, n) | color(ink);
    };
    auto db = [](const json& value) { return value.is_null() ? std::string("—") : decimal(value.get<double>(), 1); };
    auto hz = [](double value) { return value >= 1000 ? decimal(value / 1000, 0) + "k" : decimal(value, 0); };
    auto summary = " " + report["scope"].get<std::string>() + "  ·  RMS " + db(total["rms_dbfs"]) + " dBFS  ·  " +
                   decimal(report["frames"].get<double>() / kSampleRate, 2) + " s";
    if (comparing) summary += "  ·  Δ vs " + pinned_["scope"].get<std::string>();
    Elements header = {text(" Band Hz") | size(WIDTH, EQUAL, labelWidth),
                       text(" −90  …  +6") | size(WIDTH, EQUAL, width), field("RMS", 8, palette::dim)};
    if (!compact) header.push_back(field("Power", 8, palette::dim));
    header.push_back(field(showLR_ ? "L" : "Mid", 8, palette::dim));
    header.push_back(field(showLR_ ? "R" : "Side", 8, palette::dim));
    if (!compact) header.push_back(field("Side %", 8, palette::dim));
    header.push_back(field("Corr", 8, palette::dim));
    if (comparing) header.push_back(field("Δ dB", 8, palette::green));
    Elements body = {hbox(std::move(header)) | color(palette::dim)};
    const auto count = static_cast<int>(bands.size()) + 1;
    const int visible = std::clamp(c.height - 9, 1, count);
    const int start = std::clamp(band_ - visible / 2, 0, count - visible);
    for (int i = start; i < start + visible; ++i) {
      const auto& band = i ? bands[i - 1] : total;
      auto title = i ? hz(band["low_hz"].get<double>()) + "–" + hz(band["high_hz"].get<double>()) : "All";
      const auto& level = band["rms_dbfs"];
      double volume = level.is_null() ? 0 : (level.get<double>() + 90.) / 96.;
      auto ink = i == band_ ? palette::accent : i ? palette::value : palette::lilac;
      Elements row = {text(std::string(i == band_ ? "› " : "  ") + title) | color(ink) | size(WIDTH, EQUAL, labelWidth),
                      valueBar(static_cast<float>(std::clamp(volume, 0., 1.)), width, ink, i == band_),
                      field(db(level), 8, ink)};
      auto percent = [&](const char* key) {
        return band[key].is_null() ? std::string("—") : decimal(100 * band[key].get<double>(), 1) + "%";
      };
      if (!compact) row.push_back(field(percent("fraction"), 8, palette::text));
      row.push_back(field(db(band[showLR_ ? "left_dbfs" : "mid_dbfs"]), 8, palette::text));
      row.push_back(field(db(band[showLR_ ? "right_dbfs" : "side_dbfs"]), 8, palette::text));
      if (!compact) row.push_back(field(percent("side_fraction"), 8, palette::dim));
      const auto& corr = band["correlation"];
      const bool negative = !corr.is_null() && corr.get<double>() < 0;
      row.push_back(
          field(corr.is_null() ? "—" : decimal(corr.get<double>(), 2), 8, negative ? palette::record : palette::green));
      if (comparing) {
        const auto& pin = i ? pinned_["bands"][i - 1] : pinned_["total"];
        const auto& previous = pin["rms_dbfs"];
        std::string diff = "—";
        if (!level.is_null() && !previous.is_null()) {
          const double delta = level.get<double>() - previous.get<double>();
          diff = (delta > 0 ? "+" : "") + decimal(delta, 1);
        }
        row.push_back(field(diff, 8, palette::green));
      }
      auto line = hbox(std::move(row));
      if (i == band_) line = line | bgcolor(palette::raised) | bold;
      body.push_back(c.item(std::move(line), [this, i](Context&) { band_ = i; }, {}, Event::Character('c')));
    }
    body.push_back(filler());
    const bool earlier = outdated(c);
    auto note = earlier ? " Measured an earlier version · z then a to refresh"
                        : " c channels    n pin    x clear    z back    RMS dBFS    Power = share of total";
    return vbox({studioBar(c, "BANDS"), text(fit(summary, c.width - 1)) | color(palette::value),
                 pane("Frequency balance · 8192 point Hann", vbox(std::move(body)), true) | flex,
                 text(fit(note, c.width - 1)) | color(earlier ? palette::accent : palette::dim)});
  }
  void sync(Context& c) {
    if (generation_ == c.session.projectGeneration() && !path_.empty()) return;
    if (generation_ != c.session.projectGeneration()) {
      pinned_ = nullptr;
      history_ = false;
      profile_ = {};
      scope_ = kMasterScope;
      frequencies_ = false;
      dynamics_ = false;
      last_ = nullptr;
      detail_ = false;
      measured_.reset();
    }
    generation_ = c.session.projectGeneration();
    auto base = c.session.paths().exportsDir / c.session.name();
    std::error_code ec;
    path_ = base.string() + ".wav";
    for (int n = 2; fs::exists(path_, ec) && n < 10000; ++n) path_ = base.string() + " " + std::to_string(n) + ".wav";
  }
  void start(Context& c, bool analyze, std::optional<std::string> midi = {}, bool cc = false) {
    auto& s = c.session;
    const auto path = expandHome(midi ? *midi : path_);
    auto folder = path.parent_path() / (path.stem().string() + " stems");
    auto sources = path.parent_path() / (path.stem().string() + " sources");
    std::error_code ec;
    if (!analyze && fs::exists(path, ec)) {
      c.flash = "Output exists · choose a fresh path";
      return;
    }
    auto exe = fs::read_symlink("/proc/self/exe", ec).parent_path() / "ion-song";
    if (ec || !fs::is_regular_file(exe, ec)) {
      c.flash = "Build ion-song beside ion to export";
      return;
    }
    std::string error;
    if (!s.save(error)) {
      c.flash = error;
      return;
    }
    std::vector<std::string> args = {exe.string(), midi ? "midi-export" : analyze ? "analyze" : "render", s.name()};
    if (midi) {
      args.push_back(path.string());
      if (cc) args.push_back("--cc");
    } else if (!analyze) {
      args.insert(args.end(), {path.string(), "--bits", std::to_string(bits_)});
      if (stems_ & 1) args.insert(args.end(), {"--stems", folder.string()});
      if (stems_ & 2) args.insert(args.end(), {"--sources", sources.string()});
    }
    if (!midi && normalize_ == 1) args.insert(args.end(), {"--target", decimal(target_, 1)});
    if (!midi && normalize_) args.insert(args.end(), {"--peak", decimal(cap_, 1)});
    args.insert(args.end(), {"--revision", s.revision()});
    if (!midi) args.insert(args.end(), {"--tail", decimal(tail_), "--spectrum", scopeKey(scope_), "--profile", "192"});
    if (range_) {
      auto first = s.song().startRow(c.cursor.order, c.cursor.repeat);
      int end = range_ == 1 ? first + pattern(c).rows : s.song().totalRows();
      if (range_ == 2) first += c.cursor.row;
      args.insert(args.end(), {"--from", std::to_string(first), "--end", std::to_string(end)});
    }
    profile_.close(c);
    last_ = nullptr;
    measured_ = s.songVersion();
    selected_ = 0;
    action_ = 0;
    detail_ = frequencies_ = dynamics_ = false;
    jobGeneration_ = s.projectGeneration();
    start_ = std::chrono::steady_clock::now();
    job_ = std::async(std::launch::async, runRenderer, std::move(args));
  }
  void adjust(Context& c, int d, bool coarse) {
    switch (row_) {
      case 1:
        range_ = (range_ + d + 3) % 3;
        break;
      case 2:
        bits_ = (bits_ - 16 + 8 * d + 24) % 24 + 16;
        break;
      case 3:
        tail_ = std::clamp(tail_ + d * (coarse ? 1. : .1), 0., 60.);
        break;
      case 4:
        stems_ = (stems_ + d + 4) % 4;
        break;
      case 5:
        normalize_ = (normalize_ + 3 + d) % 3;
        break;
      case 6:
        target_ = std::clamp(target_ + d * (coarse ? 1. : .1), -60., 0.);
        break;
      case 8:
        scope_ = stepScope(scope_, d, c.session.trackCount());
        break;
      case 7:
        cap_ = std::clamp(cap_ + d * (coarse ? 1. : .1), -24., 0.);
        break;
    }
  }

 public:
  std::optional<int> focusedScope(Context&) override {
    if (dynamics_ && hasActions()) return actionScope();
    return std::nullopt;
  }
  std::optional<int> focusedInsert(Context&) override {
    if (dynamics_ && hasActions()) {
      const auto& slot = last_.at("dynamics").at(action_).at("slot");
      if (slot.is_number_integer()) return slot.get<int>() - 1;
    }
    return std::nullopt;
  }
  bool active() const override { return job_.valid(); }
  void leave(Context& c) override { profile_.close(c); }
  void stopAudition(Context& c) override { profile_.close(c); }
  bool audition(Context& c) override {
    sync(c);
    if (!history_) return false;
    if (available()) profile_.audition(c, last_, outdated(c));
    return true;
  }
  void tick(Context& c) override {
    if (!job_.valid() || job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
      last_ = job_.get();
    } catch (const std::exception& e) {
      last_ = {{"error", e.what()}};
    }
    if (jobGeneration_ != c.session.projectGeneration()) {
      c.flash = last_.contains("error") ? "Previous project's export failed · " + last_["error"].get<std::string>()
                                        : "Previous project's render or analysis completed";
      last_ = nullptr;
      measured_.reset();
      return;
    }
    if (last_.contains("profile") && !last_.at("profile").empty())
      profile_.refresh(last_);
    else
      history_ = false;
    if (last_.contains("error"))
      c.flash = last_["error"].get<std::string>();
    else {
      c.flash = last_.contains("midi")   ? "MIDI export complete"
                : last_["files"].empty() ? "Analysis complete"
                                         : "Export complete";
      if (!last_["files"].empty()) path_.clear();
    }
  }
  bool onEvent(Context& c, const Event& e) override {
    sync(c);
    if (job_.valid()) return false;
    if (available() && last_.contains("profile") && e == Event::Character('h')) {
      profile_.close(c);
      history_ = !history_;
      detail_ = dynamics_ = frequencies_ = false;
      return true;
    }
    if (history_ && available()) {
      if (e == Event::Escape || e == Event::Tab || e == Event::TabReverse) {
        profile_.close(c);
        history_ = false;
        detail_ = e != Event::Escape;
        return true;
      }
      if (e == Event::Character('a')) {
        start(c, true);
        return true;
      }
      if (e == Event::Character('z') || (e == Event::Character('d') && hasActions())) {
        profile_.close(c);
        history_ = false;
      } else if (e != Event::Character('d')) {
        return profile_.onEvent(c, e, last_, outdated(c));
      }
    }
    if (available() && e == Event::Character('d')) {
      if (hasActions()) {
        dynamics_ = !dynamics_;
        frequencies_ = detail_ = false;
      } else
        c.flash = "No dynamics inserts or ducking · limiter peaks are on Tab";
      return true;
    }
    if (available() && last_.contains("spectrum") && e == Event::Character('z')) {
      frequencies_ = !frequencies_;
      detail_ = dynamics_ = false;
      return true;
    }
    if (dynamics_ && hasActions()) {
      if (e == Event::Tab || e == Event::TabReverse || e == Event::Escape) {
        dynamics_ = false;
        detail_ = e != Event::Escape;
      } else if (e == Event::ArrowUp || e == Event::ArrowDown)
        action_ = std::clamp(action_ + (e == Event::ArrowDown ? 1 : -1), 0,
                             static_cast<int>(last_.at("dynamics").size()) - 1);
      else if (e == Event::Return)
        jump(c);
      else
        return false;
      return true;
    }
    if (available() && frequencies_) {
      if (e == Event::Tab || e == Event::TabReverse || e == Event::Escape) {
        frequencies_ = false;
        detail_ = e != Event::Escape;
      } else if (e == Event::ArrowUp || e == Event::ArrowDown) {
        band_ = std::clamp(band_ + (e == Event::ArrowDown ? 1 : -1), 0,
                           static_cast<int>(last_["spectrum"]["bands"].size()));
      } else if (e == Event::Character('c')) {
        showLR_ = !showLR_;
      } else if (e == Event::Character('n')) {
        pinned_ = last_.at("spectrum");
        c.flash = "Pinned frequency balance · analyze again to compare";
      } else if (e == Event::Character('x')) {
        pinned_ = nullptr;
      } else
        return false;
      return true;
    }
    if (available() && (e == Event::Tab || e == Event::TabReverse || (detail_ && e == Event::Escape))) {
      detail_ = !detail_;
      return true;
    }
    if (detail_ && available()) {
      if (e == Event::ArrowUp || e == Event::ArrowDown)
        selected_ = std::clamp(selected_ + (e == Event::ArrowDown ? 1 : -1), 0,
                               static_cast<int>(last_.at("levels").size()) + 2);
      else if (e == Event::Return)
        jump(c);
      else
        return false;
      return true;
    }
    if (e == Event::ArrowDown || e == Event::ArrowUp)
      row_ = std::clamp(row_ + (e == Event::ArrowDown ? 1 : -1), 0, 8);
    else if (e == Event::Character('a') || e == Event::Character('b'))
      start(c, e == Event::Character('a'));
    else if (e == Event::Character('h'))
      c.flash = "Save and analyze with a, then h for the master profile";
    else if (e == Event::Character('i') || e == Event::Character('Y')) {
      const bool cc = e == Event::Character('Y');
      const auto base = c.session.paths().exportsDir / c.session.name();
      std::string path = base.string() + ".mid";
      std::error_code ec;
      for (int n = 2; fs::exists(path, ec) && n < 10000; ++n) path = base.string() + " " + std::to_string(n) + ".mid";
      prompt(
          c, cc ? "Export MIDI and mapped CCs" : "Export MIDI · notes, expression and tempo", path,
          [this, cc](Context& ctx, const std::string& p) {
            if (!p.empty()) start(ctx, false, p, cc);
          },
          true);
    } else if (e == Event::Return) {
      if (!row_)
        prompt(c, "New WAV destination", path_, [this](Context&, const std::string& p) { path_ = p; }, true);
      else
        adjust(c, 1, false);
    } else if (auto delta = nudgeOf(e); delta.direction)
      adjust(c, delta.direction, delta.coarse);
    else
      return false;
    return true;
  }
  Hints hints(Context&) override {
    if (history_ && available()) return profile_.hints();
    if (dynamics_ && hasActions())
      return {{"↑↓", "Processor"}, {"⏎", "Go to change"}, {"d", "Report"}, {"h", "Profile"},
              {"Tab", "Peaks"},    {"z", "Bands"},        {"Esc", "Back"}};
    if (frequencies_ && available())
      return {{"c", "Channels"}, {"n", "Pin"},     {"x", "Clear"}, {"z", "Report"},
              {"h", "Profile"},  {"Tab", "Peaks"}, {"↑↓", "Band"}, {"Esc", "Back"}};
    if (detail_ && available())
      return {{"↑↓", "Signal"}, {"z", "Spectrum"}, {"⏎", "Go to peak"},
              {"h", "Profile"}, {"Tab", "Report"}, {"Esc", "Back"}};
    return {{"a", "Save & analyze"}, {"b", "Save & render"},   {"Tab", "Levels / peaks"},
            {"h", "Profile"},        {"z", "Spectrum report"}, {"d", "Dynamics"},
            {"i", "MIDI"},           {"Y", "MIDI + CC"},       {"⏎", "Edit"},
            {"←→", "Adjust"},        {"↑↓", "Field"},          {"?", "Guide"}};
  }
  Element render(Context& c) override {
    sync(c);
    if (history_ && available()) return profile_.render(c, last_, outdated(c));
    if (dynamics_ && hasActions()) return dynamics(c);
    if (frequencies_ && available()) return frequencies(c);
    if (detail_ && available()) return levels(c);
    const char* ranges[] = {"Full song", "Pattern once", "Cursor to end"};
    const char* forms[] = {"off", "Mix stems", "8 sources", "Mix + sources"};
    const char* names[] = {"Destination", "Range",       "Depth",    "Tail",    "Float files",
                           "Normalize",   "Target LUFS", "Peak cap", "Spectrum"};
    int width = std::clamp(c.width / 2, 32, 62);
    std::string values[] = {fit(abbreviateHome(path_), width - 17),
                            ranges[range_],
                            bits_ == 32 ? "32 float" : std::to_string(bits_) + " PCM + TPDF",
                            decimal(tail_) + " s",
                            forms[stems_],
                            normalize_ == 1   ? "LUFS + cap"
                            : normalize_ == 2 ? "Cap only"
                                              : "off",
                            decimal(target_),
                            decimal(cap_) + " dBTP",
                            scopeLabel(scope_)};
    Elements params;
    for (int i = 0; i < 9; ++i)
      params.push_back(c.value(paramRow(names[i], values[i], i == row_, 13), [this, i](Context&) { row_ = i; }));
    params.push_back(filler());
    params.push_back(text(" 48 kHz · stereo · no overwrite") | color(palette::dim));
    Elements report;
    if (job_.valid()) {
      auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
      report.push_back(text(" Rendering · " + decimal(elapsed, 1) + " s") | bold | color(palette::accent));
      report.push_back(text(" Editing can continue") | color(palette::dim));
    } else if (last_.is_null()) {
      report = {text(" Check loudness and headroom") | color(palette::value),
                text(" with a before export."),
                text(" h   Master level history") | color(palette::dim),
                text(" z   Frequency balance") | color(palette::dim),
                text(" i   Notes + expression") | color(palette::value),
                text(" Y   Include mapped CCs") | color(palette::dim),
                text(""),
                text(" Exports save the project first.") | color(palette::dim)};
    } else if (last_.contains("error")) {
      report.push_back(paragraph(last_.at("error").get<std::string>()) | color(palette::record));
    } else if (last_.contains("midi")) {
      auto& info = last_.at("midi");
      report.push_back(text(" MIDI · 960 PPQ") | bold | color(palette::value));
      report.push_back(text(" " + info.at("notes").dump() + " notes · " + info.at("controls").dump() + " controls"));
      report.push_back(text(" " + info.at("bend_events").dump() + " bend · " + info.at("pressure_events").dump() +
                            " pressure · " + info.at("cc_events").dump() + " CC"));
      report.push_back(text(" " + info.at("rows").dump() + " rows · " + info.at("patterns").dump() + " sections"));
      report.push_back(separator());
      report.push_back(paragraph(last_.at("files").at(0).get<std::string>()) | color(palette::green));
      for (const auto& msg : last_.at("warnings"))
        report.push_back(paragraph(msg.get<std::string>()) | color(palette::accent));
    } else {
      auto row = [&](const std::string& key, const char* label, const char* unit) {
        auto& val = last_.at(key);
        report.push_back(paramRow(label, val.is_null() ? "—" : decimal(val.get<double>()) + " " + unit, false, 14));
      };
      row("integrated_lufs", "Integrated", "LUFS");
      row("lra_lu", "Range", "LU");
      row("plr_db", "Peak / LUFS", "dB");
      row("estimated_dbtp", "Est. peak", "dBTP");
      row("sample_peak_dbfs", "Sample peak", "dBFS");
      row("gain_db", "Gain", "dB");
      row("max_reduction_db", "Limiter", "dB");
      if (c.height >= 27) {
        row("max_momentary_lufs", "Max M", "LUFS");
        row("max_short_term_lufs", "Max S", "LUFS");
      }
      if (last_["gain_db"].get<double>() != 0) row("input_integrated_lufs", "Before gain", "LUFS");
      report.push_back(text(" h   Master profile") | color(palette::value));
      report.push_back(text(hasActions() ? " Tab peaks   z bands   d dynamics" : " Tab levels / peaks    z bands") |
                       color(palette::accent));
      report.push_back(separator());
      if (!last_["files"].empty())
        report.push_back(paragraph(last_["files"].back().get<std::string>()) | color(palette::green));
      for (const auto& message : last_["warnings"])
        report.push_back(paragraph(message.get<std::string>()) | color(palette::accent));
    }
    report.push_back(filler());
    return vbox({studioBar(c, "EXPORT"), text(" " + fit(abbreviateHome(path_), c.width - 2)) | color(palette::value),
                 hbox({pane("Mixdown", vbox(params), true) | size(WIDTH, EQUAL, width),
                       pane("Report", vbox(report), false) | flex}) |
                     flex});
  }
};
}  // namespace
std::unique_ptr<Screen> makeExportScreen() {
  return std::make_unique<Export>();
}
}  // namespace ion::ui
