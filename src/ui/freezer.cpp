#include "ui/freezer.h"

#include <algorithm>

namespace ion::ui {
namespace fs = std::filesystem;

Freezer::~Freezer() { cancel_ = true; }

void Freezer::toggle(Context& c, int track) {
  auto& s = c.session;
  if (s.freezeState(track) == Session::Freeze::On) {
    s.setFrozen(track, {});
    c.flash = "Track " + std::to_string(track + 1) + " plays live again";
    return;
  }
  if (const auto why = s.freezeProblem(track); !why.empty()) {
    c.flash = why;
    return;
  }
  if (std::find(waiting_.begin(), waiting_.end(), track) == waiting_.end()) waiting_.push_back(track);
  c.flash = "Freezing track " + std::to_string(track + 1) + "…";
  next(c);
}

void Freezer::next(Context& c) {
  if (work_.valid() || waiting_.empty()) return;
  const int track = waiting_.front();
  waiting_.pop_front();
  auto& s = c.session;
  try {
    const auto renderer = fs::read_symlink("/proc/self/exe").parent_path() / "ion-song";
    if (!fs::is_regular_file(renderer)) throw std::runtime_error("ion-song is missing beside ion, so tracks can't be frozen");
    generation_ = s.projectGeneration();
    cancel_ = false;
    work_ = std::async(std::launch::async, [this, renderer, project = s.name(), folder = s.paths().projectDir(s.name()),
                                            job = planFreeze(s, track)] {
      Result out{job.track, {}, {}};
      try {
        out.audio = renderFreeze(renderer, project, folder, job, cancel_);
      } catch (const std::exception& e) {
        out.error = e.what();
      }
      return out;
    });
  } catch (const std::exception& e) {
    c.flash = e.what();
  }
}

void Freezer::tick(Context& c) {
  auto& s = c.session;
  if (work_.valid() && generation_ != s.projectGeneration()) {  // another project was opened
    cancel_ = true;
    waiting_.clear();
  }
  if (!work_.valid() || work_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  auto result = work_.get();
  if (generation_ == s.projectGeneration() && !cancel_) {
    const auto name = "Track " + std::to_string(result.track + 1);
    if (!result.error.empty())
      c.flash = name + " isn't frozen · " + result.error;
    else if (result.track >= s.trackCount() || s.frozenKey(result.track, s.song()) != result.audio.key)
      c.flash = name + " changed meanwhile · f freezes it as it is now";
    else {
      s.setFrozen(result.track, std::move(result.audio));
      pruneFrozen(s);
      c.flash = name + " frozen · effects and fader stay live · f thaws it";
    }
  }
  next(c);
}
}  // namespace ion::ui
