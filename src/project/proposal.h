#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace ion {
class Session;

// A proposal is independent of project.json and of a player's recovery file.
// Immutable packets are named by content. Archive and restore only move them.
struct ProposalInfo {
  std::string id, project, title, message, revision, createdAt;
  bool archived = false;
  std::string error;  // A corrupt listing mustn't hide other available work.
};
struct Proposal {
  ProposalInfo info;
  std::string body;  // Three lines of compact JSON: edit request, base and candidate.
  std::string_view edit() const;
  std::string_view base() const;
  std::string_view proposed() const;
};
struct ProposalSubmission {
  ProposalInfo info;
  bool created = false;
};

std::filesystem::path proposalDirectory(const Session& s, bool archived = false);
std::vector<ProposalInfo> listProposals(const Session& s, bool archived = false);
Proposal readProposal(const Session& s, const std::string& id);
nlohmann::json proposalSummary(const ProposalInfo& info);
// Call from an isolated agent session after validating the entire edit.
ProposalSubmission submitProposal(const Session& s, const nlohmann::json& before, const nlohmann::json& request,
                                  const std::string& title, const std::string& message, bool dryRun = false);
void archiveProposal(const Session& s, const std::string& id, bool archive = true);
namespace detail {
// Caller holds ProjectGuard. Repeat a full byte check at acceptance.
void checkProposalLocked(const Session& s, const Proposal& proposal);
void moveProposalLocked(const Session& s, const std::string& id, bool archive);
}  // namespace detail
}  // namespace ion
