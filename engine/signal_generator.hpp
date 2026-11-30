// Reference generators, sweeps and chirps.
//
// Design notes
//  * Phase is derived from an integer sample index (Sweep) or a wrapped double
//    accumulator (ReferenceGenerator), so a sweep never accumulates error.
//  * Square and triangle are naive (not band limited): harmonics above Nyquist
//    alias. Use sine for sensing; use the others only for stimulus/diagnostics
//    well below Nyquist/3 or where aliasing is acceptable.
//  * Invalid parameters produce silence, never NaN.
#pragma once
#include "common.hpp"
#include <algorithm>
#include <cstdint>

namespace fwi {

enum class Wave { Sine, Square, Triangle };

class ReferenceGenerator {
  double phase_ = 0;  // cycles, [0,1)
public:
  double amplitude = 0.1;  // linear full-scale fraction; keep small for sensing
  void reset(double phase_cycles = 0) noexcept { phase_ = phase_cycles - std::floor(phase_cycles); }
  double phase() const noexcept { return phase_; }
  double next(Wave w, double hz, double rate) noexcept {
    if (!valid_carrier(hz, rate) || !std::isfinite(amplitude)) return 0;
    double x;
    switch (w) {
      case Wave::Sine: x = std::sin(tau * phase_); break;
      case Wave::Square: x = phase_ < 0.5 ? 1.0 : -1.0; break;
      default: x = phase_ < 0.25 ? 4 * phase_ : (phase_ < 0.75 ? 2 - 4 * phase_ : 4 * phase_ - 4); break;
    }
    phase_ += hz / rate;
    phase_ -= std::floor(phase_);
    return amplitude * x;
  }
};

enum class SweepMode { Linear, Log };

struct SweepConfig {
  double start_hz = 100, stop_hz = 20000, seconds = 1.0, rate = 48000, amplitude = 0.1;
  SweepMode mode = SweepMode::Log;
  bool valid() const noexcept {
    return valid_carrier(start_hz, rate) && valid_carrier(stop_hz, rate) && std::isfinite(seconds) && seconds > 0 &&
           std::isfinite(amplitude) && amplitude >= 0 && amplitude <= 1;
  }
};

// Linear or logarithmic chirp, closed-form phase, phase continuous.
//   linear: phi(t) = f0 t + (f1-f0) t^2 / (2T)
//   log:    phi(t) = f0 T (k^(t/T) - 1) / ln k, k = f1/f0   (linear if |ln k| tiny)
// Descending sweeps (stop < start) are supported.
class Sweep {
  SweepConfig c_;
  std::uint64_t n_ = 0, total_ = 0;
  bool ok_ = false;
public:
  Sweep() = default;
  explicit Sweep(const SweepConfig& c) noexcept { configure(c); }
  bool configure(const SweepConfig& c) noexcept {
    c_ = c; ok_ = c.valid(); n_ = 0;
    total_ = ok_ ? static_cast<std::uint64_t>(std::llround(c.seconds * c.rate)) : 0;
    return ok_;
  }
  bool valid() const noexcept { return ok_; }
  bool done() const noexcept { return !ok_ || n_ >= total_; }
  std::uint64_t length() const noexcept { return total_; }
  std::uint64_t position() const noexcept { return n_; }
  void rewind() noexcept { n_ = 0; }

  double phase_cycles_at(double t) const noexcept {
    const double T = c_.seconds, f0 = c_.start_hz, f1 = c_.stop_hz;
    if (c_.mode == SweepMode::Log) {
      const double lk = std::log(f1 / f0);
      if (std::fabs(lk) > 1e-9) return f0 * T * std::expm1(lk * t / T) / lk;
    }
    return f0 * t + (f1 - f0) * t * t / (2 * T);
  }
  double frequency_at(double t) const noexcept {
    const double T = c_.seconds, f0 = c_.start_hz, f1 = c_.stop_hz;
    t = std::clamp(t, 0.0, T);
    if (c_.mode == SweepMode::Log) return f0 * std::exp(std::log(f1 / f0) * t / T);
    return f0 + (f1 - f0) * t / T;
  }
  double current_hz() const noexcept { return ok_ ? frequency_at(double(n_) / c_.rate) : 0; }
  // After the sweep ends, returns 0.
  double next() noexcept {
    if (done()) return 0;
    const double ph = phase_cycles_at(double(n_) / c_.rate);
    ++n_;
    return c_.amplitude * std::sin(tau * (ph - std::floor(ph)));
  }
};

// Stepped (dwell) frequency list for characterization: fixed frequency per step,
// with a sample count per step. Used by the experiment runner for frequency
// response measurements, where each step is analysed coherently.
struct SteppedFrequencies {
  double start_hz = 100, stop_hz = 20000;
  int steps = 20;
  SweepMode spacing = SweepMode::Log;
  double at(int i) const noexcept {
    if (steps < 1 || i < 0 || i >= steps) return 0;
    if (steps == 1) return start_hz;
    const double u = double(i) / (steps - 1);
    return spacing == SweepMode::Log ? start_hz * std::pow(stop_hz / start_hz, u) : start_hz + (stop_hz - start_hz) * u;
  }
};

}  // namespace fwi
