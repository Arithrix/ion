#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "core/params.h"

namespace ion {

// Insert and bus effects (HANDOFF §7). Like engines, effects are pure DSP:
// built and freed off the audio thread, everything below runs on it.
enum class EffectType : uint8_t { None, Compressor, Chorus, Delay, Reverb, Drive, DynamicEq, Multiband, Transient };
inline constexpr int kEffectTypes = static_cast<int>(EffectType::Transient) + 1;

struct EffectActivity {
  std::array<float, 3> levels{-120, -120, -120};  // dBFS, linked detector levels
  std::array<float, 3> changes{};                 // signed gain changes in dB
};

// Optional scratch outputs for listening to a filtered detector or one band.
// Valid only during processKeyed(). They never feed another insert or a take.
struct EffectTap {
  int band;
  float* left;
  float* right;
};

const char* effectKey(EffectType type);    // "compressor", in files
const char* effectLabel(EffectType type);  // "COMP", in the UI
EffectType effectFromKey(const char* key);
std::span<const ParamInfo> effectParams(EffectType type);

class Effect {
 public:
  virtual ~Effect() = default;
  virtual EffectType type() const = 0;
  // index into effectParams(type()); value already clamped.
  virtual void setParam(int index, float value) = 0;
  // In place, 1…kBlockSize frames.
  virtual void process(float* left, float* right, std::size_t frames) = 0;
  virtual int keyTrack() const { return -1; }
  virtual void processKeyed(float* left, float* right, std::size_t frames, const float*, const float*, EffectTap*) {
    process(left, right, frames);
  }
  virtual EffectActivity activity() const { return {}; }
  // Clears tails and envelopes (panic).
  virtual void reset() = 0;

  // On a send bus the effect is the whole return: wet only, its Mix ignored.
  virtual void setWetOnly(bool) {}
  // Tempo in BPM, every block, for tempo-synced times.
  virtual void setTempo(double) {}
  // Gain reduction in dB (≥ 0) for the meters; 0 for effects that don't compress.
  virtual float reduction() const { return 0; }
  // How many blocks of silence must come out (with silence going in) before
  // nothing is left inside: the module skips the effect after that. A delay
  // can sound silent for its whole delay time and still hold an echo.
  virtual int memoryBlocks() const { return 0; }
};

// Allocates everything up front (delay lines, reverb tank): not on the audio thread.
std::unique_ptr<Effect> createEffect(EffectType type);

}  // namespace ion
