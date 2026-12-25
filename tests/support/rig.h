#pragma once
// A Module driven directly, with everything it plays kept in `out`.
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include "engine/module.h"
#include "library/sample_loader.h"
#include "studio/timeline.h"

namespace ion::test {
struct Rig {
  std::unique_ptr<Module> m = std::make_unique<Module>();
  std::vector<float> out;
  void cmd(const Command& c) { REQUIRE(m->pushCommand(c)); }
  void engine(int track, std::unique_ptr<Engine> e) {
    Command c;
    c.type = Command::Type::SetEngine;
    c.track = static_cast<uint16_t>(track);
    c.engine = e.release();
    cmd(c);
  }
  void param(ParamRef ref, float value) {
    Command c;
    c.type = Command::Type::SetParam;
    c.param = ref;
    c.value = value;
    cmd(c);
  }
  void sample(int track, int slot, const Sample* s) {
    Command c;
    c.type = Command::Type::SetSample;
    c.track = static_cast<uint16_t>(track);
    c.slot = static_cast<int8_t>(slot);
    c.sample = s;
    cmd(c);
  }
  void insert(int scope, int slot, EffectType type) {
    Command c;
    c.type = Command::Type::SetInsert;
    c.scope = static_cast<uint16_t>(scope);
    c.slot = static_cast<int8_t>(slot);
    c.effect = createEffect(type).release();
    cmd(c);
  }
  void timeline(std::unique_ptr<Timeline> t) {
    Command c;
    c.type = Command::Type::SetTimeline;
    c.timeline = t.release();
    cmd(c);
  }
  void play(PlayRequest p = {}) {
    Command c;
    c.type = Command::Type::Play;
    c.play = p;
    cmd(c);
  }
  void stop() {
    Command c;
    c.type = Command::Type::Stop;
    cmd(c);
  }
  void run(int frames) {
    float b[2 * kBlockSize];
    while (frames > 0) {
      const int n = std::min(static_cast<int>(kBlockSize), frames);
      m->process(b, static_cast<std::size_t>(n));
      out.insert(out.end(), b, b + 2 * n);
      frames -= n;
      while (auto x = m->popNotification()) {
        delete x->engine;
        delete x->effect;
      }
      m->reclaimTimelines();
    }
  }
  int frames() const { return static_cast<int>(out.size() / 2); }
  float left(int i) const { return out[2 * static_cast<std::size_t>(i)]; }
  float peak(int from, int to) const {
    float p = 0;
    for (int i = from; i < std::min(to, frames()); ++i) p = std::max(p, std::fabs(left(i)));
    return p;
  }
  // The largest jump between neighbouring samples: a click.
  float step(int from, int to) const {
    float p = 0;
    for (int i = from + 1; i < std::min(to, frames()); ++i) p = std::max(p, std::fabs(left(i) - left(i - 1)));
    return p;
  }
};

inline Song emptySong(int rows = 16) {
  Song s;
  s.patterns[0].rows = rows;
  return s;
}
}  // namespace ion::test
