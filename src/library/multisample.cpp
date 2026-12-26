#include "library/multisample.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <tuple>
#include <set>

#include "library/sample_index.h"
#include "library/sample_loader.h"

namespace ion {
namespace fs = std::filesystem;

std::optional<SampleNote> noteInName(const std::string& stem) {
  const auto digit = [](char c) { return c >= '0' && c <= '9'; };
  const auto separator = [](char c) { return c == '_' || c == '-' || c == ' ' || c == '.'; };
  const auto read = [&](std::string_view text) -> std::optional<SampleNote> {
    // Backwards: the octave, maybe below zero, an accidental, the letter.
    std::size_t at = text.size();
    while (at > 0 && digit(text[at - 1])) --at;
    if (at == text.size() || text.size() - at > 1) return {};
    int octave = text[at] - '0';
    if (at > 1 && text[at - 1] == '-' && (std::isalpha(static_cast<unsigned char>(text[at - 2])) || text[at - 2] == '#')) octave = -octave, --at;
    int shift = 0;
    if (at > 1 && (text[at - 1] == '#' || text[at - 1] == 's')) shift = 1, --at;
    else if (at > 1 && text[at - 1] == 'b' && text[at - 2] >= 'A' && text[at - 2] <= 'G') shift = -1, --at;
    if (at == 0) return {};
    const char letter = text[at - 1];
    if (letter < 'A' || letter > 'G') return {};
    --at;
    if (at > 0 && !separator(text[at - 1])) return {};  // "KICK2" isn't K-I-C-K2
    static constexpr int tones[] = {9, 11, 0, 2, 4, 5, 7};
    SampleNote out;
    out.pitch = 24 + 12 * octave + tones[letter - 'A'] + shift;
    while (at > 0 && separator(text[at - 1])) --at;
    out.name = std::string(text.substr(0, at));
    if (out.pitch < 0 || out.pitch > 127) return {};
    return out;
  };
  if (auto found = read(stem)) return found;
  // A take after the note: alphasub_A2_01.
  std::size_t at = stem.size();
  while (at > 0 && digit(stem[at - 1])) --at;
  if (at == stem.size() || at == 0 || !separator(stem[at - 1]) || stem.size() - at > 3) return {};
  auto found = read(std::string_view(stem).substr(0, at - 1));
  if (found) found->take = std::stoi(stem.substr(at));
  return found;
}

Multisample findMultisample(const Paths& paths, const fs::path& where) {
  std::error_code ec;
  const bool folder = fs::is_directory(where, ec);
  const auto wanted = folder ? std::nullopt : noteInName(where.stem().string());
  if (!folder && !wanted) return {};
  std::map<std::string, std::map<int, std::pair<int, fs::path>>> found;  // name, pitch, take
  for (const auto& e : fs::directory_iterator(folder ? where : where.parent_path(), ec)) {
    if (!e.is_regular_file(ec) || !isAudioFile(e.path())) continue;
    const auto note = noteInName(e.path().stem().string());
    if (!note || (wanted && note->name != wanted->name)) continue;
    const auto [it, first] = found[note->name].try_emplace(note->pitch, note->take, e.path());
    if (!first && std::pair(note->take, e.path()) < it->second) it->second = {note->take, e.path()};
  }
  const auto best = std::max_element(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
  if (best == found.end() || best->second.size() < 3) return {};

  Multisample out;
  out.name = best->first.empty() ? (folder ? where : where.parent_path()).filename().string() : best->first;
  std::vector<std::pair<int, fs::path>> notes;
  for (const auto& [pitch, file] : best->second) notes.emplace_back(pitch, file.second);
  constexpr std::size_t kMost = 16;
  const std::size_t count = std::min(kMost, notes.size());
  std::map<fs::path, SampleSound> known;  // what the index has heard
  const std::array only{folder ? where : where.parent_path()};
  for (auto& entry : indexedSamples(paths, only))
    if (entry.sound) known.emplace(entry.path, *entry.sound);
  std::map<int, int> octaves;
  for (std::size_t i = 0; i < count; ++i) {
    const auto& [pitch, file] = notes[i * (notes.size() - 1) / (count - 1)];
    out.zones.push_back({file, pitch});
    std::optional<SampleSound> sound;
    if (const auto it = known.find(file); it != known.end()) sound = it->second;
    else if (std::string error; known.empty() && octaves.empty())  // not in the library: until one tells
      if (const auto sample = SampleLoader::loadNow(file, error)) sound = listenTo(*sample);
    if (sound && sound->note >= 0 && sound->clarity > 0.6f) {
      const double off = static_cast<double>(sound->note) - pitch;
      if (std::abs(off - 12 * std::round(off / 12)) < 0.8) ++octaves[static_cast<int>(std::lround(off / 12))];
    }
  }
  if (!octaves.empty()) {
    const auto shift = std::max_element(octaves.begin(), octaves.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    for (auto& zone : out.zones) zone.root = std::clamp(zone.root + 12 * shift, 0, 127);
  }
  return out;
}

std::vector<MultisampleEntry> listMultisamples(const Paths& paths, std::span<const fs::path> roots) {
  struct Found {
    std::set<int> pitches;
    MultisampleEntry entry;
    int heard = 0;
  };
  std::map<std::pair<fs::path, std::string>, Found> found;
  for (const auto& e : indexedSamples(paths, roots)) {
    const auto note = noteInName(e.path.stem().string());
    if (!note || e.loop) continue;
    auto& f = found[{e.path.parent_path(), note->name}];
    f.pitches.insert(note->pitch);
    if (f.entry.file.empty()) f.entry.file = e.path;
    f.entry.seconds = std::max(f.entry.seconds, e.info.seconds);
    if (e.sound) f.entry.bright += e.sound->brightHz, ++f.heard;
  }
  std::erase_if(found, [](const auto& item) { return item.second.pitches.size() < 3; });
  std::map<fs::path, int> inFolder;
  for (const auto& [where, f] : found) ++inFolder[where.first];
  std::vector<MultisampleEntry> out;
  for (auto& [where, f] : found) {
    f.entry.name = inFolder[where.first] > 1 && !where.second.empty() ? where.second : where.first.filename().string();
    f.entry.notes = static_cast<int>(f.pitches.size());
    f.entry.low = *f.pitches.begin();
    f.entry.high = *f.pitches.rbegin();
    if (f.heard) f.entry.bright /= static_cast<float>(f.heard);
    out.push_back(std::move(f.entry));
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::tie(a.name, a.file) < std::tie(b.name, b.file); });
  return out;
}
}  // namespace ion
