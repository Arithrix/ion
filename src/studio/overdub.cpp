#include "studio/overdub.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "project/session.h"
#include "studio/expression.h"

namespace ion {
namespace {
bool mapped(const Session& s, int ch, int cc) {
  for (const auto& entry : s.ccMappings()) {
    const auto& map = entry.mapping;
    if (map.cc == cc && (map.channel == kAnyChannel || map.channel == ch) && s.paramInfo(map.target)) return true;
  }
  return false;
}

int locate(const Song& song, int& row) {
  for (int i = 0; i < static_cast<int>(song.order.size()); ++i) {
    const auto& o = song.order[i];
    const int length = song.patterns[song.index(o.pattern)].rows;
    if (row < length * o.repeat) {
      row %= length;
      return i;
    }
    row -= length * o.repeat;
  }
  return -1;
}

// Round in musical time inside the actual repeat. A late note on the last row
// belongs to the next pass when looping, but remains in range for one-shot.
double placed(const InputEcho& e, bool quantize) {
  if (!quantize) return e.row;
  auto row = std::round(e.row);
  if (row >= e.end) row = e.looping ? e.first : e.end - 1;
  return std::max(static_cast<double>(e.first), row);
}
}  // namespace

bool pedalIsMapped(const Session& s, int ch) {
  return mapped(s, ch, 64);
}

void Overdub::arm(Session& s, Module& m) {
  *this = {};
  dropped_ = m.transport().droppedInput.load();
  token_ = s.captureInput(true);
}

std::string Overdub::drain(Session& s, Module& m, CaptureTarget& target, bool finish) {
  std::string warning;
  std::optional<Song> batch;
  auto edit = [&]() -> Song& {
    if (!batch) batch = s.song();
    return *batch;
  };
  auto flush = [&] {
    if (!batch) return;
    s.commitEdit();
    if (!group_) group_ = s.newEditGroup();
    std::string error;
    if (s.setSong(std::move(*batch), run_ ? "MIDI · overdub" : "MIDI · step", error))
      s.commitEdit(group_);
    else
      warning = error;
    batch.reset();
  };
  auto close = [&](double at, auto applies) {
    std::erase_if(held_, [&](const Held& h) {
      if (!applies(h)) return false;
      const int index = s.song().index(h.pattern);
      if (index < 0) return true;
      auto& notes = edit().patterns[index].notes;
      // A manual edit or undo while the key was held owns that cell now.
      auto it = std::find(notes.begin(), notes.end(), h.note);
      if (it != notes.end()) it->gate = std::clamp(at - h.start, .001, 512.);
      return true;
    });
  };
  auto closeAll = [&](double at) { close(at, [](const Held&) { return true; }); };
  auto endGroup = [&] {
    flush();
    group_ = 0;
    held_.clear();
    stepHeld_.clear();
    gestures_ = {};
  };
  auto advance = [&] {
    endGroup();
    const auto& song = s.song();
    const auto& pattern = song.patterns[song.index(song.order[target.order].pattern)];
    target.row = std::min(target.row + target.step, pattern.rows - 1);
  };
  auto gesture = [&](const InputEcho& e, const Expression& input) {
    if (!e.playing || target.expression == ExpressionCapture::Off) return;
    const auto ch = e.msg.channel();
    if (input.param == kMidiWheel && mapped(s, ch, 1)) return;
    int row = static_cast<int>(e.row);
    const auto order = locate(s.song(), row);
    if (order < 0) {
      warning = "Expression position no longer exists · arrangement changed";
      return;
    }
    const bool global = target.expression == ExpressionCapture::Song;
    const auto& id = s.song().order[order].pattern;
    const auto index = s.song().index(id);
    const auto length = global ? s.song().totalRows() : s.song().patterns[index].rows;
    const auto local = row + (e.row - std::floor(e.row));
    // Up to 32 points a row. Note quantization never snaps gestures to
    // whole rows. New input in the same slice overwrites that slice only.
    const double at = std::floor((global ? e.row : local) * kGestureDivisions) / kGestureDivisions;
    for (int t = 0; t < s.trackCount(); ++t) {
      if ((!target.allChannels && t != target.track) || s.track(t).channel != ch) continue;
      const auto key = s.paramKey(expressionRef(t, input.param));
      auto& lanes = global ? edit().lanes : edit().patterns[index].lanes;
      auto lane = std::find_if(lanes.begin(), lanes.end(), [&](const Lane& l) { return l.target == key; });
      if (lane == lanes.end()) {
        if (lanes.size() >= kMaxLanes) {
          warning = "No free automation lane · skipped " + key;
          continue;
        }
        lanes.push_back({key, {}});
        lane = lanes.end() - 1;
      } else if (!lane->enabled) {
        warning = "Skipped bypassed lane · " + key;
        continue;
      }
      auto& points = lane->points;
      auto it = std::lower_bound(points.begin(), points.end(), at, [](const Point& p, double x) { return p.row < x; });
      if ((it == points.end() || it->row != at) && points.size() >= expressionCapacity(length)) {
        warning = "Lane full · skipped " + key;
        continue;
      }
      auto& last = gestures_[t][input.param];
      const auto scope = global ? std::string{} : id;
      // Connect nearby samples of a continuous movement. A long pause
      // holds the last value. Never reshape the user's earlier curve.
      if (it != points.begin() && last.pattern == scope && at > last.at && at - last.at <= .25) {
        auto& prev = *(it - 1);
        if (prev.row == last.at && prev.value == last.value && prev.shape == Shape::Hold) prev.shape = Shape::Linear;
      }
      last = {scope, at, static_cast<float>(input.value)};
      putPoint(*lane, {at, last.value, Shape::Hold});
    }
  };
  while (auto next = m.popInput()) {
    const auto& e = *next;
    if (e.token != token_ || e.preview) continue;
    if (e.run != run_) {
      endGroup();
      run_ = e.run;
    }
    if (e.stopping) {
      closeAll(e.elapsed());
      endGroup();
      run_ = 0;
      continue;
    }
    const auto& msg = e.msg;
    if (auto input = expressionEvent(msg)) {
      gesture(e, *input);
      continue;
    }
    const int ch = msg.channel();
    const int key = ch * 128 + msg.data1;
    if (msg.type() == 0xb0) {
      const bool off = msg.data1 == 120 || msg.data1 == 123;
      if (off || (msg.data1 == 64 && !pedalIsMapped(s, ch))) {
        pedals_[ch] = !off && msg.data2 >= 64;
        if (!pedals_[ch]) close(e.elapsed(), [&](const Held& h) { return h.channel() == ch && (off || h.pedal); });
        if (off && !stepHeld_.empty()) {
          std::erase_if(stepHeld_, [&](int k) { return k / 128 == ch; });
          if (stepHeld_.empty()) advance();
        }
      }
      continue;
    }
    if (msg.type() != 0x80 && msg.type() != 0x90) continue;
    if (msg.type() == 0x80 || !msg.data2) {
      if (stepHeld_.erase(key) && stepHeld_.empty()) advance();
      if (pedals_[ch]) {
        for (auto& held : held_)
          if (held.key == key) held.pedal = true;
      } else
        close(e.elapsed(), [&](const Held& h) { return h.key == key; });
      continue;
    }
    close(e.elapsed(), [&](const Held& h) { return h.key == key; });
    const auto& song = s.song();
    int order = target.order;
    int row = target.row;
    double delay = 0;
    if (e.playing) {
      double position = placed(e, target.quantize);
      row = static_cast<int>(position);
      delay = position - row;
      order = locate(song, row);
      if (order < 0) {
        warning = "Capture position no longer exists · arrangement changed";
        continue;
      }
    }
    const auto& entry = song.order[order];
    int pitch = msg.data1 - entry.transpose;
    for (int track = 0; track < s.trackCount(); ++track) {
      if ((!target.allChannels && track != target.track) || s.track(track).channel != ch) continue;
      if (pitch < 0 || pitch > 127) {
        warning = "Note outside transposed range";
        continue;
      }
      auto& notes = edit().patterns[song.index(entry.pattern)].notes;
      Note attack{row, track, pitch, msg.data2, target.gate, delay};
      auto same = [&](const Note& n) { return n.track == track && n.row == row; };
      auto it = std::find_if(notes.begin(), notes.end(),
                             [&](const Note& n) { return same(n) && n.note == pitch && n.delay == delay; });
      if (it != notes.end())
        *it = attack;
      else {
        if (std::count_if(notes.begin(), notes.end(), same) >= kMaxPoly) {
          warning = "MIDI cell full · skipped extra attack";
          continue;
        }
        notes.push_back(attack);
      }
      if (e.playing)
        held_.push_back({key, entry.pattern, attack, e.elapsed()});
      else
        stepHeld_.insert(key);
    }
  }
  const auto dropped = m.transport().droppedInput.load();
  if (dropped != dropped_) {
    warning = "MIDI capture lost " + std::to_string(dropped - dropped_) + " events · check this pass";
    dropped_ = dropped;
    held_.clear();
    stepHeld_.clear();
    pedals_.fill(false);
    gestures_ = {};
  }
  if (finish) {
    if (run_ && run_ == m.transport().run.load()) closeAll(m.transport().elapsedRows.load());
    endGroup();
    s.captureInput(false);
    token_ = 0;
  }
  flush();
  return warning;
}
}  // namespace ion
