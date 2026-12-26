#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ion::ui {

// Computer keyboard as piano, Renoise layout (HANDOFF §8): the Z row plays the
// octave, the Q row the one above. A note lasts as long as its key is held when
// that can be known (KeyState); otherwise for a set time (gate mode, D-05).
class Piano {
 public:
  using Clock = std::chrono::steady_clock;

  struct Note {
    uint8_t note;
    uint8_t velocity;
  };

  Piano(std::string lowerRow, std::string upperRow, int gateMs);

  // A key press. Returns the note to start, or nothing (not a piano key, the
  // note would be out of range, or it's auto-repeat of a key already held).
  // `everyPress` takes repeats too, when only guesswork could tell them apart.
  std::optional<Note> press(char key, Clock::time_point now, bool everyPress = false);
  // Notes whose key was let go, or whose gate has run out; send their note-offs.
  std::vector<uint8_t> expired(Clock::time_point now);
  // All sounding notes (leaving piano mode).
  std::vector<uint8_t> releaseAll();
  // Asks whether a key is still down. Without it, notes last the gate time.
  void watch(std::function<bool(char)> down) { down_ = std::move(down); }
  bool sustains() const { return static_cast<bool>(down_); }

  bool isPianoKey(char key) const;
  bool holding() const { return !held_.empty(); }  // notes waiting to end
  void cycleVelocity();
  void setOctave(int o) { octave_ = std::clamp(o, kLowestOctave, kHighestOctave); }
  void setGate(int ms) { gateMs_ = ms; }
  int octave() const { return octave_; }
  int velocity() const { return velocity_; }
  int gateMs() const { return gateMs_; }

  static constexpr int kLowestOctave = -2, kHighestOctave = 8;

 private:
  struct Held {
    char key;
    uint8_t note;
    Clock::time_point on, off;
  };
  std::string lower_, upper_;
  int gateMs_;
  int octave_ = 3;  // Z row starts at C3 (= MIDI 60)
  int velocity_ = 100;
  std::function<bool(char)> down_;
  std::vector<Held> held_;
  std::vector<std::pair<char, Clock::time_point>> lastEvent_;
};

}  // namespace ion::ui
