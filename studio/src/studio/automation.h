#pragma once

#include <optional>
#include <string>

#include "studio/sequencer.h"

namespace ion {
class Session;

struct WriteStatus {
  std::optional<double> row;
  std::string warning;
};

// Records gestures on the control thread. The audio thread supplies the
// mapped value, row and run number together in one timestamped message.
class AutomationWrite {
 public:
  void arm(Session& session, Module& module, const std::string& target, int pattern);
  WriteStatus drain(Session& session, Module& module, Shape shape, int divisions, bool finish = false);
  bool armed() const { return token_ != 0; }
  const std::string& target() const { return key_; }
  const std::string& pattern() const { return pattern_; }

 private:
  std::string key_, pattern_;
  AutomationSink sink_{};
  uint32_t token_ = 0, run_ = 0, drops_ = 0;
  uint64_t group_ = 0, generation_ = 0;
};
}  // namespace ion
