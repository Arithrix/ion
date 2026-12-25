#include "studio/automation.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

#include "project/session.h"
#include "studio/controls.h"

namespace ion {
void AutomationWrite::arm(Session& s, Module& m, const std::string& target, int pattern) {
  auto ref = findControl(s, target);
  if (!ref) throw std::invalid_argument("Target unavailable · n chooses a control");
  if (pattern < -1 || pattern >= static_cast<int>(s.song().patterns.size()))
    throw std::invalid_argument("No such pattern");
  *this = {};
  key_ = target;
  if (pattern >= 0) pattern_ = s.song().patterns[pattern].id;
  sink_ = {*ref, pattern, s.paramInfo(*ref)};
  generation_ = s.projectGeneration();
  drops_ = m.transport().droppedInput.load();
  token_ = s.captureInput(true, -1, sink_);
}

WriteStatus AutomationWrite::drain(Session& s, Module& m, Shape shape, int divisions, bool finish) {
  WriteStatus status;
  if (!token_) return status;
  if (generation_ != s.projectGeneration()) {
    // Resetting a project invalidates all existing capture tokens.
    *this = {};
    return status;
  }
  const auto ref = findControl(s, key_);
  if (ref != sink_.target || s.paramInfo(sink_.target) != sink_.info ||
      (!pattern_.empty() && s.song().index(pattern_) != sink_.pattern)) {
    token_ = s.captureInput(false);
    status.warning = "CC write stopped · parameter or pattern changed";
    return status;
  }
  if (sink_.info->curve == Curve::Toggle || sink_.info->curve == Curve::Choice) shape = Shape::Hold;
  divisions = std::clamp(divisions, 1, 8);
  const bool song = sink_.pattern < 0;
  const int length = song ? s.song().totalRows() : s.song().patterns[sink_.pattern].rows;
  std::map<double, float> values;
  auto flush = [&] {
    if (values.empty()) return;
    auto next = s.song();
    auto& lanes = song ? next.lanes : next.patterns[sink_.pattern].lanes;
    auto it = std::find_if(lanes.begin(), lanes.end(), [&](const auto& l) { return l.target == key_; });
    if (it == lanes.end()) {
      lanes.push_back({key_, {}});
      it = lanes.end() - 1;
    }
    for (auto [row, value] : values) putPoint(*it, {row, value, shape});
    values.clear();
    s.commitEdit();
    if (!group_) group_ = s.newEditGroup();
    std::string error;
    if (s.setSong(std::move(next), "Record automation · " + key_, error))
      s.commitEdit(group_);
    else {
      status.warning = error;
      finish = true;
    }
  };
  while (auto e = m.popInput()) {
    if (e->token != token_ || !e->playing || e->preview) continue;
    if (e->stopping || e->run != run_) {
      flush();
      group_ = 0;
      run_ = e->run;
    }
    if (e->stopping) continue;  // An armed sink receives only matching controls.
    const auto row = e->row - (song ? 0 : e->patternStart);
    if (row < 0 || row >= length) continue;
    auto at = std::floor(row * divisions) / divisions;
    values[at] = e->control;
    status.row = at;
  }
  flush();
  auto dropped = m.transport().droppedInput.load();
  if (dropped != drops_) {
    status.warning = "Input queue full · missed " + std::to_string(dropped - drops_) + " events";
    drops_ = dropped;
  }
  if (finish) token_ = s.captureInput(false);
  return status;
}
}  // namespace ion
