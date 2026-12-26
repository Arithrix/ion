#include "studio/sequencer.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <limits>
#include <utility>

#include "engine/module.h"
#include "studio/clip_clock.h"

namespace ion {
namespace {
constexpr float kUnset = std::numeric_limits<float>::quiet_NaN();
}
Sequencer::Sequencer(Module& module) : m_(module), clipClock_(std::make_unique<ClipClock>()) {
  for (auto& track : held_) track.fill(-1);
  automated_.fill(kUnset);
}
Sequencer::~Sequencer() {
  delete timeline_;
  reclaim();
}
void Sequencer::reclaim() noexcept {
  auto* t = retired_.exchange(nullptr);
  while (t) {
    auto* next = t->retiredNext;
    delete t;
    t = next;
  }
}

void Sequencer::publish(Timeline* t) noexcept {
  Timeline* old = timeline_;
  if ((playing_ && !t) || finished_) stop();
  if (playing_) cutClips(m_.frames_);
  const double row = playing_ ? old->rowAt(position_) : 0;
  restore();
  timeline_ = t;
  if (playing_) {
    // Edits arrive only between blocks. Preserve gates still present at their
    // new time and release anything the edit removed (including its note-off).
    for (int tr = 0; tr < m_.tracks_; ++tr) {
      for (int note = 0; note < 128; ++note) {
        auto& on = held_[tr][note];
        if (on < 0) continue;
        // A delayed or swung attack rounds to a neighbouring frame at another tempo.
        const auto mapped = t->frameAt(old->rowAt(on));
        int64_t found = -1;
        for (auto i = t->eventIndex(mapped - 2); i < t->events.size() && t->events[i].frame <= mapped + 2; ++i) {
          const auto& event = t->events[i];
          if (event.velocity && event.track == tr && event.note == note && event.until > t->frameAt(row) &&
              (found < 0 || std::abs(event.frame - mapped) < std::abs(found - mapped)))
            found = event.frame;
        }
        if (found >= 0)
          on = found;
        else {
          m_.dispatchTrack(tr, {0x80, static_cast<uint8_t>(note), 0});
          on = -1;
        }
      }
    }
    request_.row = std::clamp(request_.row, 0, t->count() - 1);
    boundaries();
    // A fractional-length loop can already have wrapped after the latest
    // MIDI pulse. Keep its negative pulse offset across ordinary edits.
    if (clocked_ && old->ticks() != t->ticks()) {
      pulse_ = std::fmod(static_cast<double>(lastTick_), t->ticks());
      if (dueFrame(t->ticks()) < m_.frames_) pulse_ -= t->ticks();
    }
    const auto newPosition =
        clocked_ ? std::min(t->duration() - 1, t->frameAtTick(localTick(m_.frames_))) : t->frameAt(row);
    if (newPosition >= end_ || newPosition < first_) {
      for (int tr = 0; tr < m_.tracks_; ++tr) release(tr);
      if (request_.mode == LoopMode::Once)
        stop();
      else {
        seek(first_);
        pendingChase_ = true;
      }
    } else
      seek(newPosition);
  }
  if (t && clocked_) clipClock_->capture(t->clockPins, pulse_, true);
  if (old) {
    old->retiredNext = retired_.load();
    while (!retired_.compare_exchange_weak(old->retiredNext, old)) {
    }
  }
}
void Sequencer::boundaries() noexcept {
  first_ = 0;
  end_ = request_.mode == LoopMode::Once && request_.end > request_.row ? timeline_->frameAt(request_.end)
                                                                        : timeline_->duration();
  if (request_.mode == LoopMode::Pattern) {
    const auto& r = timeline_->rows[request_.row];
    first_ = timeline_->rows[r.first].frame;
    end_ = timeline_->rows[r.end].frame;
  } else if (request_.mode == LoopMode::Range) {
    const int first = std::clamp(request_.from, 0, timeline_->count() - 1);
    first_ = timeline_->rows[first].frame;
    end_ = timeline_->rows[std::clamp(request_.end, first + 1, timeline_->count())].frame;
  }
  if (request_.preview && request_.previewFrom >= 0 && request_.previewEnd > request_.previewFrom) {
    first_ = std::min(timeline_->duration() - 1, timeline_->frameAt(request_.previewFrom));
    end_ = std::max(first_ + 1, timeline_->frameAt(request_.previewEnd));
  }
  firstRow_ = static_cast<int>(timeline_->rowAt(first_));
  endRow_ = static_cast<int>(timeline_->rowAt(end_));
}
void Sequencer::seek(int64_t frame) noexcept {
  position_ = frame;
  entering_ = exactPreview() ? kDeclick : 0;
  entered_ = frame;
  enteredTick_ = timeline_->tickAt(frame) - .01;
  nextPulse_ = static_cast<int64_t>(std::ceil(timeline_->tickAt(frame) - 1e-8));
  nextPulseFrame_ = timeline_->frameAtTick(static_cast<double>(nextPulse_));
  event_ = timeline_->eventIndex(position_);
  const auto& r = timeline_->rows[timeline_->rowIndex(frame)];
  // A late pulse can leave the nominal frame rounded to the next
  // occurrence while the current one is still audible.
  const auto& earlier = timeline_->rows[timeline_->rowIndex(std::max<int64_t>(0, frame - 1))];
  clockRegions_.seek(timeline_->clockRegions, timeline_->songClockRegions, timeline_->rows[earlier.first].tick);
  regions_.seek(timeline_->regions, timeline_->songRegions, timeline_->rows[r.first].frame);
}
void Sequencer::chaseNotes() noexcept {
  pendingChase_ = false;
  const auto& t = *timeline_;
  if (t.chase == ChaseMode::Off || !position_) return;
  const auto count = t.heldBefore(position_, prior_);
  for (std::size_t i = 0; i < count; ++i) {
    const auto& event = t.events[prior_[i]];
    const auto* e = m_.sounds_.engine(event.track);
    if (!e) e = m_.engines_[event.track];
    if ((!e && !m_.midiOut_.route(event.track)) || !chaseEnabled(t.chase, e && e->type() == EngineType::Drum)) continue;
    trigger(event);
  }
}
void Sequencer::start(PlayRequest request, bool recording) noexcept {
  stop();
  if (!timeline_) return;
  request_ = request;
  request_.row = std::clamp(request.row, 0, timeline_->count() - 1);
  boundaries();
  auto pos = timeline_->rows[request_.row].frame;
  if (request_.preroll > 0) pos = std::max(first_, pos - request_.preroll);
  seek(pos < first_ || pos >= end_ ? first_ : pos);
  pendingChase_ = true;
  playing_ = true;
  const auto bars = (request_.preview || request_.holdEnd)
                        ? 0
                        : m_.beatGuide_.count(request.countBars, recording || token_ || m_.take_);
  if (bars > 0) {
    leading_ = true;
    const int beats = bars * timeline_->beatsPerBar;
    countStart_ = m_.frames_;
    countPeriod_ = 60.0 * kSampleRate / (tempo() * 24.);
    countEnd_ = countStart_ + std::llround(24. * beats * countPeriod_);
    countAnchor_ = timeline_->tickAt(position_);
    countTick_ = static_cast<int64_t>(std::ceil(countAnchor_ - 1e-8)) - beats * 24;
    countNext_ = countEnd_ + std::llround((static_cast<double>(countTick_) - countAnchor_) * countPeriod_);
    status_.countLeft.store(beats);
  }
  if (++run_ == 0) ++run_;
  status_.run.store(run_);
  status_.mode.store(request.mode);
  status_.loops.store(0);
  status_.preview.store(request.preview);
  update();
}
void Sequencer::release(int track) noexcept {
  for (int n = 0; n < 128; ++n) {
    auto& active = held_[track][n];
    if (active < 0) continue;
    m_.dispatchTrack(track, {0x80, static_cast<uint8_t>(n), 0});
    active = -1;
  }
}
void Sequencer::stop() noexcept {
  pendingChase_ = false;
  waiting_ = clocked_ = false;
  if (playing_) finish(m_.frames_);
  if (finished_) restore();
  finished_ = false;
}
// Keep what the open clips would have played next, faded to nothing. Called
// before the position, the clock or the timeline moves away from them.
void Sequencer::cutClips(int64_t at) noexcept {
  if (leading_ || exactPreview()) return;
  for (auto& t : cutLeft_) t.fill(0);
  for (auto& t : cutRight_) t.fill(0);
  if (clocked_)
    clockRegions_.each(timeline_->clockRegions, [&](const ClockRegion& c) {
      const auto n = std::min<int64_t>(kDeclick, dueFrame(c.crop) - at);
      if (n > 0)
        c.add(cutLeft_[c.source.track].data(), cutRight_[c.source.track].data(), *clipClock_, pulse_, at,
              static_cast<int>(n));
    });
  else
    regions_.each(timeline_->regions, [&](const AudioRegion& c) {
      if (c.end > position_) c.add(cutLeft_[c.track].data(), cutRight_[c.track].data(), position_, kDeclick);
    });
  const float level = static_cast<float>(entering_) / kDeclick;
  for (int t = 0; t < m_.tracks_; ++t)
    for (int i = 0; i < kDeclick; ++i) {
      const float fade = level * (1.f - static_cast<float>(i + 1) / kDeclick);
      const bool more = tail_ + i < kDeclick;
      const float l = more ? tailLeft_[t][tail_ + i] : 0, r = more ? tailRight_[t][tail_ + i] : 0;
      tailLeft_[t][i] = l + cutLeft_[t][i] * fade;
      tailRight_[t][i] = r + cutRight_[t][i] * fade;
    }
  tail_ = 0;
}

// Instruments, then the fading remains of clips that were cut off.
void Sequencer::engines(std::size_t from, std::size_t to) noexcept {
  m_.renderEngines(from, to);
  if (tail_ == kDeclick) return;
  const int n = std::min(kDeclick - tail_, static_cast<int>(to - from));
  for (int t = 0; t < m_.tracks_; ++t)
    for (int i = 0; i < n; ++i) {
      m_.trackLeft_[t][from + i] += tailLeft_[t][tail_ + i];
      m_.trackRight_[t][from + i] += tailRight_[t][tail_ + i];
    }
  tail_ += n;
}

Sequencer::ClipOut Sequencer::beginClip(int track, std::size_t at, bool midway) noexcept {
  if (!midway || entering_ == kDeclick) return {m_.trackLeft_[track] + at, m_.trackRight_[track] + at};
  enterLeft_.fill(0);
  enterRight_.fill(0);
  return {enterLeft_.data(), enterRight_.data()};
}
void Sequencer::endClip(int track, std::size_t at, int count, bool midway) noexcept {
  if (!midway || entering_ == kDeclick) return;
  for (int i = 0; i < count; ++i) {
    const float fade = std::min(1.f, static_cast<float>(entering_ + i + 1) / kDeclick);
    m_.trackLeft_[track][at + i] += enterLeft_[i] * fade;
    m_.trackRight_[track][at + i] += enterRight_[i] * fade;
  }
}

void Sequencer::finish(int64_t at) noexcept {
  cutClips(at);
  m_.midiOut_.at(std::max(at, m_.midiOut_.at_));
  capture({}, at, true);
  writeUntil_ = 0;
  m_.takeClockStopped(true, at);
  // mix() still needs the last block's automation. Restore it on the next
  // prepare(), or after the effect tail for an offline bounce.
  for (int tr = 0; tr < m_.tracks_; ++tr) release(tr);
  m_.midiOut_.finish();
  leading_ = false;
  status_.countLeft.store(0);
  playing_ = false;
  finished_ = true;
  status_.preview.store(false);
  status_.playing.store(false);
}
void Sequencer::trigger(const Trigger& e) noexcept {
  if (e.note < 0) {
    release(e.track);
    return;
  }
  auto& active = held_[e.track][e.note];
  const auto note = static_cast<uint8_t>(e.note);
  if (e.velocity) {
    if (active >= 0) m_.dispatchTrack(e.track, {0x80, note, 0});
    m_.dispatchTrack(e.track, {0x90, note, static_cast<uint8_t>(e.velocity)});
    active = e.frame;
  } else if (active == e.onset) {
    m_.dispatchTrack(e.track, {0x80, note, 0});
    active = -1;
  }
}

double Sequencer::tempo() const {
  if (clocked_) return 60.0 * kSampleRate / (24.0 * period_);
  if (playing_ || finished_) return timeline_->rows[timeline_->rowIndex(position_)].bpm;
  return m_.clock_.present() && m_.clock_.bpm() > 0 ? m_.clock_.bpm() : 120.;
}
float Sequencer::base(ParamRef ref) const {
  const float val = automated_[ParamStore::index(ref)];
  if (ref.isExpression() && playing_ && !request_.preview && !(sink_.info && sink_.target == ref)) {
    const auto& touch = m_.expression_[ref.scope][ref.index - kExpressionBase];
    if (touch.value && touch.run == run_ && m_.frames_ < touch.until) return static_cast<float>(*touch.value);
  }
  return std::isfinite(val) ? val : m_.liveValue(ref);
}
void Sequencer::invalidateDevice(int scope, int first, int count) noexcept {
  // A new device will publish its defaults. A later command in the same
  // block must never feed an old lane's value to a reused numeric index.
  int kept = 0;
  for (int i = 0; i < activeCount_; ++i) {
    const auto ref = active_[i];
    if (ref.scope == scope && ref.index >= first && ref.index < first + count)
      automated_[ParamStore::index(ref)] = kUnset;
    else
      active_[kept++] = ref;
  }
  activeCount_ = kept;
}
void Sequencer::restore() noexcept {
  for (int i = 0; i < activeCount_; ++i) {
    const auto ref = active_[i];
    automated_[ParamStore::index(ref)] = kUnset;
    if (m_.info(ref)) m_.applyEffective(ref, m_.liveValue(ref));
  }
  activeCount_ = 0;
}
void Sequencer::automate(bool midBlock) noexcept {
  const auto& t = *timeline_;
  automatedAt_ = position_;
  const auto& r = t.rows[t.rowIndex(position_)];
  const bool writing = writeUntil_ > m_.frames_ && sink_.info && m_.info(sink_.target) == sink_.info &&
                       (sink_.pattern < 0 || sink_.pattern == r.pattern);
  if (activeCount_ == 0 && !writing && t.lanes.empty() && t.local[r.pattern].empty()) return;
  const double at = t.rowAt(position_);
  const auto old = active_;
  const int count = activeCount_;
  for (int i = 0; i < count; ++i) automated_[ParamStore::index(old[i])] = kUnset;
  activeCount_ = 0;
  auto collect = [&](const std::vector<PlaybackLane>& lanes, double x) {
    for (const auto& l : lanes) {
      if (m_.info(l.ref) != l.info) continue;  // engine / effect replaced
      const float val = laneValue(l.points, x, kUnset);
      if (!std::isfinite(val)) continue;
      auto& dest = automated_[ParamStore::index(l.ref)];
      if (!std::isfinite(dest)) active_[activeCount_++] = l.ref;
      dest = val;
    }
  };
  collect(t.lanes, at);
  collect(t.local[r.pattern], at - r.first);
  if (writing) {
    auto& dest = automated_[ParamStore::index(sink_.target)];
    if (!std::isfinite(dest)) active_[activeCount_++] = sink_.target;
    dest = writeValue_;
  }
  for (int i = 0; i < count; ++i) {
    const auto ref = old[i];
    if (!std::isfinite(automated_[ParamStore::index(ref)]) && m_.info(ref)) m_.applyEffective(ref, m_.liveValue(ref));
  }
  std::bitset<kMaxTracks> modulated;
  for (int i = 0; i < activeCount_; ++i) {
    auto ref = active_[i];
    m_.applyEffective(ref, base(ref));
    if (midBlock && ref.scope < kMaxTracks)
      for (int16_t target : m_.modApplied_[ref.scope])
        if (target == ref.index) modulated.set(ref.scope);
  }
  if (modulated.any())
    for (int track = 0; track < m_.tracks_; ++track)
      if (modulated[static_cast<std::size_t>(track)]) m_.modulate(track);
}
// A value written on a row belongs to the notes on that row, so bring the
// lanes to the exact frame of a row or note instead of the next audio block.
void Sequencer::reachRow() noexcept {
  const auto& t = *timeline_;
  if (automatedAt_ == position_) return;
  const auto& row = t.rows[t.rowIndex(position_)];
  if (t.lanes.empty() && t.local[row.pattern].empty()) return;
  if (row.frame == position_ || (event_ < t.events.size() && t.events[event_].frame <= position_)) automate(true);
}
void Sequencer::prepareOutput() noexcept {
  if (!m_.midiOut_.active()) return;
  m_.midiOut_.prepare(m_, playing_ && !leading_, request_.preview, clocked_, run_,
                      playing_ ? timeline_->tickAt(position_) : 0.);
}
void Sequencer::prepare() noexcept {
  if (clocked_ && !m_.clock_.present()) {
    clockStop();
    status_.clockLost.store(true);
  }
  if (finished_ && !request_.holdEnd) stop();
  if (playing_ && !leading_) automate();
  prepareOutput();
}
// Deliver downbeats on the exact frame, including the final boundary of a
// one-shot song. Never arm a new take on that final boundary.
void Sequencer::pulses(std::size_t from, std::size_t count) noexcept {
  if (request_.preview) return;
  const auto& t = *timeline_;
  m_.midiOut_.pulse(t, position_, static_cast<int64_t>(count));
  const auto until = position_ + static_cast<int64_t>(count);
  const bool ending = request_.mode == LoopMode::Once && until == end_;
  while (nextPulseFrame_ < until || (ending && nextPulseFrame_ == until)) {
    if (static_cast<double>(nextPulse_) > t.ticks() + 1e-8) break;
    const bool final = nextPulseFrame_ == until;
    const auto at = m_.frames_ + static_cast<int64_t>(from) + nextPulseFrame_ - position_;
    const int ticksPerBar = t.beatsPerBar * 24;
    if (!final && !request_.holdEnd) m_.beatGuide_.pulse(at, nextPulse_, t.beatsPerBar, false, token_ || m_.take_);
    if (!final && nextPulse_ % ticksPerBar == 0) m_.downbeat(static_cast<int>(nextPulse_ / ticksPerBar));
    if (m_.take_ && (!final || m_.capturing()))
      m_.takeTick(at, nextPulse_, true, t.rows[t.rowIndex(nextPulseFrame_)].bpm);
    nextPulseFrame_ = t.frameAtTick(static_cast<double>(++nextPulse_));
  }
}

// Count at the destination tempo without advancing the arrangement. Round
// each tick from the same anchor so odd tempi can't accumulate a frame error.
// If the cursor is inside a beat the count is in phase with that beat.
std::size_t Sequencer::countIn(std::size_t from, std::size_t to) noexcept {
  const auto stop = std::min(m_.frames_ + static_cast<int64_t>(to), countEnd_);
  const auto end = static_cast<std::size_t>(stop - m_.frames_);
  while (countNext_ < stop) {
    m_.beatGuide_.pulse(countNext_, countTick_, timeline_->beatsPerBar, true, true);
    countNext_ = countEnd_ + std::llround((static_cast<double>(++countTick_) - countAnchor_) * countPeriod_);
  }
  if (end > from) engines(from, end);
  if (stop == countEnd_) {
    leading_ = false;
    status_.countLeft.store(0);
    m_.midiOut_.at(stop);
    automate();
    prepareOutput();
  } else {
    const auto ticks = static_cast<double>(countEnd_ - stop) / countPeriod_;
    status_.countLeft.store(std::max(1, static_cast<int>(std::ceil(ticks / 24. - 1e-8))));
  }
  return end;
}

void Sequencer::render(std::size_t from, std::size_t to) noexcept {
  if (leading_) {
    from = countIn(from, to);
    if (from >= to) return;
  }
  m_.midiOut_.at(m_.frames_ + static_cast<int64_t>(from));
  // Start after destination automation is in place. An internal start may
  // have been followed by a MIDI Continue seek before processing any samples.
  if (clocked_) {
    if (pendingChase_ && from < to) chaseNotes();
    renderClocked(from, to);
    return;
  }
  while (playing_ && from < to) {
    const auto& t = *timeline_;
    reachRow();
    if (pendingChase_) chaseNotes();
    while (event_ < t.events.size() && t.events[event_].frame <= position_) trigger(t.events[event_++]);
    auto next = end_;
    if (event_ < t.events.size()) next = std::min(next, t.events[event_].frame);
    const int row = t.rowIndex(position_);
    if (!t.lanes.empty() || !t.local[t.rows[row].pattern].empty()) next = std::min(next, t.rows[row + 1].frame);
    const auto n = std::min(to - from, static_cast<std::size_t>(next - position_));
    pulses(from, n);
    engines(from, from + n);
    const auto edge = position_ + static_cast<int64_t>(n);
    regions_.render(
        t.regions, [edge](const AudioRegion& c) { return c.start < edge; },
        [&](const AudioRegion& c) {
          if (c.end > position_) {
            const bool midway = c.start < entered_;
            const auto out = beginClip(c.track, from, midway);
            c.add(out.left, out.right, position_, static_cast<int>(n));
            endClip(c.track, from, static_cast<int>(n), midway);
          }
          return c.end > edge;
        });
    entering_ = std::min(kDeclick, entering_ + static_cast<int>(n));
    from += n;
    position_ += static_cast<int64_t>(n);
    m_.midiOut_.at(m_.frames_ + static_cast<int64_t>(from));
    if (position_ == end_) {
      if (request_.mode == LoopMode::Once ||
          (request_.cycles > 0 && status_.loops.load() + 1 >= static_cast<uint64_t>(request_.cycles)))
        finish(m_.frames_ + static_cast<int64_t>(from));
      else {
        for (int tr = 0; tr < m_.tracks_; ++tr) release(tr);
        cutClips(m_.frames_ + static_cast<int64_t>(from));
        seek(first_);
        status_.loops.fetch_add(1);
        automate();
        prepareOutput();
        pendingChase_ = true;
      }
    }
  }
  if (from < to) engines(from, to);
}
void Sequencer::update() noexcept {
  if (!playing_) return;
  const auto global = timeline_->rowIndex(position_);
  const auto& row = timeline_->rows[global];
  status_.global.store(global);
  status_.frame.store(position_);
  const double at = timeline_->rowAt(position_);
  status_.position.store(at);
  status_.elapsedRows.store(at +
                            static_cast<double>(status_.loops.load()) * (endRow_ - firstRow_));
  status_.row.store(row.row);
  status_.order.store(row.order);
  status_.repeat.store(row.repeat);
  status_.pattern.store(row.pattern);
  status_.bpm.store(tempo());
  status_.playing.store(true);
}
bool Sequencer::writeControl(const MidiMessage& msg, int64_t frame, ParamRef ref, float value) noexcept {
  if (!token_ || !sink_.info || sink_.target != ref || m_.info(ref) != sink_.info) return false;
  // An armed knob is reserved. Ignore it on other patterns and during previews.
  if (!playing_ || leading_ || request_.preview) return true;
  const auto& r = timeline_->rows[timeline_->rowIndex(position_)];
  if (sink_.pattern >= 0 && sink_.pattern != r.pattern) return true;
  InputEcho event{msg, timeline_->rowAt(position_), frame, status_.loops.load(), true, token_};
  event.control = clampValue(*sink_.info, value);
  event.patternStart = r.first;
  event.run = run_;
  if (!input_.push(event)) status_.droppedInput.fetch_add(1);

  // Bridge the control thread's redraw and publication interval. Do not publish
  // these transient values to the base store or recording would alter the mix.
  writeValue_ = event.control;
  writeUntil_ = frame + kSampleRate / 10;
  auto& dest = automated_[ParamStore::index(ref)];
  if (!std::isfinite(dest)) {
    // At most 64 song lanes, 64 local lanes and one write control can be active.
    // A second arm queued during this block takes effect at the next prepare.
    if (activeCount_ == static_cast<int>(active_.size())) return true;
    active_[activeCount_++] = ref;
  }
  dest = writeValue_;
  m_.applyEffective(ref, writeValue_);
  return true;
}

void Sequencer::capture(const MidiMessage& msg, int64_t frame, bool stopping) noexcept {
  if (leading_ || !token_ || (sink_.info && !stopping)) return;
  InputEcho event{msg, playing_ ? timeline_->rowAt(position_) : 0, frame, status_.loops.load(), playing_, token_};
  if (playing_) {
    event.first = firstRow_;
    event.end = endRow_;
    event.looping = request_.mode != LoopMode::Once;
    event.run = run_;
    event.preview = request_.preview;
    event.stopping = stopping;
    if (stopping) status_.elapsedRows.store(event.elapsed());
  }
  if (!input_.push(event)) status_.droppedInput.fetch_add(1);
}
}  // namespace ion
