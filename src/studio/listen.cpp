#include "studio/listen.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <stdexcept>

#include "dsp/fft.h"
#include "engine/drum/drum_engine.h"
#include "library/drum_sounds.h"
#include "library/sample_index.h"
#include "project/paths.h"
#include "project/session.h"
#include "studio/bounce.h"
#include "studio/meter.h"
#include "studio/timeline.h"
#include "studio/timing.h"

namespace ion {
namespace {
constexpr double kRate = 48000;

float power(double ms) {
  return ms > 1e-12 ? static_cast<float>(10 * std::log10(ms)) : -120.f;
}
float lufs(double ms) {
  return ms > 1e-12 ? static_cast<float>(-0.691 + 10 * std::log10(ms)) : -120.f;
}

// BS.1770's two filters, as power gain at a frequency.
double kWeight(double hz) {
  const auto z = std::polar(1.0, -2 * std::numbers::pi * hz / kRate);
  const auto response = [&](double b0, double b1, double b2, double a1, double a2) {
    return std::norm((b0 + b1 * z + b2 * z * z) / (1.0 + a1 * z + a2 * z * z));
  };
  return response(1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585) *
         response(1, -2, 1, -1.99004745483398, 0.99007225036621);
}

struct Tables {
  std::array<float, Listener::kSize> hann;
  std::array<int8_t, Listener::kSize / 2 + 1> band;
  std::array<float, Listener::kSize / 2 + 1> weight;
  std::array<int, Listener::kPitches + 1> pitch;  // bins of the picture's rows, 30 Hz–18 kHz
  double scale;
  Tables() {
    double sum = 0;
    for (int i = 0; i < Listener::kSize; ++i) {
      hann[static_cast<std::size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * std::numbers::pi * (i + 0.5) / Listener::kSize));
      sum += hann[static_cast<std::size_t>(i)] * hann[static_cast<std::size_t>(i)];
    }
    scale = 2 / (Listener::kSize * sum);  // both halves of the spectrum
    for (std::size_t k = 0; k < band.size(); ++k) {
      const double hz = static_cast<double>(k) * kRate / Listener::kSize;
      const auto it = std::upper_bound(kListenEdges.begin(), kListenEdges.end(), static_cast<float>(hz));
      band[k] = it == kListenEdges.begin() || it == kListenEdges.end() ? int8_t(-1) : static_cast<int8_t>(it - kListenEdges.begin() - 1);
      weight[k] = static_cast<float>(kWeight(hz));
    }
    for (int p = 0; p <= Listener::kPitches; ++p)
      pitch[static_cast<std::size_t>(p)] = std::max(p == 0 ? 2 : 0, static_cast<int>(std::lround(30 * std::pow(600.0, static_cast<double>(p) / Listener::kPitches) * Listener::kSize / kRate)));
  }
};
const Tables& tables() {
  static const Tables t;
  return t;
}
}  // namespace

std::string listenBand(int b) {
  static constexpr const char* names[] = {"under 60 Hz", "60-120 Hz", "120-250 Hz", "250-500 Hz", "500-1k",
                                          "1-2k",        "2-4k",      "4-8k",       "8-14k",      "over 14k"};
  return names[std::clamp(b, 0, kListenBands - 1)];
}

Listener::Listener(int64_t frames) : frames_(std::max<int64_t>(1, frames)) {
  spectrogram.assign(kColumns, {});
  for (auto& column : spectrogram) column.fill(-120);
}

void Listener::take(int s, const float* stereo, std::size_t frames) {
  auto& feed = feeds_[s];
  if (feed.l.empty()) {  // the first window is centred on the start
    feed.l.assign(kSize - kHop, 0);
    feed.r.assign(kSize - kHop, 0);
  }
  for (std::size_t i = 0; i < frames; ++i) {
    feed.l.push_back(stereo[2 * i]);
    feed.r.push_back(stereo[2 * i + 1]);
    feed.scope.peak = std::max({feed.scope.peak, std::abs(stereo[2 * i]), std::abs(stereo[2 * i + 1])});
  }
  while (feed.l.size() >= kSize) window(s, feed);
}

void Listener::finish() {
  static constexpr std::array<float, 128> silence{};
  for (auto& [s, feed] : feeds_)
    while (feed.scope.loud.size() < static_cast<std::size_t>(frames_ / kHop) + 1) take(s, silence.data(), silence.size() / 2);
}

const Listener::Scope* Listener::scope(int s) const {
  const auto it = feeds_.find(s);
  return it == feeds_.end() ? nullptr : &it->second.scope;
}

void Listener::window(int s, Feed& feed) {
  const auto& t = tables();
  auto& out = feed.scope;
  auto& bands = out.bands.emplace_back();
  bands.fill(0);
  bool silent = true;
  for (int i = 0; i < kSize && silent; ++i) silent = std::abs(feed.l[static_cast<std::size_t>(i)]) + std::abs(feed.r[static_cast<std::size_t>(i)]) < 1e-6f;
  double loud = 0;
  if (!silent) {
    static thread_local std::vector<std::complex<float>> x;
    x.resize(kSize);
    for (std::size_t i = 0; i < kSize; ++i) x[i] = {feed.l[i] * t.hann[i], feed.r[i] * t.hann[i]};
    dsp::fft(x);
    std::array<double, kSize / 2 + 1> both;
    for (std::size_t k = 1; k < kSize / 2; ++k) {
      const auto a = x[k], b = std::conj(x[kSize - k]);
      const auto l = 0.5f * (a + b), r = std::complex<float>(0, -0.5f) * (a - b);
      const double sum = (std::norm(l) + std::norm(r)) * t.scale;
      both[k] = sum;
      loud += sum * t.weight[k];
      if (const int band = t.band[k]; band >= 0) {
        const double side = 0.5 * std::norm(l - r) * t.scale;
        bands[static_cast<std::size_t>(band)] += static_cast<float>(sum);
        out.side[static_cast<std::size_t>(band)] += side;
        out.all[static_cast<std::size_t>(band)] += sum;
      }
    }
    if (s == kMasterScope) {
      const auto at = static_cast<int64_t>(out.loud.size()) * kHop;
      const auto first = std::clamp<int64_t>(at * kColumns / frames_, 0, kColumns - 1),
                 last = std::clamp<int64_t>((at + kHop) * kColumns / frames_, first, kColumns - 1);
      for (int p = 0; p < kPitches; ++p) {
        const int from = t.pitch[static_cast<std::size_t>(p)], end = std::max(from + 1, t.pitch[static_cast<std::size_t>(p) + 1]);
        double sum = 0;
        for (int k = from; k < end; ++k) sum += both[static_cast<std::size_t>(k)];
        // Per third of an octave of noise, so tones and hiss both show.
        const float db = power(sum / (end - from) * std::pow(end, 0.7));
        for (auto c = first; c <= last; ++c) {
          auto& cell = spectrogram[static_cast<std::size_t>(c)][static_cast<std::size_t>(p)];
          cell = std::max(cell, db);
        }
      }
    }
  }
  out.loud.push_back(static_cast<float>(loud));
  feed.l.erase(feed.l.begin(), feed.l.begin() + kHop);
  feed.r.erase(feed.r.begin(), feed.r.begin() + kHop);
}

// ---- what it means ---------------------------------------------------------------------

namespace {
struct Role {
  std::string_view name;
  float level;  // LU beside a kick, in the loud moments
};
// Where records tend to put them. A start, not a rule.
constexpr Role kRoles[] = {{"kick", 0},     {"drums", 1},   {"snare", -4},  {"clap", -5},   {"hat", -13},   {"perc", -11},
                           {"loop", -8},    {"bass", -2},   {"sub", -3},    {"vocal", -4},  {"lead", -7},   {"chords", -8},
                           {"keys", -8},    {"stab", -8},   {"pluck", -10}, {"arp", -11},   {"pad", -13},   {"strings", -12},
                           {"fx", -13},     {"texture", -19}};
const Role* findRole(std::string_view name) {
  for (const auto& r : kRoles)
    if (r.name == name) return &r;
  return nullptr;
}

std::string roleFromWords(std::string text) {
  for (char& c : text) c = std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : ' ';
  static constexpr std::pair<std::string_view, std::string_view> words[] = {
      {"kick", "kick"},   {"bd", "kick"},      {"snare", "snare"},   {"rim", "snare"},    {"clap", "clap"},     {"hat", "hat"},
      {"hats", "hat"},    {"hihat", "hat"},    {"ride", "hat"},      {"cymbal", "hat"},   {"cymbals", "hat"},   {"tops", "loop"},
      {"top", "loop"},    {"break", "drums"},  {"breaks", "drums"},  {"drums", "drums"},  {"drum", "drums"},    {"kit", "drums"},
      {"beat", "drums"},  {"perc", "perc"},    {"percussion", "perc"}, {"shaker", "perc"}, {"conga", "perc"},   {"bongo", "perc"},
      {"tom", "perc"},    {"toms", "perc"},    {"tabla", "perc"},    {"sub", "sub"},      {"bass", "bass"},     {"808", "bass"},
      {"reese", "bass"},  {"acid", "bass"},    {"303", "bass"},      {"vox", "vocal"},    {"vocal", "vocal"},   {"vocals", "vocal"},
      {"voice", "vocal"}, {"choir", "pad"},    {"lead", "lead"},     {"melody", "lead"},  {"solo", "lead"},     {"chord", "chords"},
      {"chords", "chords"}, {"stab", "stab"},  {"stabs", "stab"},    {"keys", "keys"},    {"piano", "keys"},    {"rhodes", "keys"},
      {"ep", "keys"},     {"organ", "keys"},   {"tines", "keys"},    {"pluck", "pluck"},  {"plucks", "pluck"},  {"bell", "pluck"},
      {"bells", "pluck"}, {"arp", "arp"},      {"pad", "pad"},       {"pads", "pad"},     {"strings", "strings"}, {"fx", "fx"},
      {"riser", "fx"},    {"impact", "fx"},    {"sweep", "fx"},      {"noise", "texture"}, {"texture", "texture"}, {"atmos", "texture"},
      {"atmo", "texture"}, {"ambience", "texture"}, {"vinyl", "texture"}, {"rain", "texture"}, {"drone", "texture"}, {"guitar", "keys"}};
  std::string found;
  std::size_t at = 0;
  while (at < text.size()) {
    const auto end = std::min(text.find(' ', at), text.size());
    const auto word = std::string_view(text).substr(at, end - at);
    for (const auto& [w, role] : words)
      if (w == word) {
        if (found.empty()) found = role;
        // An organ bass is a bass, and a bass drum a kick.
        else if (role == "bass" && (found == "keys" || found == "lead" || found == "pluck" || found == "pad")) found = role;
        else if (word == "drum" && found == "bass") found = "kick";
      }
    at = end + 1;
  }
  if (!found.empty()) return found;
  // "filterpad", "alphasub"
  for (at = 0; at < text.size();) {
    const auto end = std::min(text.find(' ', at), text.size());
    const auto word = std::string_view(text).substr(at, end - at);
    for (const std::string_view w : {"kick", "snare", "clap", "bass", "sub", "lead", "pad", "pads", "chord", "stab", "pluck", "organ", "piano", "strings"})
      if (word.size() > w.size() + 2 && word.ends_with(w)) return roleFromWords(std::string(w));
    at = end + 1;
  }
  return {};
}

std::string roleOf(const Session& s, int track) {
  const auto& song = s.song();
  if (auto named = roleFromWords(song.names[static_cast<std::size_t>(track)]); !named.empty()) return named;
  const auto& t = s.track(track);
  int notes = 0, chords = 0;
  double pitch = 0;
  std::string file;
  for (const auto& p : song.patterns) {
    const Note* last = nullptr;
    for (const auto& n : p.notes) {
      if (n.track != track || n.note < 0) continue;
      ++notes;
      pitch += n.note;
      if (last && last->row == n.row) ++chords;
      last = &n;
    }
    for (const auto& c : p.clips)
      if (c.track == track) file = c.file;
  }
  for (const auto& c : song.clips)
    if (c.track == track) file = c.file;
  if (t.engine == EngineType::Drum) {
    std::string only;
    int pads = 0;
    for (const auto& pad : t.pads)
      if (!pad.sample.empty()) ++pads, only = pad.sample;
    if (pads == 1)
      if (auto one = roleFromWords(std::filesystem::path(only).stem().string()); !one.empty()) return one;
    return "drums";
  }
  if (file.empty() && t.engine == EngineType::Sampler) file = t.pads[0].sample;
  if (!file.empty()) {
    const auto path = s.resolveSample(file);
    if (auto named = roleFromWords(path.stem().string()); !named.empty()) return named;
    const auto e = sampleAbout(s.paths(), path);
    if (e.category == "drums" || e.category == "loop") return "loop";
    if (e.category == "percussion" || e.category == "tom") return "perc";
    if (e.category == "cymbal") return "hat";
    if (e.category == "guitar") return "keys";
    if (e.category == "synth") return chords * 2 > notes ? "chords" : "lead";
    if (findRole(e.category)) return e.category;
  }
  if (!notes) return "keys";
  pitch /= notes;
  if (pitch < 48) return "bass";
  return chords * 2 > notes ? "chords" : "lead";
}

// The loud moments: 400 ms means, the level 5% of the sounding ones exceed.
float loudMoments(const std::vector<float>& loud, std::size_t from, std::size_t end) {
  std::vector<float> means;
  constexpr std::size_t kSpan = 9;
  double sum = 0;
  for (std::size_t i = from; i < end; ++i) {
    sum += loud[i];
    if (i >= from + kSpan) sum -= loud[i - kSpan];
    if (sum > 1e-8) means.push_back(static_cast<float>(sum / kSpan));
  }
  if (means.empty()) return -120;
  const auto at = means.begin() + static_cast<std::ptrdiff_t>(means.size() * 95 / 100);
  std::nth_element(means.begin(), at, means.end());
  return lufs(*at);
}
double average(const std::vector<float>& v, std::size_t from, std::size_t end) {
  double sum = 0;
  for (std::size_t i = from; i < end; ++i) sum += v[i];
  return end > from ? sum / static_cast<double>(end - from) : 0;
}
std::string number(double v, int digits = 0) {
  char text[32];
  std::snprintf(text, sizeof text, "%.*f", digits, v);
  return text;
}
}  // namespace

std::vector<std::string_view> listenRoles() {
  std::vector<std::string_view> names;
  for (const auto& r : kRoles) names.push_back(r.name);
  return names;
}

ListenReport describeMix(const Session& s, const Listener& heard, const BounceResult& mix, const std::map<int, std::string>& roles) {
  ListenReport out;
  const auto& song = s.song();
  const auto timeline = compileTiming(song);
  const auto* master = heard.scope(kMasterScope);
  if (!master) throw std::runtime_error("Nothing was heard");
  const auto windows = master->loud.size();
  // Tracks are measured before the master, so take what its trim adds back out.
  const float raised = s.param({static_cast<uint16_t>(kMasterScope), kTrim});
  const int64_t firstFrame = timeline->frameAt(mix.from);
  const auto windowAt = [&](int64_t frame) {
    return static_cast<std::size_t>(std::clamp<int64_t>((frame - firstFrame) / Listener::kHop, 0, static_cast<int64_t>(windows)));
  };
  const auto label = [&](int t) {
    const auto& name = song.names[static_cast<std::size_t>(t)];
    return name.empty() ? "Track " + std::to_string(t + 1) : name;
  };

  std::vector<int> tracks;
  for (int t = 0; t < s.trackCount(); ++t) {
    const auto* scope = heard.scope(t);
    int notes = 0;
    bool plays = false;
    // Only what starts, or for clips sounds, in the rows that were heard.
    for (int row = 0; row < timeline->count(); row = std::max(timeline->rows[static_cast<std::size_t>(row)].end, row + 1)) {
      const auto& at = timeline->rows[static_cast<std::size_t>(row)];
      if (at.pattern < 0 || at.end <= mix.from || at.first >= mix.end) continue;
      const auto& p = song.patterns[static_cast<std::size_t>(at.pattern)];
      for (const auto& n : p.notes) notes += n.track == t && n.note >= 0 && at.first + n.row >= mix.from && at.first + n.row < mix.end;
      for (const auto& c : p.clips) plays |= c.track == t && at.first + c.row < mix.end && at.first + c.row + c.length > mix.from;
    }
    for (const auto& c : song.clips) plays |= c.track == t && c.row < mix.end && c.row + c.length > mix.from;
    if (!notes && !plays) continue;
    ListenTrack row;
    row.track = t;
    row.name = label(t);
    row.notes = notes;
    row.fader = s.param({static_cast<uint16_t>(t), kFader});
    const auto given = roles.find(t);
    row.roleGiven = given != roles.end();
    row.role = row.roleGiven ? given->second : roleOf(s, t);
    if (scope && scope->peak > 1e-5f) {
      row.peakDb = power(static_cast<double>(scope->peak) * scope->peak);
      row.lufs = loudMoments(scope->loud, 0, scope->loud.size());
      double all = 0, side = 0;
      for (int b = 0; b < kListenBands; ++b) all += scope->all[static_cast<std::size_t>(b)], side += scope->side[static_cast<std::size_t>(b)];
      for (int b = 0; b < kListenBands; ++b) row.bands[static_cast<std::size_t>(b)] = all > 0 ? static_cast<float>(scope->all[static_cast<std::size_t>(b)] / all) : 0;
      row.width = all > 0 ? static_cast<float>(side / all) : 0;
      // It plays where it's within 30 dB of its loud moments.
      const double floor = std::pow(10, (row.lufs + 0.691 - 30) / 10);
      std::size_t on = 0;
      double own = 0, whole = 0;
      for (std::size_t w = 0; w < scope->loud.size() && w < windows; ++w)
        if (scope->loud[w] > floor) ++on, own += scope->loud[w], whole += master->loud[w];
      row.plays = static_cast<float>(on) / static_cast<float>(windows);
      row.beside = whole > 0 ? power(own / whole) + raised : 0;
      tracks.push_back(t);
    }
    out.tracks.push_back(std::move(row));
  }

  // Who covers whom: in each band and window, the others' energy beside this track's.
  static const std::array<double, kListenBands> ear = [] {
    std::array<double, kListenBands> w{};
    for (int b = 0; b < kListenBands; ++b)
      w[static_cast<std::size_t>(b)] = kWeight(std::sqrt(static_cast<double>(kListenEdges[static_cast<std::size_t>(b)]) * kListenEdges[static_cast<std::size_t>(b) + 1]));
    return w;
  }();
  const double faint = average(master->loud, 0, windows) * 1e-4;  // 40 dB under the mix
  for (auto& row : out.tracks) {
    const auto* own = heard.scope(row.track);
    if (!own || row.lufs <= -100) continue;
    const double floor = std::pow(10, (row.lufs + 0.691 - 30) / 10);
    double clear = 0, all = 0;
    std::array<double, kListenBands> mine{}, others{};
    std::map<std::pair<int, int>, double> by;  // band, track
    for (std::size_t w = 0; w < own->loud.size() && w < windows; ++w) {
      if (own->loud[w] <= floor) continue;
      for (std::size_t b = 0; b < kListenBands; ++b) {
        double rest = 0;
        for (int t : tracks) {
          if (t == row.track) continue;
          const auto* o = heard.scope(t);
          if (w >= o->bands.size()) continue;
          rest += o->bands[w][b];
          by[{static_cast<int>(b), t}] += o->bands[w][b];
        }
        const double e = own->bands[w][b], weighted = e * ear[b];
        mine[b] += e;
        others[b] += rest;
        all += weighted;
        if (e > 0.1 * rest && own->loud[w] > faint) clear += weighted;  // within 10 dB of the rest
      }
    }
    row.audible = all > 0 ? static_cast<float>(clear / all) : 1;
    double weighted = 0;
    for (std::size_t b = 0; b < kListenBands; ++b) weighted += mine[b] * ear[b];
    for (std::size_t b = 0; b < kListenBands; ++b) {
      if (mine[b] * ear[b] < 0.15 * weighted || others[b] < 4 * mine[b]) continue;
      ListenTrack::Cover cover{-1, static_cast<int>(b), power(others[b]) - power(mine[b])};
      double most = 0;
      for (int t : tracks)
        if (const auto it = by.find({static_cast<int>(b), t}); it != by.end() && it->second > most) most = it->second, cover.by = t;
      row.covered.push_back(cover);
    }
  }
  // Two tracks sharing the low end.
  for (std::size_t i = 0; i < tracks.size(); ++i)
    for (std::size_t j = i + 1; j < tracks.size(); ++j) {
      const auto *a = heard.scope(tracks[i]), *b = heard.scope(tracks[j]);
      for (int band = 0; band < 3; ++band) {
        std::size_t both = 0, either = 0;
        for (std::size_t w = 0; w < std::min({a->bands.size(), b->bands.size(), windows}); ++w) {
          const double x = a->bands[w][static_cast<std::size_t>(band)], y = b->bands[w][static_cast<std::size_t>(band)], most = std::max(x, y);
          if (most < 1e-5) continue;  // −50 dB
          ++either;
          both += std::min(x, y) > 0.2 * most;
        }
        if (static_cast<double>(both * Listener::kHop) > 2 * kRate && both > either / 5)
          out.clashes.push_back({tracks[i], tracks[j], band, static_cast<float>(both) / static_cast<float>(either)});
      }
    }
  std::sort(out.clashes.begin(), out.clashes.end(), [](const auto& a, const auto& b) { return a.share > b.share; });

  // Sections, as the order has them.
  int row = 0;
  for (std::size_t at = 0; at < song.order.size();) {
    const auto& entry = song.order[at];
    const int p = song.index(entry.pattern);
    if (p < 0) {
      ++at;
      continue;
    }
    const auto& pattern = song.patterns[static_cast<std::size_t>(p)];
    ListenSection section;
    section.name = !entry.label.empty() ? entry.label : !pattern.name.empty() ? pattern.name : pattern.id;
    section.row = row;
    // A labelled section goes on until the next label.
    do {
      if (const int q = song.index(song.order[at].pattern); q >= 0)
        section.rows += song.patterns[static_cast<std::size_t>(q)].rows * song.order[at].repeat;
      ++at;
    } while (!entry.label.empty() && at < song.order.size() && song.order[at].label.empty());
    row += section.rows;
    if (row <= mix.from || section.row >= mix.end) continue;
    const auto a = timeline->frameAt(std::max(section.row, mix.from)), b = timeline->frameAt(std::min(row, mix.end));
    section.seconds = static_cast<double>(b - a) / kRate;
    const auto from = windowAt(a), end = std::max(from + 1, windowAt(b));
    if (end > windows) continue;
    const double whole = average(master->loud, from, end);
    section.lufs = lufs(whole);
    double sum = 0, centre = 0;
    for (std::size_t w = from; w < end; ++w)
      for (std::size_t k = 0; k < kListenBands; ++k) {
        const double e = std::sqrt(master->bands[w][k]);
        sum += e;
        centre += e * std::log2(std::sqrt(static_cast<double>(kListenEdges[k]) * kListenEdges[k + 1]));
      }
    section.brightHz = sum > 0 ? static_cast<float>(std::exp2(centre / sum)) : 0;
    for (int t : tracks) {
      const auto* scope = heard.scope(t);
      const double own = average(scope->loud, std::min(from, scope->loud.size()), std::min(end, scope->loud.size()));
      if (own > 1e-7) section.tracks.emplace_back(t, power(own / std::max(whole, 1e-12)) + raised);
    }
    std::sort(section.tracks.begin(), section.tracks.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    out.sections.push_back(std::move(section));
  }

  if (mix.samplePeak <= 0) {
    out.notes.push_back("Nothing sounds");
    for (const auto& t : out.tracks) out.notes.push_back(t.name + " has " + (t.notes ? "notes" : "clips") + " but makes no sound");
    return out;
  }
  double top = 0;
  for (double e : master->all) top = std::max(top, e);
  // Roughly the long-term balance of mixed records, for bands of about an octave.
  out.typical = {-3, 0, -2, -4, -6, -8, -11, -14, -19, -30};
  for (std::size_t b = 0; b < kListenBands; ++b) {
    out.bands[b] = power(master->all[b] / std::max(top, 1e-12));
    out.width[b] = master->all[b] > 0 ? static_cast<float>(master->side[b] / master->all[b]) : 0;
  }

  // What to say about it.
  auto& notes = out.notes;
  for (const auto& t : out.tracks)
    if (t.lufs <= -100) notes.push_back(t.name + " has " + (t.notes ? std::to_string(t.notes) + " notes" : "clips") + " but makes no sound. Check its instrument, mute and fader");
  if (mix.truePeak >= 1) notes.push_back("The mix goes over full scale, by " + number(20 * std::log10(mix.truePeak), 1) + " dB");
  if (mix.reduction > 4) notes.push_back("The limiter takes off up to " + number(mix.reduction, 1) + " dB. Turn the tracks down, or accept the density");
  for (const auto& t : out.tracks) {
    if (t.lufs <= -100) continue;
    if (t.beside < -30)
      notes.push_back(t.name + " is " + number(-t.beside) + " dB under the mix: too quiet to hear");
    else if (t.audible < 0.35f && !t.covered.empty()) {
      const auto worst = std::max_element(t.covered.begin(), t.covered.end(), [](const auto& a, const auto& b) { return a.db < b.db; });
      notes.push_back(t.name + " is mostly covered, by " + label(worst->by) + " in " + listenBand(worst->band) + " (" + number(worst->db) +
                      " dB). Raise it, or make room with EQ, register or rhythm");
    }
  }
  for (const auto& c : out.clashes)
    if (c.share > 0.35f)
      notes.push_back(label(c.a) + " and " + label(c.b) + " share " + listenBand(c.band) + " " + number(c.share * 100) +
                      "% of the time. Duck one from the other, or give them different notes or bands");
  if (out.width[0] > 0.15f || out.width[1] > 0.2f) notes.push_back("The low end is wide. Keep what's under 120 Hz in the middle");
  // Shape matters more than the exact figure: the level of each band beside a line through all of them.
  double offset = 0;
  for (std::size_t b = 0; b < 9; ++b) offset += (out.bands[b] - out.typical[b]) / 9;
  // A few quiet bars aren't meant to have a whole record's balance.
  const bool whole = mix.end - mix.from >= timeline->count() || static_cast<double>(mix.frames) > 45 * kRate;
  for (std::size_t b = 0; b < 9 && whole; ++b)
    if (const double d = out.bands[b] - out.typical[b] - offset; std::abs(d) > 7)
      notes.push_back(listenBand(static_cast<int>(b)) + " is " + number(std::abs(d)) + " dB " + (d > 0 ? "more" : "less") + " than most records have, beside the other bands");
  if (out.sections.size() > 2) {
    float low = 0, high = -120;
    for (const auto& x : out.sections)
      if (x.lufs > -60) low = std::min(low, x.lufs), high = std::max(high, x.lufs);
    if (high - low < 3) notes.push_back("Every section is about as loud (within " + number(high - low, 1) + " LU). Take tracks out before the big parts");
  }
  for (std::size_t i = 1; i < out.sections.size(); ++i) {
    const auto &a = out.sections[i - 1], &b = out.sections[i];
    if (a.seconds < 14 || b.seconds < 14 || std::abs(a.lufs - b.lufs) > 0.7f || a.tracks.size() != b.tracks.size()) continue;
    bool same = true;
    for (const auto& [t, level] : a.tracks)
      same &= std::any_of(b.tracks.begin(), b.tracks.end(), [&, t = t, level = level](const auto& o) { return o.first == t && std::abs(o.second - level) < 1.5f; });
    if (same) notes.push_back(b.name + " (row " + std::to_string(b.row) + ") sounds like " + a.name + " before it: the same tracks at the same levels");
  }
  {
    std::size_t quiet = 0;
    for (std::size_t w = 0; w <= windows; ++w) {
      if (w < windows && master->loud[w] < 1e-7f) {
        ++quiet;
        continue;
      }
      const auto from = w - quiet;
      const auto frame = static_cast<int64_t>(from) * Listener::kHop;
      if (static_cast<double>(quiet * Listener::kHop) > 2 * kRate && w < windows)
        notes.push_back("Silence for " + number(static_cast<double>(quiet) * Listener::kHop / kRate, 1) + " s at row " +
                        std::to_string(static_cast<int>(timeline->rowAt(firstFrame + frame))));
      quiet = 0;
    }
  }
  return out;
}

std::vector<PadLevel> balancePads(const Session& s) {
  std::vector<PadLevel> out;
  for (int t = 0; t < s.trackCount(); ++t) {
    const auto& track = s.track(t);
    if (track.engine != EngineType::Drum) continue;
    struct Heard {
      PadLevel pad;
      float loud, role;
    };
    std::vector<Heard> pads;
    float kick = -120, own = 0;
    for (int p = 0; p < DrumEngine::kPads; ++p) {
      const auto sample = s.padSample(t, p);
      if (track.pads[p].sample.empty() || !sample || sample->peak <= 0) continue;
      const auto path = std::filesystem::path(track.pads[p].sample);
      const bool builtin = builtinDrum(track.pads[p].sample).has_value();
      auto role = roleFromWords(s.padName(t, p));
      if (role.empty() && !builtin) role = roleFromWords(path.stem().string());
      if (role.empty() && !builtin) {
        const auto about = sampleAbout(s.paths(), s.resolveSample(track.pads[p].sample)).category;
        role = about == "percussion" || about == "tom" ? "perc" : about == "cymbal" ? "hat" : about;
      }
      const auto* known = findRole(role);
      ProgrammeMeter meter;
      const float* l = sample->channel(0);
      const float* r = sample->channel(sample->channels - 1);
      const auto length = std::min<int64_t>(sample->frames, 2 * kRate);
      for (int64_t i = 0; i < length; ++i) meter.push(l[i], r[i]);
      for (int i = 0; i < kRate / 2; ++i) meter.push(0, 0);
      const float level = s.param(engineParamRef(t, DrumEngine::param(p, DrumEngine::kLevel)));
      if (level <= kFaderMinDb) continue;
      // Kits that come with ion are already balanced.
      if (!builtin) ++own;
      const float loud = meter.maxMomentary() + level;
      if (role == "kick") kick = std::max(kick, loud);
      pads.push_back({{t, p, level, level}, loud, known ? known->level : -8});
    }
    if (own == 0 || pads.size() < 2) continue;
    // Without a kick, keep the kit about as loud as it was.
    if (kick <= -100) {
      kick = 0;
      for (const auto& h : pads) kick += (h.loud - h.role) / static_cast<float>(pads.size());
    }
    // Turn pads down rather than up past where a sample was made to play.
    float over = 0;
    for (auto& h : pads) {
      h.pad.to = h.pad.from + kick + h.role - h.loud;
      over = std::max(over, h.pad.to - 6);
    }
    for (auto& h : pads) {
      h.pad.to = std::clamp(std::round((h.pad.to - over) * 2) / 2, kFaderMinDb + 1, 6.f);
      if (std::abs(h.pad.to - h.pad.from) >= 1) out.push_back(h.pad);
    }
  }
  return out;
}

std::map<int, float> balanceFaders(const Session& s, const ListenReport& report) {
  constexpr float kKick = -20;  // LUFS, for a kick's loud moments: leaves headroom for twenty tracks
  std::map<int, float> out;
  float over = 0;
  for (const auto& t : report.tracks) {
    if (t.lufs <= -100 || t.fader <= kFaderMinDb) continue;
    const auto* role = findRole(t.role);
    const float to = t.fader + kKick + (role ? role->level : -8) - t.lufs;
    over = std::max(over, to - 6);
    out[t.track] = to;
  }
  for (auto& [t, db] : out) db = std::clamp(std::round((db - over) * 2) / 2, kFaderMinDb + 1, 6.f);
  (void)s;
  return out;
}

// ---- the picture -----------------------------------------------------------------------

namespace {
// Capitals, digits and a little punctuation, five columns of seven bits.
const uint8_t* glyph(char c) {
  static constexpr char order[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.:/+%#()";
  static constexpr uint8_t shapes[][5] = {
      {0, 0, 0, 0, 0},                {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46},
      {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30},
      {0x01, 0x71, 0x09, 0x05, 0x03}, {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x7E, 0x11, 0x11, 0x11, 0x7E},
      {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41},
      {0x7F, 0x09, 0x09, 0x09, 0x01}, {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},
      {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 0x02, 0x0C, 0x02, 0x7F},
      {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E},
      {0x7F, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},
      {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07},
      {0x61, 0x51, 0x49, 0x45, 0x43}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00}, {0x00, 0x36, 0x36, 0x00, 0x00},
      {0x20, 0x10, 0x08, 0x04, 0x02}, {0x08, 0x08, 0x3E, 0x08, 0x08}, {0x23, 0x13, 0x08, 0x64, 0x62}, {0x14, 0x7F, 0x14, 0x7F, 0x14},
      {0x00, 0x1C, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1C, 0x00}};
  const auto* at = std::strchr(order, std::toupper(static_cast<unsigned char>(c)));
  return c && at ? shapes[at - order] : shapes[0];
}

struct Canvas {
  int width, height;
  std::vector<uint8_t> cells;  // palette entries
  Canvas(int w, int h) : width(w), height(h), cells(static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {}
  void dot(int x, int y, uint8_t c) {
    if (x >= 0 && y >= 0 && x < width && y < height) cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = c;
  }
  void box(int x, int y, int w, int h, uint8_t c) {
    for (int j = y; j < y + h; ++j)
      for (int i = x; i < x + w; ++i) dot(i, j, c);
  }
  void write(int x, int y, const std::string& text, uint8_t c, int limit = 1 << 20) {
    for (std::size_t i = 0; i < text.size(); ++i) {
      if (static_cast<int>(i) * 6 + 6 > limit) break;
      const auto* g = glyph(text[i]);
      for (int col = 0; col < 5; ++col)
        for (int bit = 0; bit < 7; ++bit)
          if (g[col] >> bit & 1) dot(x + static_cast<int>(i) * 6 + col, y + bit, c);
    }
  }
};

uint32_t crc32(uint32_t crc, const uint8_t* data, std::size_t n) {
  static const auto table = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  crc = ~crc;
  for (std::size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 255] ^ crc >> 8;
  return ~crc;
}
// Eight bits a pixel, with zlib's stored blocks: no compressor needed.
void writePng(const std::filesystem::path& file, const Canvas& c, const std::array<std::array<uint8_t, 3>, 256>& palette) {
  std::vector<uint8_t> out{0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  const auto word = [](std::vector<uint8_t>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<uint8_t>(x >> s));
  };
  const auto chunk = [&](const char* name, const std::vector<uint8_t>& data) {
    word(out, static_cast<uint32_t>(data.size()));
    const auto at = out.size();
    out.insert(out.end(), name, name + 4);
    out.insert(out.end(), data.begin(), data.end());
    word(out, crc32(0, out.data() + at, out.size() - at));
  };
  std::vector<uint8_t> head;
  word(head, static_cast<uint32_t>(c.width));
  word(head, static_cast<uint32_t>(c.height));
  head.insert(head.end(), {8, 3, 0, 0, 0});
  chunk("IHDR", head);
  std::vector<uint8_t> colors;
  for (const auto& p : palette) colors.insert(colors.end(), p.begin(), p.end());
  chunk("PLTE", colors);
  std::vector<uint8_t> raw;
  for (int y = 0; y < c.height; ++y) {
    raw.push_back(0);
    const auto* line = c.cells.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(c.width);
    raw.insert(raw.end(), line, line + c.width);
  }
  std::vector<uint8_t> z{0x78, 1};
  uint32_t a = 1, b = 0;
  for (std::size_t i = 0; i < raw.size(); i += 65535) {
    const auto n = std::min<std::size_t>(65535, raw.size() - i);
    z.push_back(i + n == raw.size());
    for (const auto v : {n, ~n}) z.push_back(static_cast<uint8_t>(v)), z.push_back(static_cast<uint8_t>(v >> 8));
    z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(i), raw.begin() + static_cast<std::ptrdiff_t>(i + n));
    for (std::size_t k = i; k < i + n; ++k) a = (a + raw[k]) % 65521, b = (b + a) % 65521;
  }
  word(z, b << 16 | a);
  chunk("IDAT", z);
  chunk("IEND", {});
  std::string error;
  if (!writeFileAtomic(file, std::string(out.begin(), out.end()), error)) throw std::runtime_error(error);
}
}  // namespace

void drawMix(const std::filesystem::path& file, const Session& s, const Listener& heard, const ListenReport& report) {
  constexpr int kLeft = 104, kTop = 26, kTall = Listener::kPitches * 3, kCurve = 90, kLane = 13;
  const int curve = kTop + kTall + 16, lanes = curve + kCurve + 16;
  Canvas c(kLeft + Listener::kColumns + 8, lanes + static_cast<int>(report.tracks.size()) * kLane + 10);
  // 0–199 a dark-to-bright ramp; the rest are for lines and text.
  constexpr uint8_t kInk = 200, kText = 201, kDim = 202, kLine = 203, kLoud = 204, kGrid = 205;
  std::array<std::array<uint8_t, 3>, 256> palette{};
  static constexpr double stops[][3] = {{12, 12, 20}, {52, 20, 86}, {150, 36, 104}, {232, 92, 60}, {250, 186, 70}, {252, 250, 210}};
  for (int i = 0; i < 200; ++i) {
    const double x = i / 199.0 * 5;
    const int k = std::min(4, static_cast<int>(x));
    for (std::size_t j = 0; j < 3; ++j) palette[static_cast<std::size_t>(i)][j] = static_cast<uint8_t>(std::lerp(stops[k][j], stops[k + 1][j], x - k));
  }
  palette[kInk] = {12, 12, 20};
  palette[kText] = {225, 225, 230};
  palette[kDim] = {130, 130, 145};
  palette[kLine] = {90, 200, 250};
  palette[kLoud] = {120, 230, 140};
  palette[kGrid] = {44, 44, 58};
  c.box(0, 0, c.width, c.height, kInk);

  float top = -120;
  for (const auto& column : heard.spectrogram)
    for (float v : column) top = std::max(top, v);
  for (int x = 0; x < Listener::kColumns; ++x)
    for (int p = 0; p < Listener::kPitches; ++p) {
      const float v = heard.spectrogram[static_cast<std::size_t>(x)][static_cast<std::size_t>(p)];
      const auto shade = static_cast<uint8_t>(std::clamp((v - top + 60) / 60 * 199, 0.f, 199.f));
      c.box(kLeft + x, kTop + kTall - 3 * (p + 1), 1, 3, shade);
    }
  for (const auto& [hz, name] : {std::pair{50., "50"}, {100., "100"}, {200., "200"}, {500., "500"}, {1000., "1K"}, {2000., "2K"}, {5000., "5K"}, {10000., "10K"}}) {
    const int y = kTop + kTall - static_cast<int>(std::log(hz / 30) / std::log(600.0) * kTall);
    c.write(kLeft - 30, y - 3, name, kDim);
    c.box(kLeft - 6, y, 5, 1, kDim);
  }

  const auto* master = heard.scope(kMasterScope);
  const auto windows = master->loud.size();
  const auto columnLoud = [&](const Listener::Scope& scope, int x) {
    const auto a = static_cast<std::size_t>(x) * windows / Listener::kColumns,
               b = std::max(a + 1, static_cast<std::size_t>(x + 1) * windows / Listener::kColumns);
    const auto from = a > 4 ? a - 4 : 0, end = std::min(scope.loud.size(), b + 4);
    return from < end ? lufs(average(scope.loud, from, end)) : -120.f;
  };
  c.write(4, curve, "LOUDNESS", kText);
  for (int db : {-10, -20, -30}) {
    const int y = curve + (-db - 5) * kCurve / 35;
    c.box(kLeft, y, Listener::kColumns, 1, kGrid);
    c.write(kLeft - 24, y - 3, std::to_string(db), kDim);
  }
  for (int x = 0; x < Listener::kColumns; ++x) {
    const int h = static_cast<int>(std::clamp((columnLoud(*master, x) + 40) / 35, 0.f, 1.f) * kCurve);
    c.box(kLeft + x, curve + kCurve - h, 1, 2, kLoud);
  }
  int y = lanes;
  for (const auto& t : report.tracks) {
    c.write(4, y + 2, std::to_string(t.track + 1) + " " + t.name, kText, kLeft - 8);
    if (const auto* scope = heard.scope(t.track))
      for (int x = 0; x < Listener::kColumns; ++x)
        c.box(kLeft + x, y, 1, kLane - 2, static_cast<uint8_t>(std::clamp((columnLoud(*scope, x) + 50) / 38 * 199, 0.f, 199.f)));
    y += kLane;
  }
  // Sections.
  double seconds = 0, total = static_cast<double>(windows) * Listener::kHop / kRate;
  for (const auto& section : report.sections) {
    const int x = kLeft + static_cast<int>(seconds / total * Listener::kColumns);
    const int width = static_cast<int>(section.seconds / total * Listener::kColumns);
    for (int j = kTop - 12; j < c.height - 8; j += 3) c.dot(x, j, kLine);
    c.write(x + 3, kTop - 12, section.name, kLine, width - 2);
    c.write(x + 3, kTop - 22, std::to_string(section.row), kDim, width - 2);
    seconds += section.seconds;
  }
  (void)s;
  writePng(file, c, palette);
}
}  // namespace ion
