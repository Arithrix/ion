#include "studio/freeze.h"

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace ion {
namespace fs = std::filesystem;
using nlohmann::json;

FreezeJob planFreeze(const Session& session, int track) {
  if (const auto why = session.freezeProblem(track); !why.empty())
    throw std::invalid_argument("Track " + std::to_string(track + 1) + ": " + why);
  FreezeJob job;
  job.track = track;
  job.key = session.frozenKey(track, session.song());
  job.source = {track, PrintTap::Dry, 0, session.song().totalRows()};
  // Only this track's music and instrument: the others would cost time and change nothing.
  Song song = session.song();
  auto others = [track](const auto& item) { return item.track != track; };
  std::erase_if(song.clips, others);
  for (auto& p : song.patterns) {
    std::erase_if(p.notes, others);
    std::erase_if(p.clips, others);
  }
  json document = json::parse(session.toJson());
  document["song"] = writeSong(song);
  document.erase("mixes");
  auto& tracks = document["tracks"];
  for (std::size_t i = 0; i < tracks.size(); ++i) {
    if (static_cast<int>(i) != track) tracks[i] = {{"track", i + 1}, {"engine", "none"}};
    tracks[i].erase("frozen");
  }
  job.document = document.dump(-1, ' ', false, json::error_handler_t::replace);
  return job;
}

FrozenAudio renderFreeze(const fs::path& renderer, const std::string& project, const fs::path& folder,
                         const FreezeJob& job, const std::atomic<bool>& cancel) {
  const auto audio = renderPrint(renderer, project, job.document, job.source, cancel);
  PrintFile file(folder, job.source, audio, &cancel, "frozen");
  FrozenAudio out{file.publish(), job.key};
  file.commit();
  return out;
}

void pruneFrozen(const Session& session) {
  const auto root = session.paths().projectDir(session.name());
  std::error_code ec;
  if (fs::is_symlink(root / "frozen", ec)) return;
  const auto old = fs::file_time_type::clock::now() - std::chrono::hours(24);
  std::vector<fs::path> unused;
  for (fs::directory_iterator it(root / "frozen", ec), end; !ec && it != end; it.increment(ec)) {
    const auto& path = it->path();
    if (path.extension() != ".wav" || !it->is_regular_file(ec) || it->last_write_time(ec) > old) continue;
    const auto name = "frozen/" + path.filename().string();
    bool used = false;
    for (int t = 0; t < session.trackCount(); ++t) used |= session.track(t).frozen.file == name;
    if (!used) unused.push_back(path);
  }
  for (const auto& path : unused) fs::remove(path, ec);
}
}  // namespace ion
