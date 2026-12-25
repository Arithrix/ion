#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "engine/midi_types.h"

typedef struct _snd_seq snd_seq_t;
typedef struct snd_seq_event snd_seq_event_t;

namespace ion {
class MidiOutput;
inline constexpr const char* kOutputClientName = "Ion Studio Out";

// Open only at the player's request. ALSA subscriptions and numeric client
// addresses belong to this session and are never serialized with a song.
class AlsaSeqOutput {
 public:
  struct Port {
    int client = 0, port = 0;
    std::string name;
    std::string address() const { return std::to_string(client) + ":" + std::to_string(port); }
  };
  explicit AlsaSeqOutput(MidiOutput& output) : output_(output) {}
  ~AlsaSeqOutput() { stop(); }
  AlsaSeqOutput(const AlsaSeqOutput&) = delete;
  AlsaSeqOutput& operator=(const AlsaSeqOutput&) = delete;

  static std::vector<Port> listOutputs(std::string& error);
  static bool encode(snd_seq_event_t& event, MidiMessage message, int port) noexcept;
  bool start(const std::string& address, std::string& error);
  void stop();
  bool open() const { return running_.load(); }
  const std::string& address() const { return address_; }
  const std::string& destination() const { return destination_; }
  uint64_t sent() const { return sent_.load(std::memory_order_relaxed); }
  uint64_t errors() const { return errors_.load(std::memory_order_relaxed); }
  int subscribers() const { return count_.load(std::memory_order_relaxed); }

 private:
  void run() noexcept;
  void countSubscribers() noexcept;
  static bool transmit(void* self, MidiMessage message) noexcept;

  MidiOutput& output_;
  std::string address_, destination_;
  snd_seq_t* seq_ = nullptr;
  int port_ = -1;
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<uint64_t> sent_{0}, errors_{0};
  std::atomic<int> count_{0};
};
}  // namespace ion
