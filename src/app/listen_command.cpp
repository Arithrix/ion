#include "app/listen_command.h"

#include <cmath>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>

#include "engine/drum/drum_engine.h"
#include "project/session.h"
#include "studio/bounce.h"
#include "studio/listen.h"

namespace ion {
namespace {
using json = nlohmann::json;
void require(bool ok, const std::string& message) {
  if (!ok) throw std::invalid_argument(message);
}
int whole(const std::string& text, const std::string& what) {
  std::size_t used = 0;
  int n = 0;
  try {
    n = std::stoi(text, &used);
  } catch (const std::exception&) {
    used = 0;
  }
  require(used && used == text.size(), "expected a whole number for " + what);
  return n;
}
double round1(double v) {
  return std::round(v * 10) / 10;
}
std::string signedText(double v) {
  char text[24];
  std::snprintf(text, sizeof text, "%+.0f", v);
  return text;
}

struct Heard {
  BounceResult mix;
  std::unique_ptr<Listener> listener;
  ListenReport report;
};
Heard hear(Module& module, Session& s, BounceOptions options, const std::map<int, std::string>& roles) {
  Heard h;
  options.analyze = true;
  const auto timeline = s.timeline(s.song());
  const int end = options.end ? std::min(options.end, timeline->count()) : timeline->count();
  require(options.from >= 0 && options.from < end, "The song has no rows there");
  const int64_t frames = timeline->frameAt(end) - timeline->frameAt(options.from) + std::llround(options.tail * kSampleRate);
  h.listener = std::make_unique<Listener>(frames);
  options.tap = [&](int scope, const float* stereo, std::size_t n) { h.listener->take(scope, stereo, n); };
  h.mix = bounce(module, s, options);
  h.listener->finish();
  h.report = describeMix(s, *h.listener, h.mix, roles);
  return h;
}

// The mix alone, without what every track does in it.
BounceResult measure(Module& module, Session& s, BounceOptions options) {
  options.analyze = true;
  return bounce(module, s, options);
}
// The loudest part of what was heard, half a minute or so, where the limiter works hardest.
BounceOptions loudest(const Session& s, const Heard& h, BounceOptions options) {
  const auto timeline = s.timeline(s.song());
  const auto* best = &h.report.sections.front();
  for (const auto& x : h.report.sections)
    if (x.seconds >= 4 && (best->seconds < 4 || x.lufs > best->lufs)) best = &x;
  options.from = best->row;
  options.end = best->row + best->rows;
  const int64_t most = 30 * static_cast<int64_t>(kSampleRate);
  while (options.end - options.from > 16 && timeline->frameAt(options.end) - timeline->frameAt(options.from) > most) options.end -= 16;
  options.tail = 0;
  return options;
}

json describe(const Session& s, const Heard& h, const std::string& picture) {
  const auto& r = h.report;
  const auto db = [](float linear) { return linear > 0 ? json(round1(20 * std::log10(static_cast<double>(linear)))) : json(nullptr); };
  json bands = json::object();
  for (std::size_t b = 0; b < kListenBands; ++b)
    if (h.mix.samplePeak > 0) bands[std::to_string(static_cast<int>(kListenEdges[b])) + "-" + std::to_string(static_cast<int>(kListenEdges[b + 1])) + " Hz"] =
        signedText(r.bands[b]) + " dB, records " + signedText(r.typical[b]) + (r.width[b] > 0.1f ? ", side " + std::to_string(std::lround(r.width[b] * 100)) + "%" : "");
  json out = {{"project", s.name()},
              {"mix",
               {{"lufs", round1(h.mix.integrated)},
                {"true_peak_db", db(h.mix.truePeak)},
                {"range_lu", h.mix.range >= 0 ? json(round1(h.mix.range)) : json(nullptr)},
                {"limiter_db", round1(h.mix.reduction)},
                {"bands", std::move(bands)}}},
              {"notes", r.notes}};
  auto sections = json::array();
  const int bar = std::max(1, s.song().rowsPerBeat * s.song().beatsPerBar);
  const auto name = [&](int t) {
    const auto& n = s.song().names[static_cast<std::size_t>(t)];
    return n.empty() ? "Track " + std::to_string(t + 1) : n;
  };
  for (const auto& x : r.sections) {
    std::string tracks;
    for (const auto& [t, level] : x.tracks) tracks += (tracks.empty() ? "" : ", ") + name(t) + " " + signedText(level);
    sections.push_back({{"name", x.name},
                        {"row", x.row},
                        {"bars", round1(static_cast<double>(x.rows) / bar)},
                        {"seconds", round1(x.seconds)},
                        {"lufs", round1(x.lufs)},
                        {"bright_hz", std::lround(x.brightHz)},
                        {"tracks", tracks}});
  }
  out["sections"] = std::move(sections);
  auto tracks = json::array();
  for (const auto& t : r.tracks) {
    json row = {{"track", t.track + 1}, {"name", t.name}, {"role", t.role}, {"fader", round1(t.fader)}};
    if (t.lufs <= -100)
      row["silent"] = true;
    else {
      row["lufs"] = round1(t.lufs);
      row["beside_mix"] = round1(t.beside);
      row["peak_db"] = round1(t.peakDb);
      row["plays"] = std::to_string(std::lround(t.plays * 100)) + "%";
      row["clear"] = std::to_string(std::lround(t.audible * 100)) + "%";
      if (t.width > 0.02f) row["side"] = std::to_string(std::lround(t.width * 100)) + "%";
      std::string main;
      std::vector<int> order(kListenBands);
      for (int b = 0; b < kListenBands; ++b) order[static_cast<std::size_t>(b)] = b;
      std::sort(order.begin(), order.end(), [&](int a, int b) { return t.bands[static_cast<std::size_t>(a)] > t.bands[static_cast<std::size_t>(b)]; });
      for (int i = 0; i < 3; ++i)
        if (const float share = t.bands[static_cast<std::size_t>(order[static_cast<std::size_t>(i)])]; share > 0.1f)
          main += (main.empty() ? "" : ", ") + listenBand(order[static_cast<std::size_t>(i)]) + " " + std::to_string(std::lround(share * 100)) + "%";
      row["energy"] = main;
      auto covered = json::array();
      for (const auto& c : t.covered)
        covered.push_back(listenBand(c.band) + (c.by >= 0 ? " by " + name(c.by) : "") + " " + signedText(c.db) + " dB");
      if (!covered.empty()) row["covered"] = std::move(covered);
    }
    tracks.push_back(std::move(row));
  }
  out["tracks"] = std::move(tracks);
  auto clashes = json::array();
  for (const auto& c : r.clashes)
    clashes.push_back(name(c.a) + " and " + name(c.b) + ", " + listenBand(c.band) + ", " + std::to_string(std::lround(c.share * 100)) + "% of the time");
  out["low_end_clashes"] = std::move(clashes);
  if (!picture.empty()) out["picture"] = picture;
  return out;
}
}  // namespace

json listenCommand(Module& module, Session& s, const std::vector<std::string>& args, bool balance, bool dry) {
  BounceOptions options;
  options.tail = 2;
  std::map<int, std::string> roles;
  std::string picture;
  std::optional<double> loud;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const auto& key = args[i];
    require(i + 1 < args.size(), "missing value after " + key);
    const auto& value = args[++i];
    if (key == "--from")
      options.from = whole(value, key);
    else if (key == "--end")
      options.end = whole(value, key);
    else if (key == "--picture" && !balance)
      picture = std::filesystem::absolute(expandHome(value)).string();
    else if (key == "--loud" && balance) {
      loud = std::strtod(value.c_str(), nullptr);
      require(*loud >= -40 && *loud <= -6, "--loud takes a loudness from -40 to -6 LUFS; -14 is about as loud as streaming plays");
    } else if (key == "--role") {
      const auto eq = value.find('=');
      const auto known = listenRoles();
      std::string names;
      for (const auto n : known) names += (names.empty() ? "" : ", ") + std::string(n);
      require(eq != std::string::npos && std::find(known.begin(), known.end(), value.substr(eq + 1)) != known.end(),
              "--role takes TRACK=ROLE, with one of " + names);
      const int track = whole(value.substr(0, eq), key);
      require(track >= 1 && track <= s.trackCount(), "--role: there is no track " + std::to_string(track));
      roles[track - 1] = value.substr(eq + 1);
    } else
      throw std::invalid_argument("unknown option " + key);
  }
  auto heard = hear(module, s, options, roles);
  if (!balance) {
    if (!picture.empty()) drawMix(picture, s, *heard.listener, heard.report);
    return describe(s, heard, picture);
  }

  auto params = json::object();
  auto kits = json::array();
  const auto pads = balancePads(s);
  for (const auto& p : pads) {
    const auto ref = engineParamRef(p.track, DrumEngine::param(p.pad, DrumEngine::kLevel));
    s.setParam(ref, p.to);
    params[s.paramKey(ref)] = round1(p.to);
    kits.push_back({{"track", p.track + 1}, {"pad", s.padName(p.track, p.pad)}, {"from", round1(p.from)}, {"to", round1(p.to)}});
  }
  if (!pads.empty()) heard = hear(module, s, options, roles);

  std::map<int, float> before;
  for (const auto& t : heard.report.tracks) before[t.track] = t.fader;
  auto faders = balanceFaders(s, heard.report);
  require(!faders.empty(), "No track makes a sound to balance");
  const auto set = [&] {
    for (const auto& [t, value] : faders) s.setParam({static_cast<uint16_t>(t), kFader}, value);
  };
  set();
  // Hear it once more, and bring the loudest peak near −6 dB, before the master's limiter.
  auto mix = measure(module, s, options);
  const ParamRef trim{static_cast<uint16_t>(kMasterScope), kTrim};
  const double peak = 20 * std::log10(std::max(1e-5, static_cast<double>(mix.truePeak))) + mix.reduction - s.param(trim);
  float move = 0;
  if (peak > -3 || peak < -9) {
    float top = kFaderMinDb;
    for (const auto& [t, value] : faders) top = std::max(top, value);
    move = std::min(static_cast<float>(std::round((-6 - peak) * 2) / 2), 6 - top);
  }
  const ParamRef ceiling{static_cast<uint16_t>(kMasterScope), kLimitCeiling};
  if (loud && mix.integrated > -70) {
    // The master's trim brings the finished mix up; its limiter keeps the peaks
    // in, and takes some of that back. How much shows in the loudest part.
    const auto part = loudest(s, heard, options);
    const double quiet = measure(module, s, part).integrated;
    for (auto& [t, value] : faders) value = std::max(value + move, kFaderMinDb + 1);
    set();
    if (s.param(ceiling) > -1) s.setParam(ceiling, -1);
    BounceResult now;
    const double wanted = quiet + *loud - mix.integrated;
    double up = wanted - quiet - static_cast<double>(move);
    for (int pass = 0; pass < 4; ++pass) {
      s.setParam(trim, std::clamp(static_cast<float>(std::round((s.param(trim) + up) * 2) / 2), -24.f, 24.f));
      now = measure(module, s, part);
      const double away = wanted - now.integrated;
      if (std::abs(away) < 0.4) break;
      up = pass ? away * 1.5 : away;
    }
    // The limiter holds the samples; between them the wave goes a little higher.
    if (const double over = 20 * std::log10(std::max(1e-5, static_cast<double>(now.truePeak))) + 1; over > 0)
      s.setParam(ceiling, static_cast<float>(std::floor((s.param(ceiling) - over - 0.1) * 10) / 10));
    mix = measure(module, s, options);
    params["master.limit.ceiling"] = round1(s.param(ceiling));
    params["master.trim"] = round1(s.param(trim));
  } else if (move) {
    for (auto& [t, value] : faders) value = std::max(value + move, kFaderMinDb + 1);
    set();
  }
  auto changes = json::array();
  for (const auto& t : heard.report.tracks) {
    const auto it = faders.find(t.track);
    if (it == faders.end()) continue;
    params["track" + std::to_string(t.track + 1) + ".fader"] = round1(it->second);
    changes.push_back({{"track", t.track + 1}, {"name", t.name}, {"role", t.role}, {"from", round1(before[t.track])}, {"to", round1(it->second)}});
  }
  std::string error;
  if (!dry && !s.save(error)) throw std::runtime_error(error);
  json out = {{"project", s.name()}, {"revision", s.revision()}, {"written", !dry}, {"faders", std::move(changes)}, {"params", std::move(params)}};
  if (loud) {
    out["lufs"] = round1(mix.integrated);
    out["true_peak_db"] = round1(20 * std::log10(std::max(1e-5, static_cast<double>(mix.truePeak))));
    out["limiter_db"] = round1(mix.reduction);
  }
  if (!kits.empty()) out["pads"] = std::move(kits);
  return out;
}
}  // namespace ion
