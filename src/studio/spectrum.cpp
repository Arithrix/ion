#include "studio/spectrum.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <stdexcept>

namespace ion {
SpectrumTap::SpectrumTap() : queue_(std::make_unique<Queue>()) {
  static_assert(std::atomic<uint64_t>::is_always_lock_free);
}
uint64_t SpectrumTap::listen(int scope, SpectrumPoint point) {
  if (scope < 0 || scope >= kScopeCount || point > SpectrumPoint::Output)
    throw std::invalid_argument("Unknown spectrum source");
  stop();
  uint64_t id = (++generation_ << 16) | static_cast<uint64_t>(1 + scope * 3 + static_cast<int>(point));
  request_.store(id, std::memory_order_release);
  return id;
}
void SpectrumTap::stop() noexcept {
  request_.store(0, std::memory_order_release);
  while (queue_->pop()) {
  }
}
SpectrumTap::Request SpectrumTap::request() const noexcept {
  const auto id = request_.load(std::memory_order_acquire);
  if (!id) return {};
  const auto key = static_cast<int>(id & 0xffff) - 1;
  return {id, key / 3, static_cast<SpectrumPoint>(key % 3)};
}
void SpectrumTap::capture(Request request, const float* left, const float* right, const float* params) noexcept {
  if (!request.id) return;
  Block block;
  block.id = request.id;
  block.sequence = ++sequence_;
  std::copy_n(left, kBlockSize, block.left.begin());
  std::copy_n(right, kBlockSize, block.right.begin());
  if (params)
    std::copy_n(params, kMixerParamCount, block.params.begin());
  else
    block.params.fill(0);
  queue_->push(block);
}
std::optional<SpectrumTap::Block> SpectrumTap::pop() noexcept {
  const auto id = request_.load(std::memory_order_relaxed);
  while (auto b = queue_->pop())
    if (b->id == id) return b;
  return {};
}

double SpectrumBin::power(SpectrumChannel mode) const noexcept {
  switch (mode) {
    case SpectrumChannel::Stereo:
      return (left + right) * .5;
    case SpectrumChannel::Mid:
      return mid;
    case SpectrumChannel::Side:
      return side;
    case SpectrumChannel::Left:
      return left;
    case SpectrumChannel::Right:
      return right;
  }
  return 0;
}
SpectrumBin& SpectrumBin::operator+=(const SpectrumBin& other) noexcept {
  left += other.left;
  right += other.right;
  mid += other.mid;
  side += other.side;
  return *this;
}
SpectrumBin SpectrumBin::scaled(double gain) const noexcept {
  return {left * gain, right * gain, mid * gain, side * gain};
}

double powerDb(double p) noexcept {
  return p > 0 && std::isfinite(p) ? std::max(-144., 10 * std::log10(p)) : -144.;
}
SpectrumPeak spectrumPeak(const SpectrumBins& data, SpectrumChannel mode, double lowHz, double highHz) {
  if (!std::isfinite(lowHz) || !std::isfinite(highHz) || lowHz > highHz || highHz < 0 || lowHz > kSampleRate / 2)
    return {};
  const auto a = static_cast<std::size_t>(std::ceil(std::max(lowHz, 0.) / kBinHz));
  const auto b = static_cast<std::size_t>(std::floor(std::min(highHz, kSampleRate * .5) / kBinHz));
  double best = 0;
  std::size_t peak = 0;
  for (std::size_t i = a; i <= b; ++i) {
    const auto p = data[i].power(mode);
    // For a Nyquist-only input, the Hann sidelobe in the adjacent bin
    // has equal one-sided amplitude. Prefer the actual edge in that tie.
    if (p > best || (i + 1 == data.size() && p > 0 && p >= best * (1 - 1e-12))) {
      best = p;
      peak = i;
    }
  }
  const double level = powerDb(best);
  if (level <= -144) return {};
  double offset = 0, gain = 0;
  // Log-parabolic interpolation of local maxima between FFT bin centres.
  if (peak > 0 && peak + 1 < data.size()) {
    const double before = powerDb(data[peak - 1].power(mode));
    const double after = powerDb(data[peak + 1].power(mode));
    const double curvature = before + after - 2 * level;
    if (curvature < -1e-6 && level >= before && level >= after) {
      offset = .5 * (before - after) / curvature;
      gain = .25 * (after - before) * offset;
    }
  }
  return {std::clamp((static_cast<double>(peak) + offset) * kBinHz, lowHz, highHz), level + gain};
}
double spectrumDb(const SpectrumBins& data, SpectrumChannel mode, double lowHz, double highHz) {
  if (!std::isfinite(lowHz) || !std::isfinite(highHz) || highHz < lowHz || lowHz > kSampleRate / 2 || highHz < 0)
    return -144;
  const double start = std::max(0., lowHz) / kBinHz;
  const double end = std::min(kSampleRate * .5, highHz) / kBinHz;
  const auto first = static_cast<std::size_t>(std::ceil(start));
  const auto last = static_cast<std::size_t>(end);
  if (first > last) {
    double width = (start + end) * .5 - static_cast<double>(last);
    return powerDb(std::lerp(data[last].power(mode), data[first].power(mode), width));
  }
  double maximum = 0;
  for (std::size_t i = first; i <= last; ++i) maximum = std::max(maximum, data[i].power(mode));
  return powerDb(maximum);
}

struct SpectrumWindow::State {
  static constexpr std::size_t N = kSpectrumSize;
  using Complex = std::complex<double>;
  std::array<Complex, N> input{}, work{};
  std::array<Complex, N / 2> roots{};
  std::array<double, N> window{};
  std::array<std::size_t, N> reverse{};
  SpectrumBins bins{};
  std::array<float, kMixerParamCount> params{};
  std::size_t head = 0, count = 0;
  uint64_t since = 0, id = 0, sequence = 0, gaps = 0;
  double elapsed = 0;

  State() {
    static_assert((N & (N - 1)) == 0);
    constexpr double step = 2 * std::numbers::pi / N;
    for (std::size_t i = 0; i < N; ++i) {
      const double angle = static_cast<double>(i) * step;
      if (i < roots.size()) roots[i] = std::polar(1., -angle);
      window[i] = .5 - .5 * std::cos(angle);
      reverse[i] = reverse[i / 2] / 2 + (i & 1) * (N / 2);
    }
  }

  void fft() {
    for (std::size_t i = 0; i < N; ++i) work[reverse[i]] = input[(head + i) % N] * window[i];
    for (std::size_t size = 2; size <= N; size *= 2) {
      const std::size_t half = size / 2;
      for (std::size_t pos = 0; pos < N; pos += size) {
        for (std::size_t i = 0; i < half; ++i) {
          const Complex a = work[pos + i];
          const Complex b = work[pos + i + half] * roots[i * (N / size)];
          work[pos + i] = a + b;
          work[pos + i + half] = a - b;
        }
      }
    }
    // Hermitian symmetry recovers both real spectra from one complex FFT.
    for (std::size_t i = 0; i < bins.size(); ++i) {
      const Complex a = work[i], b = std::conj(work[(N - i) % N]);
      const double scale = i == 0 || i == N / 2 ? 1. / N : 2. / N;
      const Complex left = (a + b) * scale;
      const Complex right = (a - b) * Complex(0., -scale);
      bins[i] = {std::norm(left), std::norm(right), .25 * std::norm(left + right), .25 * std::norm(left - right)};
    }
    elapsed = static_cast<double>(since) / kSampleRate;
    since = 0;
  }
};
SpectrumWindow::SpectrumWindow() : state_(std::make_unique<State>()) {}
SpectrumWindow::~SpectrumWindow() = default;
void SpectrumWindow::clear() noexcept {
  auto& s = *state_;
  s.head = s.count = s.since = s.id = s.sequence = s.gaps = 0;
  s.elapsed = 0;
  s.input.fill({});
  s.bins.fill({});
  s.params.fill(0);
}
void SpectrumWindow::feed(float left, float right) noexcept {
  auto& s = *state_;
  s.input[s.head] = {std::isfinite(left) ? left : 0.f, std::isfinite(right) ? right : 0.f};
  s.head = (s.head + 1) % kSpectrumSize;
  s.count = std::min(kSpectrumSize, s.count + 1);
  ++s.since;
}
void SpectrumWindow::transform() {
  state_->fft();
}
const SpectrumBins& SpectrumWindow::bins() const {
  return state_->bins;
}
const std::array<float, kMixerParamCount>& SpectrumWindow::params() const {
  return state_->params;
}
std::size_t SpectrumWindow::buffered() const noexcept {
  return state_->count;
}
uint64_t SpectrumWindow::gaps() const noexcept {
  return state_->gaps;
}
double SpectrumWindow::elapsed() const noexcept {
  return state_->elapsed;
}
bool SpectrumWindow::update(SpectrumTap& tap) {
  auto& s = *state_;
  const auto id = tap.request().id;
  if (s.id != id) {
    clear();
    s.id = id;
  }
  if (!id) return false;
  // Cap work per display refresh even if an offline producer outruns us.
  for (int i = 0; i < 256; ++i) {
    auto block = tap.pop();
    if (!block) break;
    if (s.sequence && block->sequence != s.sequence + 1) {
      s.count = s.head = s.since = 0;
      s.bins.fill({});
      ++s.gaps;
    }
    s.sequence = block->sequence;
    s.params = block->params;
    for (std::size_t k = 0; k < kBlockSize; ++k) feed(block->left[k], block->right[k]);
  }
  if (s.count != kSpectrumSize || s.since < kSpectrumHop / 2) return false;
  transform();
  return true;
}

void SpectrumAnalysis::push(float l, float r) {
  window_.feed(l, r);
  if (++pending_ != kSpectrumHop) return;
  pending_ = 0;
  window_.transform();
  const auto& bins = window_.bins();
  for (std::size_t i = 0; i < bins.size(); ++i) (*sum_)[i] += bins[i];
}
void SpectrumAnalysis::append(const float* data, std::size_t frames) {
  if (finished_) throw std::logic_error("Spectrum analysis already finished");
  for (std::size_t i = 0; i < frames; ++i) push(data[2 * i], data[2 * i + 1]);
  frames_ += static_cast<int64_t>(frames);
}
SpectrumReport SpectrumAnalysis::finish(double gainDb) {
  if (!std::isfinite(gainDb)) throw std::invalid_argument("Invalid spectral gain");
  if (!finished_ && frames_) {
    const auto pad = kSpectrumSize - kSpectrumHop + (kSpectrumHop - pending_) % kSpectrumHop;
    for (std::size_t i = 0; i < pad; ++i) push(0, 0);
  }
  finished_ = true;
  SpectrumReport report;
  report.frames = frames_;
  constexpr std::array edges{0.,    20.,   60.,   120.,   250.,   500.,   1000.,
                             2000., 4000., 8000., 12000., 16000., 20000., 24000.};
  for (std::size_t i = 1; i < edges.size(); ++i) report.bands.push_back({edges[i - 1], edges[i], {}});
  // With peak-amplitude normalization, the sum of one-sided powers is
  // 8/N times the windowed time-domain energy. Four squared Hann windows
  // add to 1.5, so the complete sum is 3/hop times the original energy.
  const double scale = frames_ ? kSpectrumHop * std::pow(10., gainDb / 10.) / (3. * static_cast<double>(frames_)) : 0.;
  std::size_t band = 0;
  for (std::size_t i = 0; i < sum_->size(); ++i) {
    double hz = static_cast<double>(i) * kBinHz;
    while (band + 1 < report.bands.size() && hz >= report.bands[band].highHz) ++band;
    const double edge = i == 0 || i + 1 == sum_->size() ? 2 : 1;
    const auto energy = (*sum_)[i].scaled(scale * edge);
    report.bands[band].energy += energy;
    report.total += energy;
  }
  return report;
}

}  // namespace ion
