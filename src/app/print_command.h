#pragma once

#include <optional>
#include <string>
#include <vector>

#include "studio/print.h"

namespace ion {
struct PrintRequest {
  PrintSource source;
  PrintTarget target;
  std::optional<std::string> edit, proposal, version, revision;
};
PrintRequest readPrintRequest(const std::vector<std::string>& args);
nlohmann::json printCommand(Module& module, Session& session, PrintRequest request, const std::string& revision,
                            bool dry);
}  // namespace ion
