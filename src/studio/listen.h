#pragma once

// Hears a song the way a mix engineer reads one: how loud each section is and
// who plays in it, what each track adds, what covers what, and what stands out.
// A picture shows the same thing at a glance.

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/params.h"

namespace ion {
class Session;
class Module;
struct BounceResult;

// Ten bands, an octave or so each.
inline constexpr std::array<float, 11> kListenEdges{20, 60, 120, 250, 500, 1000, 2000, 4000, 8000, 14000, 22000};
inline constexpr int kListenBands = static_cast<int>(kListenEdges.size()) - 1;
std::string listenBand(int band);  // "60–120 Hz"

// Collects 43 ms windows of any number of scopes.
class Listener {
 public:
  static constexpr int kSize = 4096, kHop = 2048;
  struct Scope {
    std::vector<std::array<float, kListenBands>> bands;  // mean square, by window
    std::vector<float> loud;                             // K-weighted mean square
    std::array<double, kListenBands> side{}, all{};      // for the width
    float peak = 0;
  };
  static constexpr int kColumns = 1160, kPitches = 128;  // the picture of the whole mix
  explicit Listener(int64_t frames);
  void take(int scope, const float* stereo, std::size_t frames);
  void finish();
  const Scope* scope(int s) const;
  std::vector<std::array<float, kPitches>> spectrogram;  // dB

 private:
  struct Feed {
    std::vector<float> l, r;
    Scope scope;
  };
  void window(int s, Feed& feed);
  int64_t frames_;
  std::map<int, Feed> feeds_;
  std::vector<int> columnOf_;
};

struct ListenSection {
  std::string name;
  int row = 0, rows = 0;
  double seconds = 0;
  float lufs = -120, brightHz = 0;
  std::vector<std::pair<int, float>> tracks;  // loudest first, LU beside the whole section
};
struct ListenTrack {
  int track = 0;
  std::string name, role;
  bool roleGiven = false;
  float fader = 0;
  float lufs = -120;    // in its loud moments
  float beside = 0;     // LU beside the mix while it plays
  float peakDb = -120;
  float plays = 0;      // share of the song
  float width = 0;      // side energy, 0…1
  int notes = 0;
  std::array<float, kListenBands> bands{};  // share of its energy
  struct Cover {
    int by = -1, band = 0;
    float db = 0;  // how far the other stands above it
  };
  std::vector<Cover> covered;  // bands that matter to it where another is much louder
  float audible = 1;           // the share of its K-weighted energy that isn't covered
  float wanted = 0;            // the fader its role suggests
};
struct ListenClash {
  int a = 0, b = 0, band = 0;
  float share = 0;  // of the time both play
};
struct ListenReport {
  std::vector<ListenSection> sections;
  std::vector<ListenTrack> tracks;
  std::vector<ListenClash> clashes;
  std::array<float, kListenBands> bands{};     // dB beside the loudest
  std::array<float, kListenBands> typical{};   // the same for mixed records
  std::array<float, kListenBands> width{};
  std::vector<std::string> notes;  // what stands out, the most important first
};

// kick, snare, clap, hat, drums, perc, loop, bass, sub, vocal, lead, chords,
// keys, pad, pluck, fx, texture. From the instrument, the name, the notes.
std::vector<std::string_view> listenRoles();
ListenReport describeMix(const Session& session, const Listener& listener, const BounceResult& mix,
                         const std::map<int, std::string>& roles);
// Faders that set the tracks at their roles' levels beside each other, the
// loudest where `anchor` LUFS puts a kick.
// Inside a kit of the user's own samples: the level each pad's part suggests, beside its kick.
struct PadLevel {
  int track = 0, pad = 0;
  float from = 0, to = 0;
};
std::vector<PadLevel> balancePads(const Session& session);
std::map<int, float> balanceFaders(const Session& session, const ListenReport& report);

void drawMix(const std::filesystem::path& file, const Session& session, const Listener& listener, const ListenReport& report);
}  // namespace ion
