#include "library/drum_sounds.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <vector>

#include "engine/engine.h"
#include "engine/sample.h"

namespace ion {
namespace {
constexpr std::string_view prefix = "ion:drum:v1:";
constexpr double tau = 2 * std::numbers::pi;
constexpr double rate = kSampleRate;
constexpr int pieces = static_cast<int>(kDrumPieces.size());

struct Profile {
  double bass, bassDecay, bend, snare, scale, decay, cutoff, drive, room, metal, shell;
};
constexpr std::array<Profile, kDrumKits.size()> profile{{
    //                Kick    Drop    Snare    Pitch  Length   LP    Drive  Room  Metal  Skin
    {54.0, .103, 112, 198, 1.00, .86, 17300, 1.09, .045, .84, .43},
    {43.65, .325, 82, 179, .89, 1.16, 18100, .79, .026, .47, .26},
    {61.74, .091, 102, 158, .83, .78, 7200, 1.65, .106, .36, .72},
    {50.0, .149, 178, 231, 1.18, .93, 18500, 2.08, .061, 1.24, .58},
    {67.0, .084, 122, 185, 1.06, 1.18, 14400, .73, .172, .65, 1.11},
    {73.42, .106, 78, 273, 1.32, 1.28, 19000, .64, .143, 1.31, .84},
}};
constexpr std::array<double, pieces> length{.65,  .24, .57, .53, .29, .93,  .145, .80,
                                            .243, .64, .94, .37, .62, 2.64, .234, 1.94};
constexpr std::array<double, pieces> peak{.66, .36, .55, .47, .34, .50, .26, .48,
                                          .22, .47, .27, .34, .29, .36, .23, .32};
const Profile& parameters(DrumKey key) {
  if (key.kit < 0 || key.kit >= static_cast<int>(profile.size()) || key.piece < 0 || key.piece >= pieces)
    throw std::invalid_argument("Unknown drum sound");
  return profile[key.kit];
}
std::optional<DrumKey> identify(std::string_view id) {
  auto dot = id.find('.');
  if (dot == std::string_view::npos) return {};
  auto kit = id.substr(0, dot), piece = id.substr(dot + 1);
  for (size_t k = 0; k < kDrumKits.size(); ++k)
    if (kit == kDrumKits[k].id) {
      for (int i = 0; i < pieces; ++i)
        if (piece == kDrumPieces[i].id) return DrumKey{static_cast<int>(k), i};
    }
  return {};
}
struct Noise {
  uint32_t state;
  double operator()() {
    state = 1664525u * state + 1013904223u;
    return double(state) / 2147483648. - 1;
  }
};
struct Pole {
  double x = 0, k;
  explicit Pole(double cutoff) : k(1. - std::exp(-tau * cutoff / rate)) {}
  double process(double sample) { return x += (sample - x) * k; }
};
struct Ring {
  double last = 0, previous = 0, a = 0, b = 0, c = 0;
  void tune(double hz, double time, double gain) {
    const auto s = std::exp(-1. / (time * rate));
    a = 2. * std::cos(tau * hz / rate) * s;
    b = -s * s;
    c = gain * std::sin(tau * hz / rate);
  }
  double process(double x) {
    const double out = c * x + a * last + b * previous;
    previous = last;
    last = out;
    return out;
  }
};
double fade(double t, double duration) {
  return std::clamp(t / duration, 0., 1.);
}
double decay(double t, double seconds) {
  return std::exp(-t / seconds);
}
double burst(double t, double duration, double rise = .0006) {
  if (t < 0) return 0.;
  return decay(t, duration) * fade(t, rise);
}
// The integral of an exponential pitch sweep. Multiplying time by the
// instantaneous pitch instead would make the fall overshoot the target.
double sweep(double t, double base, double bend, double time) {
  return tau * (base * t + bend * time * (1. - decay(t, time)));
}

std::vector<double> synthesize(DrumKey key, int frames) {
  const auto& p = parameters(key);
  const int piece = key.piece;
  const bool hat = hatGroup(piece);
  const bool cymbal = hat || piece == 13 || piece == 15;
  const bool tom = piece == 5 || piece == 7 || piece == 9;
  Noise noise{734127u + static_cast<uint32_t>(key.kit * 1423 + piece * 9139)};
  std::vector<double> out(static_cast<size_t>(frames));
  Pole coat(p.cutoff), dc(18), low(660), wood(2900), spark(6300), tape(4100);
  Ring body, shell, rim;
  body.tune(710 * p.scale, .011 * p.decay, .10);
  shell.tune(1230 * p.scale, .006 * p.decay, .118);
  rim.tune(2412 * p.scale, .0036 * p.decay, .14);
  std::array<Ring, 23> partials{};
  if (cymbal) {
    // High, inharmonic modes excited by the initial strike and then a
    // diffuse noise tail. Shorter high modes darken the decay naturally.
    for (size_t j = 0; j < partials.size(); ++j) {
      const double f = (double(j) + .38 + .24 * noise()) / partials.size();
      const double bottom = hat ? 3170 : piece == 15 ? 1170 : 740;
      const double hz = std::lerp(bottom * p.scale, 17800., std::pow(f, 1.41));
      partials[j].tune(hz,
                       (hat           ? .023
                        : piece == 13 ? .141
                                      : .224) *
                           p.decay / (.74 + 2 * f),
                       .078 * (1.12 - f * .45) * (1 + .25 * noise()));
    }
  }
  const double stem = piece == 5 ? 96. : piece == 7 ? 132. : 174.;
  const double hatTime = (piece == 6    ? .018
                          : piece == 8  ? .033
                          : piece == 10 ? .144
                          : piece == 13 ? .41
                                        : .29) *
                         p.decay;
  const double top = piece == 13 ? .11 : piece == 15 ? .08 : .046;
  for (int i = 0; i < frames; ++i) {
    const double t = i / rate;
    const double rand = noise();
    const double lo = low.process(rand);
    const double mid = wood.process(rand);
    const double air = rand - spark.process(rand);
    const double crisp = rand - mid;
    const double wire = mid - lo;
    const double strike = burst(t, .0016, .00021);
    const double excite = (i == 3 ? 1. : 0.) + wire * strike * .43;
    double sample = 0;
    if (piece == 0) {
      const auto angle = sweep(t, p.bass, p.bend, key.kit == 1 ? .017 : .023);
      const auto thump = std::sin(angle + .18 * decay(t, .009)) + .093 * std::sin(2 * angle) * decay(t, .060);
      const auto skin = std::sin(angle * 2.71) * decay(t, .022) + wire * .63 * decay(t, .016);
      const auto beater = std::sin(sweep(t, 730 * p.scale, 1890, .0012)) * .29 + crisp * .43;
      sample = thump * burst(t, p.bassDecay, .00058) + .21 * p.shell * skin + beater * strike;
    } else if (piece == 2) {
      const auto f = sweep(t, p.snare, 85 * p.scale, .009);
      double drum = (std::sin(f) * .85 + std::sin(f * 1.566) * .42) * burst(t, .050 * p.decay);
      const double clang = p.shell * std::sin(f * 2.643) * burst(t, .023 * p.decay) * .26;
      const double wires = (wire * 1.58 + crisp * .71) * burst(t - .001, .084 * p.decay, .0022);
      sample = drum + clang + wires + (air + .61 * std::sin(f * 7.62)) * strike;
    } else if (piece == 3) {
      const double spread = key.kit == 1 ? .014 : key.kit == 4 ? .012 : .0082;
      double hands = burst(t, .0048) + .82 * burst(t - spread, .0051) + .95 * burst(t - 1.93 * spread, .0055);
      hands += .78 * burst(t - 2.74 * spread, .0071) + .47 * burst(t - .016, .076 * p.decay, .006);
      sample = hands * (wire * 1.82 + crisp * .27) + body.process(hands * wire) * .12;
    } else if (tom) {
      const double f = sweep(t, stem * p.scale, stem * .43, .034);
      const double time = length[piece] * p.decay;
      const double fundamental = std::sin(f) * burst(t, .152 * time, .00073);
      const double modes = (.39 * std::sin(f * 1.58 + .22) + .22 * std::sin(f * 2.17)) * burst(t, .078 * time);
      sample = fundamental + p.shell * modes + wire * (.72 * strike + .28 * burst(t, .014));
    } else if (cymbal) {
      const auto env = burst(t, hatTime, hat ? .00035 : .001);
      const auto energy = burst(t, hatTime * .67);
      double shake = 0;
      const auto drive = (i == 2 ? 1. : 0.) + rand * (.13 * energy + .20 * strike);
      for (auto& mode : partials) shake += mode.process(drive);
      const auto sheen = (.82 * air + .31 * crisp + top * wire) * env;
      const auto bell = piece == 15 ? std::sin(t * tau * 842 * p.scale) * burst(t, .17 * p.decay) * .17 : 0.;
      sample = sheen + shake * .29 * p.metal + bell + .22 * air * strike;
    } else if (piece == 1 || piece == 4) {
      const double f = sweep(t, (piece == 1 ? 804 : 1218) * p.scale, 320, .002);
      const double pulse = piece == 1 ? burst(t, .015 * p.decay) : burst(t, .011 * p.decay);
      const double knock = std::sin(f) + .68 * std::sin(f * 1.753) + .27 * std::sin(f * 2.013);
      const auto woodhit = body.process(excite) + shell.process(excite) + rim.process(excite);
      const auto crack = wire * (burst(t, .026) + .41 * burst(t - .008, .014));
      sample = knock * pulse * .46 + woodhit * .42 + (piece == 4 ? 1.46 : .43) * crack + air * strike;
    } else if (piece == 11 || piece == 12) {
      const bool bell = piece == 12;
      const auto f = sweep(t, (bell ? 551. : 652.) * p.scale, 47, .006);
      const double tone = std::sin(f + .08 * std::sin(f * 2.11)) + .74 * std::sin(f * (bell ? 1.499 : 2.17));
      const auto time = (bell ? .082 : .043) * p.decay;
      sample = tone * burst(t, time) + .55 * std::sin(f * 3.62) * burst(t, .014) + .87 * wire * strike;
      sample += .075 * std::sin(2.007 * f) * burst(t, 2 * time);
    } else {
      const auto grains = .84 * burst(t, .022 * p.decay, .009) + burst(t - .042, .024 * p.decay, .013);
      sample = (.66 * air + .48 * crisp + .11 * wire) * grains * (.81 + .19 * std::sin(t * tau * 143));
    }
    if (key.kit == 2) sample = .64 * sample + .36 * tape.process(sample);
    double y = coat.process(std::tanh(sample * p.drive));
    y -= dc.process(y);
    out[i] = y * fade(t, .00023);
  }
  return out;
}

std::shared_ptr<const Sample> render(DrumKey key) {
  const auto& p = parameters(key);
  const int frames = static_cast<int>(std::lround(rate * drumSeconds(key)));
  const auto dry = synthesize(key, frames);
  auto s = std::make_shared<Sample>();
  s->path = drumReference(key);
  s->frames = frames;
  s->sourceBits = 32;
  s->channels = key.piece == 0 || (key.kit != 4 && (key.piece == 5 || key.piece == 7 || key.piece == 9)) ? 1 : 2;
  s->sourceChannels = s->channels;
  const int stride = frames + 2 * Sample::kGuard;
  s->data.resize(static_cast<size_t>(s->channels * stride));
  double maximum = 0.;
  for (int ch = 0; ch < s->channels; ++ch) {
    // Delays are a few early reflections, with a common direct sound.
    // The bass drum stays entirely mono.
    const int a = ch == 0 ? 301 : 367, b = ch == 0 ? 529 : 433, c = ch == 0 ? 863 : 923;
    auto* channel = s->data.data() + ch * stride + Sample::kGuard;
    Pole wall(5190);
    for (int i = 0; i < frames; ++i) {
      auto value = dry[i];
      if (s->channels == 2) {
        const auto tap = [&](int lag) { return i < lag ? 0. : dry[i - lag]; };
        value += p.room * wall.process(tap(a) - .69 * tap(b) + .43 * tap(c));
      }
      const auto pos = static_cast<double>(frames - 1 - i);
      value *= fade(pos, rate * .012);
      maximum = std::max(maximum, std::abs(value));
      channel[i] = static_cast<float>(value);
    }
  }
  if (!std::isfinite(maximum) || maximum < 1.e-8) throw std::runtime_error("Invalid drum synthesis");
  const float scale = static_cast<float>(peak[key.piece] / maximum);
  for (int ch = 0; ch < s->channels; ++ch) {
    auto* channel = s->data.data() + ch * stride + Sample::kGuard;
    for (int i = 0; i < frames; ++i) {
      channel[i] *= scale;
      auto& v = s->overview[static_cast<size_t>(i) * Sample::kOverview / frames];
      const auto abs = std::abs(channel[i]);
      v = std::max(v, abs);
      s->peak = std::max(s->peak, abs);
    }
  }
  return s;
}
}  // namespace

int kitIndex(std::string_view name) {
  for (size_t i = 0; i < kDrumKits.size(); ++i)
    if (kDrumKits[i].id == name) return static_cast<int>(i);
  throw std::invalid_argument("Unknown drum kit · use ion-song kits");
}
std::string drumId(DrumKey key) {
  parameters(key);
  return std::string(kDrumKits[key.kit].id) + "." + std::string(kDrumPieces[key.piece].id);
}
DrumKey drumKey(std::string_view id) {
  if (auto k = identify(id)) return *k;
  throw std::invalid_argument("Unknown drum sound · use kit.piece from ion-song kits");
}
std::string drumName(DrumKey key) {
  parameters(key);
  return std::string(kDrumKits[key.kit].name) + " " + std::string(kDrumPieces[key.piece].name);
}
std::string drumReference(DrumKey key) {
  return std::string(prefix) + drumId(key);
}
std::optional<DrumKey> builtinDrum(std::string_view ref) {
  if (!ref.starts_with(prefix)) return {};
  return identify(ref.substr(prefix.size()));
}
double drumSeconds(DrumKey key) {
  const auto& p = parameters(key);
  return key.piece == 0 ? p.bassDecay * 6.1 : length[key.piece] * p.decay;
}
bool hatGroup(int i) {
  return i == 6 || i == 8 || i == 10;
}
std::shared_ptr<const Sample> drumSample(DrumKey key) {
  parameters(key);
  struct Entry {
    std::once_flag flag;
    std::shared_ptr<const Sample> sample;
  };
  static std::array<Entry, kDrumKits.size() * pieces> cache;
  auto& entry = cache[static_cast<size_t>(key.kit * pieces + key.piece)];
  std::call_once(entry.flag, [&] { entry.sample = render(key); });
  return entry.sample;
}
}  // namespace ion
