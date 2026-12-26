#include "ui/review_player.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>

#include "project/proposal.h"

namespace ion::ui {
using namespace ftxui;

ReviewPlayer::~ReviewPlayer() {
  cancel_.store(true);
  if (job_.valid()) job_.wait();
}

void ReviewPlayer::stop(Context& c) {
  c.module.monitor().comparison().stop();
  playing_ = false;
  if (job_.valid()) {
    cancel_.store(true);
    job_.wait();
    job_ = {};
  }
}
void ReviewPlayer::leave(Context& c) {
  stop(c);
  audio_.reset();
  error_.clear();
}
void ReviewPlayer::reset(Context& c, bool draft) {
  leave(c);
  c.cursor.sync(c.session);
  cursor_ = c.cursor.global(c.session);
  track_ = c.track;
  order_ = c.cursor.order;
  draft_ = draft;
  start_ = draft_ ? 0 : cursor_;
  barRows_ = c.session.song().rowsPerBeat * c.session.song().beatsPerBar;
  alternative_ = true;
  matched_ = false;
}
void ReviewPlayer::use(Context& c) {
  error_.clear();
  if (!audio_) return;
  if (!audio_->measurable()) matched_ = false;
  c.module.monitor().comparison().play(audio_, alternative_, matched_);
  playing_ = true;
}
void ReviewPlayer::tick(Context& c) {
  if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    try {
      audio_ = job_.get();
      use(c);
    } catch (const std::exception& e) {
      error_ = e.what();
      playing_ = false;
    }
  }
  if (playing_ && !c.module.monitor().comparison().playing()) playing_ = false;
}
void ReviewPlayer::hear(Context& c, const Session::ExternalReview& review) {
  auto& deck = c.module.monitor().comparison();
  if (playing_) {
    deck.select(alternative_);
    return;
  }
  if (job_.valid()) return;
  if (audio_) {
    use(c);
    return;
  }
  if (!review.ready() && !review.proposal()) {
    error_ = "Nothing to compare";
    return;
  }
  error_.clear();
  std::error_code ec;
  auto exe = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path() / "ion-song";
  if (ec || !std::filesystem::is_regular_file(exe, ec)) {
    error_ = "Build ion-song beside ion to compare";
    return;
  }
  try {
    std::string before = review.ready() ? review.previewDocument(false) : std::string(review.proposal()->base());
    std::string after = review.ready() ? review.previewDocument(true) : std::string(review.proposal()->proposed());
    ListenRange range{start_, bars_, draft_ ? track_ : -1, order_};
    cancel_.store(false);
    job_ = std::async(std::launch::async,
                      [this, exe = std::move(exe), name = c.session.name(), a = std::move(before), b = std::move(after),
                       range] { return renderComparison(exe, name, a, b, range, cancel_); });
  } catch (const std::exception& e) {
    error_ = e.what();
  }
}
bool ReviewPlayer::handle(Context& c, const Event& key, const Session::ExternalReview& review) {
  const auto k = [&](char ch) { return key == Event::Character(ch); };
  if (key == Event::F8 || (k(' ') && busy())) {
    stop(c);
    return true;
  }
  if (!review.ready() && !review.proposal()) return false;
  auto& player = c.module.monitor().comparison();
  if (k('a') || k('b') || k(' ')) {
    if (!k(' ')) alternative_ = k('b');
    hear(c, review);
  } else if (k('m')) {
    if (audio_ && !audio_->measurable()) {
      c.flash = "Match needs a loudness reading for both sides";
      return true;
    }
    matched_ = !matched_;
    player.match(matched_);
  } else if (k('0')) {
    if (playing_)
      player.rewind();
    else
      hear(c, review);
  } else {
    auto old = ListenRange{start_, bars_, draft_ ? track_ : -1, order_};
    if (k('t')) {
      draft_ = !draft_;
      start_ = draft_ ? 0 : cursor_;
    } else if (k('f'))
      start_ = start_ == 0 && !draft_ ? cursor_ : 0;
    else if (k('[') || k(']')) {
      if (!draft_) start_ = 0;
      draft_ = true;
      track_ = (track_ + c.session.trackCount() + (k(']') ? 1 : -1)) % c.session.trackCount();
    } else if (k('-') || k('+') || k('=')) {
      bars_ = std::clamp(k('-') ? bars_ / 2 : bars_ * 2, 1, 16);
    } else if (k(',') || k('.')) {
      start_ = std::clamp(start_ + (k('.') ? 1 : -1) * bars_ * barRows_, 0, kMaxSongRows - 1);
    } else
      return false;
    if (old.from != start_ || old.bars != bars_ || old.draftTrack != (draft_ ? track_ : -1)) {
      bool again = busy();
      leave(c);
      if (again) hear(c, review);
    }
  }
  return true;
}

int ReviewPlayer::height(int width) const {
  return (width >= 75 ? 1 : 2) + (job_.valid() || audio_ || !error_.empty() ? 1 : 0);
}
Element ReviewPlayer::render(Context& c, int width, bool original, const char* alternative) {
  auto button = [&](const std::string& name, char key, Color ink, bool filled = false) {
    return c.button(badge(name, ink, filled), Event::Character(key));
  };
  auto source = button(draft_ ? "t Draft T" + std::to_string(track_ + 1) : "t Song", 't', palette::lilac);
  Elements range{source, button("f r" + std::to_string(start_), 'f', palette::dim), button("−", '-', palette::value),
                 text(std::to_string(bars_) + (bars_ == 1 ? " bar" : " bars")) | color(palette::dim),
                 button("+", '+', palette::value)};
  Elements keys{button(busy() ? "Spc Stop" : "Spc Hear", ' ', palette::value, busy()),
                button(original ? "a Base" : "a Current", 'a', palette::lilac, !alternative_),
                button(std::string("b ") + alternative, 'b', palette::lilac, alternative_),
                button("m Match", 'm', audio_ && !audio_->measurable() ? palette::faint : palette::accent, matched_)};
  Elements content;
  if (width >= 75)
    content.push_back(hbox({hbox(keys), filler(), hbox(range)}));
  else {
    content.push_back(hbox(keys));
    content.push_back(hbox({hbox(range), filler(), text(width >= 50 ? ", . Move  " : "") | color(palette::dim)}));
  }
  if (!error_.empty())
    content.push_back(text(" " + fit(error_, width - 2)) | color(palette::record));
  else if (job_.valid())
    content.push_back(text(" Preparing A/B in memory · F8 cancels") | color(palette::value));
  else if (audio_) {
    auto& deck = c.module.monitor().comparison();
    const auto& ref = audio_->side[alternative_];
    auto timing = decimal(static_cast<double>(deck.position()) / kSampleRate, 1) + "/" +
                  decimal(static_cast<double>(audio_->frames()) / kSampleRate, 1) + "s";
    std::string label = !ref.warning.empty() ? ref.warning
                        : ref.loudness < -70 ? "No gated reading"
                                             : decimal(ref.loudness, 1) + " LUFS";
    if (matched_ && audio_->measurable())
      label += " " + decimal(20. * std::log10(audio_->matchGain(alternative_)), 1) + " dB";
    auto ratio = static_cast<float>(deck.position()) / static_cast<float>(audio_->frames());
    content.push_back(hbox({text(" " + timing + " ") | color(palette::text),
                            gauge(playing_ ? std::clamp(ratio, 0.f, 1.f) : 0.f) | flex | color(palette::green),
                            text(" " + fit(label, std::max(6, width - 28)) + " ") | color(palette::dim)}));
  }
  return vbox(content);
}
}  // namespace ion::ui
