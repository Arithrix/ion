#include "app/print_command.h"

#include <charconv>
#include <cmath>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "project/session.h"

namespace ion {
namespace {
void require(bool valid, const std::string& message) {
  if (!valid) throw std::invalid_argument(message);
}
int parseInt(const std::string& text, int lo, int hi) {
  int value = 0;
  auto res = std::from_chars(text.data(), text.data() + text.size(), value);
  require(res.ec == std::errc{} && res.ptr == text.data() + text.size() && value >= lo && value <= hi,
          "Expected an integer from " + std::to_string(lo) + " to " + std::to_string(hi));
  return value;
}
}  // namespace
PrintRequest readPrintRequest(const std::vector<std::string>& args) {
  std::set<std::string> seen;
  PrintRequest r;
  auto& source = r.source;
  auto& target = r.target;
  source.scope = -1;
  target.track = -1;
  target.kind = PrintTo::File;
  for (size_t i = 2; i < args.size(); ++i) {
    const auto& k = args[i];
    require(seen.insert(k).second, "Repeated option " + k);
    if (k == "--preroll") {
      source.preroll = true;
      continue;
    }
    if (k == "--mute-source") {
      target.muteSource = true;
      continue;
    }
    if (k == "--layer") {
      target.layer = true;
      continue;
    }
    require(++i < args.size() && !args[i].empty(), "Missing value for " + k);
    const auto& v = args[i];
    if (k == "--source") {
      for (int j = 0; j < kScopeCount; ++j)
        if (scopeKey(j) == v) source.scope = j;
    } else if (k == "--tap") {
      if (v == "instrument")
        source.tap = PrintTap::Instrument;
      else if (v == "dry")
        source.tap = PrintTap::Dry;
      else
        require(v == "post", "Choose instrument, dry or post");
    } else if (k == "--target") {
      if (v == "clip")
        target.kind = PrintTo::Clip;
      else if (v == "sampler")
        target.kind = PrintTo::Sampler;
      else if (v == "drum")
        target.kind = PrintTo::Drum;
      else
        require(v == "file", "Choose clip, sampler, drum or file");
    } else if (k == "--from")
      source.from = parseInt(v, 0, kMaxSongRows - 1);
    else if (k == "--end")
      source.end = parseInt(v, 1, kMaxSongRows);
    else if (k == "--tail") {
      size_t used = 0;
      source.tail = std::stod(v, &used);
      require(used == v.size() && std::isfinite(source.tail), "Invalid tail");
    } else if (k == "--to-track")
      target.track = parseInt(v, 1, kTrackCount) - 1;
    else if (k == "--pad")
      target.pad = parseInt(v, 1, 16) - 1;
    else if (k == "--edit")
      r.edit = v;
    else if (k == "--proposal")
      r.proposal = v;
    else if (k == "--version")
      r.version = v;
    else if (k == "--revision")
      r.revision = v;
    else
      throw std::invalid_argument("Unknown print option " + k);
  }
  require(source.scope >= 0, "Choose --source track1..track8, group1..group4, delay, reverb or master");
  if (!seen.contains("--target") && target.track >= 0) target.kind = PrintTo::Clip;
  require(target.kind != PrintTo::File || target.track < 0, "File only does not take a destination track");
  require(!seen.contains("--pad") || target.kind == PrintTo::Drum, "Use --pad with --target drum");
  return r;
}

nlohmann::json printCommand(Module& module, Session& s, PrintRequest r, const std::string& revision, bool dry) {
  using nlohmann::json;
  auto& source = r.source;
  auto& target = r.target;
  if (!source.end) source.end = s.song().totalRows();
  if (target.kind != PrintTo::File && target.track < 0) target.track = availablePrintTrack(s, source.scope);
  auto plan = planPrint(s, source, target);
  auto audio = makePrint(module, s, source);
  const bool preview = r.edit || r.proposal || r.version;
  if (preview && target.kind != PrintTo::File) {
    // Check both snapshots. A vacant pad or strip in an old version can
    // already hold a different part in today's project.
    std::string error;
    if (!s.load(s.name(), error)) throw std::runtime_error(error);
    require(s.revision() == revision, "Project changed during print · inspect again");
    auto destination = planPrint(s, source, target, plan.frames);
    if (target.kind == PrintTo::Clip && destination.length != plan.length)
      destination.warnings.push_back("Clip length follows the saved project's tempo map and song end");
    plan = std::move(destination);
  }
  if (!audio.warning.empty()) plan.warnings.push_back(audio.warning);
  const double seconds = double(audio.frames()) / kSampleRate;
  json out = {{"project", s.name()},
              {"revision", revision},
              {"written", false},
              {"project_written", false},
              {"preview", preview},
              {"target", printTargetKey(target.kind)},
              {"source", scopeKey(source.scope)},
              {"tap", printTapKey(source.tap)},
              {"from", source.from},
              {"end", source.end},
              {"tail", source.tail},
              {"preroll", source.preroll},
              {"frames", audio.frames()},
              {"seconds", seconds},
              {"rate", kSampleRate},
              {"bits", 32},
              {"sample_peak_dbfs", 20 * std::log10(audio.peak)},
              {"integrated_lufs", audio.loudness <= -120 ? json(nullptr) : json(audio.loudness)},
              {"warnings", std::move(plan.warnings)}};
  if (r.proposal) out["proposal_id"] = *r.proposal;
  if (r.version) out["version_id"] = *r.version;
  if (target.kind != PrintTo::File) out["to_track"] = target.track + 1;
  if (target.kind == PrintTo::Drum) out["pad"] = target.pad + 1;
  if (dry) return out;
  PrintFile stage(s.paths().projectDir(s.name()), source, audio);
  auto path = stage.publish();
  out["file"] = path;
  if (target.kind != PrintTo::File) {
    out["edit"] = printEdit(plan, source, target, path);
    out["edit"]["revision"] = revision;
  }
  out["written"] = true;
  stage.commit();
  return out;
}
}  // namespace ion
