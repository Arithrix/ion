#pragma once

#include <atomic>
#include <cstdint>
#include <string>

struct pw_thread_loop;
struct pw_stream;
struct spa_thread_utils;

namespace ion {

class Module;

// Plays the module through PipeWire as an ordinary playback stream (DECISIONS D-02):
// it follows the default output device, mixes with other apps, opens input only on request,
// and requests (never forces) a small graph quantum.
class PipeWireOutput {
 public:
  struct Options {
    uint32_t latencyFrames = 128;  // requested quantum at 48 kHz
    int threads = 0;               // processors that may share the work; 0 decides by itself
  };

  PipeWireOutput(Module& module, Options options);
  ~PipeWireOutput();
  PipeWireOutput(const PipeWireOutput&) = delete;
  PipeWireOutput& operator=(const PipeWireOutput&) = delete;

  // Connects and waits until the stream is running. On failure returns false
  // and sets `error`.
  bool start(std::string& error);
  void stop();
  // Open only on an explicit recording request. No monitoring path.
  bool startInput(std::string& error);
  void stopInput();
  bool capturingInput() const { return input_ != nullptr; }
  static void onInput(void* self);
  static void onInputState(void* self, int state);

  // Callbacks where the graph skipped ahead of us (an xrun, as seen from our side).
  uint32_t dropouts() const { return dropouts_.load(std::memory_order_relaxed); }
  // Whether PipeWire's audio thread is running with real-time priority.
  // Processors rendering the tracks when there's much to do.
  int threads() const { return threads_; }
  bool realtime() const { return realtime_.load(std::memory_order_relaxed); }
  uint32_t requestedFrames() const { return options_.latencyFrames; }

  // PipeWire callbacks (public only so the C callback table can reach them).
  static void onProcess(void* self);
  static void onStateChanged(void* self, int oldState, int state, const char* error);

 private:
  void startHelpers(spa_thread_utils* priorities);

  Module& module_;
  Options options_;
  int threads_ = 1;
  pw_thread_loop* loop_ = nullptr;
  pw_stream* stream_ = nullptr;
  pw_stream* input_ = nullptr;
  std::atomic<int> inputState_{0};
  std::atomic<int> state_{0};
  std::atomic<uint32_t> dropouts_{0};
  std::atomic<bool> realtime_{false};
  bool checkedRealtime_ = false;
  uint64_t lastTicks_ = 0;
  uint32_t lastFrames_ = 0;
  std::string lastError_;
};

}  // namespace ion
