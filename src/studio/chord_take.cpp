#include "studio/chord_take.h"

#include <algorithm>
#include <cmath>

#include "project/session.h"
#include "studio/overdub.h"
#include "studio/pads.h"

namespace ion {
void ChordTake::release() {
  held_.reset();
  pitches_.clear();
  pad_ = -1;
  velocity_ = 0;
}

void ChordTake::arm(Session& s, Module& m, int track, Chord shape, bool pads, const PadLayout* page) {
  const auto& h = s.song().harmony;
  capacity_ = kMaxDraftSlots - static_cast<int>(h.draft.size());
  if (count() >= capacity_) {
    warning_ = "Draft full · remove a slot first";
    return;
  }
  channel_ = s.track(track).channel;
  pads_ = pads;
  shape_ = std::move(shape);
  warning_.clear();
  run_ = 0;
  pedal_ = connected_ = false;
  release();
  dropped_ = m.transport().droppedInput.load();
  s.stopSongPreview();
  token_ = s.captureInput(true, pads ? channel_ : -1);
  if (pads) {
    auto copy = h;
    for (const auto& hit : strikes_) copy.draft.push_back(hit.chord);
    const auto voiced = voiceDraft(copy);
    std::span<const int> previous;
    if (h.smooth && !voiced.empty()) previous = voiced.back().pitches;
    if (page) layout_ = *page;
    bank_ = page ? mappedPads(h, layout_, previous) : makeChordPads(h, shape_, previous);
    s.setChordPads(token_, track, bank_);
  }
}

std::vector<int> ChordTake::monitored() const {
  if (pads_ && bank_.slot(pad_) >= 0) {
    const auto& pad = bank_.keys[bank_.slot(pad_)];
    return {pad.pitches.begin(), pad.pitches.begin() + pad.count};
  }
  auto result = pitches_;
  std::sort(result.begin(), result.end());
  return result;
}

void ChordTake::cancel(Session& s) {
  if (armed()) s.captureInput(false);
  *this = {};
}

void ChordTake::remove(int index) {
  if (!armed() && index >= 0 && index < count()) strikes_.erase(strikes_.begin() + index);
}

std::vector<Chord> ChordTake::slots(bool timed) const {
  std::vector<Chord> result;
  for (const auto& hit : strikes_) {
    auto& slot = result.emplace_back(hit.chord);
    if (timed && hit.playing) {
      // Quantize boundaries instead of individual durations to avoid drift.
      const auto end = hit.next >= 0 ? hit.next : hit.release;
      slot.rows = static_cast<int>(std::clamp(std::round(end) - std::round(hit.start), 1., 512.));
      slot.gate = std::clamp((hit.release - hit.start) / slot.rows, .05, 1.);
    }
  }
  return result;
}

void ChordTake::close(const Harmony& h, double at) {
  if (pitches_.empty()) return;
  if (count() >= capacity_) {
    warning_ = "Draft full · skipped extra input";
    release();
    return;
  }
  try {
    Chord ch;
    if (pads_) {
      if (bank_.mapped)
        ch = layout_[bank_.slot(pad_)].chord.value();
      else {
        ch = shape_;
        ch.degree = padDegree(pad_);
      }
    } else {
      ch = captureChord(h, pitches_);
      ch.rows = shape_.rows;
      ch.gate = shape_.gate;
      ch.play = shape_.play;
    }
    ch.velocity = velocity_;
    if (connected_) strikes_.back().next = start_;
    strikes_.push_back({std::move(ch), run_ != 0, start_, std::max(start_, at), -1});
    connected_ = run_ != 0;
  } catch (const std::invalid_argument& ex) {
    warning_ = ex.what();
    connected_ = false;
  }
  release();
}

void ChordTake::receive(Session& s, const InputEcho& e) {
  if (e.token != token_ || e.preview) return;
  const auto& h = s.song().harmony;
  const auto& msg = e.msg;
  if (!e.stopping && msg.channel() != channel_) return;
  if (e.run != run_) {
    // Include a stopped step that was held when playback started. Its length
    // is the configured step, never the offset into the new transport pass.
    close(h, start_);
    run_ = e.run;
    connected_ = false;
  }
  const auto at = e.elapsed();
  if (e.stopping) {
    close(h, at);
    run_ = 0;
    pedal_ = connected_ = false;
    return;
  }
  if (msg.type() == 0xb0) {
    if (msg.data1 == 120 || msg.data1 == 123) {
      pedal_ = false;
      close(h, at);
    } else if (msg.data1 == 64 && !pedalIsMapped(s, channel_)) {
      pedal_ = msg.data2 >= 64;
      if (!pedal_ && held_.none()) close(h, at);
    }
    return;
  }
  if (msg.type() != 0x80 && msg.type() != 0x90) return;
  const int key = msg.data1;
  if (pads_ && bank_.slot(key) < 0) return;
  if (msg.type() == 0x80 || !msg.data2) {
    held_.reset(key);
    if (held_.none() && !pedal_) close(h, at);
    return;
  }
  // Releasing all physical keys separates chords, even under the pedal. A
  // pad press is already an entire chord, so legato pads are separate steps.
  if (pads_ || held_.none()) close(h, at);
  if (pitches_.empty()) start_ = at;
  if (pads_) pad_ = key;
  held_.set(key);
  velocity_ = std::max(velocity_, static_cast<int>(msg.data2));
  if (std::find(pitches_.begin(), pitches_.end(), key) == pitches_.end()) pitches_.push_back(key);
}

void ChordTake::drain(Session& s, Module& m, bool finish) {
  if (!armed()) return;
  const auto dropped = m.transport().droppedInput.load();
  const bool lost = dropped != dropped_;
  while (auto input = m.popInput())
    if (!lost) receive(s, *input);
  if (lost) {
    release();
    pedal_ = connected_ = false;
    warning_ = "MIDI overflow · dropped incomplete input · check this take";
    dropped_ = dropped;
  }
  if (finish) {
    const auto& tr = m.transport();
    close(s.song().harmony, run_ && tr.run.load() == run_ ? tr.elapsedRows.load() : start_);
    pedal_ = connected_ = false;
    token_ = s.captureInput(false);
  }
}
}  // namespace ion
