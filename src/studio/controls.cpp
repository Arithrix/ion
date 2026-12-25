#include "studio/controls.h"

#include "project/session.h"

namespace ion {
bool routedControl(ParamRef ref) {
  switch (ref.index) {
    case kPan:
    case kMute:
      return ref.scope != kMasterScope;
    case kOutput:
      return ref.scope < kMaxTracks;
    case kSolo:
    case kSendA:
    case kSendPre:
      return canSolo(ref.scope);
    case kSendB:
      return canSolo(ref.scope) || ref.scope == kDelayScope;
    case kLimitCeiling:
    case kLimitRelease:
      return ref.scope == kMasterScope;
    default:
      return true;
  }
}

std::vector<ParamRef> controlCatalog(const Session& session) {
  std::vector<ParamRef> result;
  result.reserve(1024);
  for (int i = 0; i < kScopeCount; i = nextScope(i, session.trackCount()))
    for (int j = 0; j < ParamStore::kPerScope; ++j) {
      ParamRef ref{static_cast<uint16_t>(i), static_cast<uint16_t>(j)};
      if (routedControl(ref) && session.paramInfo(ref)) result.push_back(ref);
    }
  return result;
}

std::optional<ParamRef> findControl(const Session& session, const std::string& key) {
  auto ref = session.parseParamKey(key);
  if (ref && routedControl(*ref) && session.paramInfo(*ref) && session.paramKey(*ref) == key) return ref;
  return std::nullopt;
}
}  // namespace ion
