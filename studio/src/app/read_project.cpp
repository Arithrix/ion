#include "app/read_project.h"

#include <charconv>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "project/document.h"
#include "project/session.h"

namespace ion {
namespace {
using nlohmann::json;
using Pointer = json::json_pointer;
void require(bool valid, const std::string& reason) {
  if (!valid) throw std::invalid_argument(reason);
}
int integer(const std::string& text, int first, int max) {
  int value = 0;
  const auto end = text.data() + text.size();
  auto r = std::from_chars(text.data(), end, value);
  require(r.ec == std::errc{} && r.ptr == end && value >= first && value <= max,
          "Expected an integer in " + std::to_string(first) + ".." + std::to_string(max));
  return value;
}

// Estimate a conservative ceiling before serializing a child. Walking stops
// as soon as the child needs a page of its own, even for very large arrays.
bool fits(const json& data, std::size_t& left) {
  auto spend = [&](std::size_t n) {
    if (left < n) return false;
    left -= n;
    return true;
  };
  if (!data.is_structured()) {
    if (data.is_string()) return spend(data.dump().size() + 1);
    return spend(32);
  }
  if (!spend(3) || data.size() > left / 2) return false;
  for (auto it = data.begin(); it != data.end(); ++it) {
    if (data.is_object() && !spend(3 + it.key().size() * 6)) return false;
    if (!fits(*it, left)) return false;
  }
  return true;
}
Pointer anchor(const json& doc, const std::string& pattern, int track) {
  if (pattern.empty() && !track) return Pointer{};
  const bool byTrack = track != 0;
  auto start = Pointer(byTrack ? "/tracks" : "/song/patterns");
  const auto& items = doc.at(start);
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& row = items.at(i);
    if (byTrack ? row.at("track") == track : row.at("id") == pattern) return start / i;
  }
  throw std::invalid_argument(byTrack ? "Track not found" : "Pattern not found: " + pattern);
}
}  // namespace

json readProject(const Session& s, const std::vector<std::string>& args) {
  int offset = 0, limit = 64, track = 0;
  std::string pattern, path, proposal, version;
  bool keys = false;
  std::set<std::string> used;
  const auto revision = s.revision();
  for (std::size_t i = 2; i < args.size(); ++i) {
    const auto& flag = args[i];
    require(used.insert(flag).second, "Duplicate option " + flag);
    if (flag == "--keys") {
      keys = true;
      continue;
    }
    require(++i < args.size(), "Missing value for " + flag);
    const auto& value = args[i];
    if (flag == "--revision")
      require(value == revision, "Revision changed · read the project again");
    else if (flag == "--pattern") {
      require(!value.empty(), "Pattern ID cannot be empty");
      pattern = value;
    } else if (flag == "--track")
      track = integer(value, 1, kTrackCount);
    else if (flag == "--path") {
      require(value.size() <= 1024 && (value.empty() || value.front() == '/'), "Use a JSON Pointer starting with /");
      path = value;
    } else if (flag == "--proposal") {
      require(!value.empty(), "Supply a proposal ID");
      proposal = value;
    } else if (flag == "--version") {
      require(!value.empty(), "Supply a version ID");
      version = value;
    } else if (flag == "--offset")
      offset = integer(value, 0, 2147483647);
    else if (flag == "--limit")
      limit = integer(value, 1, 2048);
    else
      throw std::invalid_argument("Unknown read option " + flag);
  }
  require(!track || pattern.empty(), "Choose either --track or --pattern");
  json document;
  require(proposal.empty() || version.empty(), "Choose a proposal or a version");
  if (!version.empty()) {
    document = parseDocument(readVersion(s, version).document);
  } else if (proposal.empty()) {
    document = parseDocument(s.savedDocument());
  } else {
    const auto view = s.reviewProposal(proposal);
    require(view.ready(), view.error.empty() ? "Proposal overlaps current edits" : view.error);
    document = parseDocument(view.previewDocument(true));
  }
  auto pointer = anchor(document, pattern, track) / Pointer(path);
  const auto& source = document.at(pointer);
  auto output =
      json{{"project", s.name()}, {"revision", revision}, {"path", pointer.to_string()}, {"type", source.type_name()}};
  if (!proposal.empty()) output["proposal_id"] = proposal;
  if (!version.empty()) output["version_id"] = version;
  if (!source.is_structured()) {
    require(offset == 0, "Cannot offset a scalar value");
    output["value"] = source;
    return output;
  }
  const auto total = source.size();
  output["total"] = total;
  output["offset"] = offset;
  output["keys_only"] = keys;
  auto entries = json::array();
  constexpr std::size_t pageBytes = 64 * 1024;
  std::size_t remaining = pageBytes;
  auto it = source.begin();
  // Do not advance any iterator beyond the end for an out-of-range offset.
  const auto first = std::min(total, static_cast<std::size_t>(offset));
  std::advance(it, static_cast<std::ptrdiff_t>(first));
  for (std::size_t i = first; it != source.end() && entries.size() < static_cast<std::size_t>(limit); ++it, ++i) {
    auto child = source.is_array() ? pointer / i : pointer / it.key();
    json entry = {
        {"key", source.is_array() ? json(i) : json(it.key())}, {"path", child.to_string()}, {"type", it->type_name()}};
    auto allowance = pageBytes / 2;
    if (it->is_structured()) entry["count"] = it->size();
    if (it->is_structured() && (keys || !fits(*it, allowance)))
      entry["expand"] = true;
    else
      entry["value"] = *it;
    const auto bytes = entry.dump().size() + 1;
    if (bytes > remaining && !entries.empty()) break;
    remaining -= std::min(bytes, remaining);
    entries.push_back(std::move(entry));
  }
  const auto next = first + entries.size();
  output["next"] = next < total ? json(next) : json(nullptr);
  output["items"] = std::move(entries);
  return output;
}
}  // namespace ion
