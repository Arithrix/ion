#include "project/pass_files.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "engine/engine.h"
#include "library/recording.h"
#include "library/sample_loader.h"
#include "project/document.h"

namespace ion {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

void check(bool ok, const char* message) {
  if (!ok) throw std::invalid_argument(message);
}
int value(const json& obj, const char* field) {
  const auto& v = obj.at(field);
  check(v.is_number_integer() && v.get<double>() >= 0 && v.get<double>() <= kMaxPassSeconds * kSampleRate,
        "Invalid pass metadata");
  return v.get<int>();
}
}  // namespace

json passMetadata(const PassSet& s) {
  validatePasses(s);
  return {{"version", 1},
          {"pattern", s.pattern},
          {"row", s.first},
          {"track", s.track + 1},
          {"rows", s.rows},
          {"count", s.count},
          {"frames_per_pass", s.framesPerPass}};
}

PassSet readPassSet(const fs::path& recordings, const std::string& relative) {
  fs::path local(relative);
  check(!recordings.empty() && !local.filename().empty() && local.extension() == ".wav" &&
            relative == ("recordings/" + local.filename().string()) && relative.find('\0') == std::string::npos,
        "Use a loop recording returned by takes");
  const auto file = recordings / local.filename();
  const auto side = sidecarPath(file);
  check(fs::is_directory(fs::symlink_status(recordings)) && fs::is_regular_file(fs::symlink_status(file)) &&
            fs::is_regular_file(fs::symlink_status(side)),
        "Missing local take WAV or recording metadata");
  const auto bytes = fs::file_size(side);
  check(bytes > 0 && bytes <= 2 * 1024 * 1024, "Invalid take sidecar size");
  std::string content(static_cast<size_t>(bytes), '\0');
  std::ifstream input(side, std::ios::binary);
  check(static_cast<bool>(input.read(content.data(), static_cast<std::streamsize>(bytes))),
        "Cannot read take metadata");
  auto doc = parseDocument(content);
  check(doc.contains("passes") && value(doc, "ion_recording") == 1 && value(doc, "sample_rate") == kSampleRate,
        "Expected an Ion Studio loop recording");
  const auto& j = doc.at("passes");
  check(value(j, "version") == 1, "Unknown take format");
  PassSet s{
      relative,          j.at("pattern").get<std::string>(), value(j, "row"), value(j, "track") - 1, value(j, "rows"),
      value(j, "count"), value(j, "frames_per_pass")};
  validatePasses(s);
  check(s.pattern.size() <= 32 &&
            std::none_of(s.pattern.begin(), s.pattern.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }),
        "Invalid take pattern name");
  // The recorder always writes stereo float32 WAV. A header alone may
  // still claim every frame after an interrupted or truncated copy.
  check(fs::file_size(file) >= 44 + static_cast<std::uintmax_t>(s.framesPerPass * s.count) * 8,
        "Incomplete take audio");
  auto audio = probeAudioFile(file);
  check(audio.ok && audio.rate == kSampleRate && audio.channels == 2 && std::isfinite(audio.seconds) &&
            std::abs(audio.seconds * kSampleRate - static_cast<double>(s.framesPerPass * s.count)) < .5 &&
            value(doc, "frames") == s.framesPerPass * s.count,
        "Take audio does not match the recorded grid");
  return s;
}

std::vector<PassSet> listPassSets(const fs::path& recordings, int limit) {
  std::vector<PassSet> result;
  std::error_code ec;
  if (recordings.empty() || !fs::is_directory(fs::symlink_status(recordings, ec))) return result;
  std::vector<std::pair<fs::file_time_type, std::string>> files;
  for (fs::directory_iterator it(recordings, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code err;
    const auto& file = *it;
    if (file.path().extension() != ".wav" || !fs::is_regular_file(file.symlink_status(err))) continue;
    auto time = file.last_write_time(err);
    if (!err) files.emplace_back(time, "recordings/" + file.path().filename().string());
  }
  std::sort(files.begin(), files.end(), std::greater<>());
  for (const auto& [time, file] : files) {
    if (static_cast<int>(result.size()) >= limit) break;
    try {
      result.push_back(readPassSet(recordings, file));
    } catch (const std::exception&) {
      // A normal one-shot capture or damaged sidecar never prevents
      // reopening other passes. Direct reads report the specific error.
    }
  }
  return result;
}
}  // namespace ion
