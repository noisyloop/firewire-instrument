// Small fixed-state digital filters. Double precision, no allocation.
#pragma once
#include "common.hpp"
#include <array>
#include <complex>

namespace fwi {

// RBJ cookbook biquad, transposed direct form II. Invalid design parameters
// yield a pass-through filter (never NaN).
class Biquad {
  double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, z1_ = 0, z2_ = 0;
  bool design(double b0, double b1, double b2, double a0, double a1, double a2) noexcept {
    if (!(std::isfinite(a0) && a0 != 0)) return false;
    b0_ = b0 / a0; b1_ = b1 / a0; b2_ = b2 / a0; a1_ = a1 / a0; a2_ = a2 / a0;
    return std::isfinite(b0_ + b1_ + b2_ + a1_ + a2_);
  }
  static bool ok(double f, double rate, double q) noexcept { return valid_carrier(f, rate) && std::isfinite(q) && q > 0; }
public:
  void reset() noexcept { z1_ = z2_ = 0; }
  void passthrough() noexcept { b0_ = 1; b1_ = b2_ = a1_ = a2_ = 0; reset(); }
  bool lowpass(double f, double rate, double q = 0.70710678118) noexcept {
    if (!ok(f, rate, q)) { passthrough(); return false; }
    const double w = tau * f / rate, c = std::cos(w), al = std::sin(w) / (2 * q);
    return design((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al) || (passthrough(), false);
  }
  bool highpass(double f, double rate, double q = 0.70710678118) noexcept {
    if (!ok(f, rate, q)) { passthrough(); return false; }
    const double w = tau * f / rate, c = std::cos(w), al = std::sin(w) / (2 * q);
    return design((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al) || (passthrough(), false);
  }
  bool bandpass(double f, double rate, double q) noexcept {  // constant 0 dB peak gain
    if (!ok(f, rate, q)) { passthrough(); return false; }
    const double w = tau * f / rate, c = std::cos(w), al = std::sin(w) / (2 * q);
    return design(al, 0, -al, 1 + al, -2 * c, 1 - al) || (passthrough(), false);
  }
  bool notch(double f, double rate, double q) noexcept {
    if (!ok(f, rate, q)) { passthrough(); return false; }
    const double w = tau * f / rate, c = std::cos(w), al = std::sin(w) / (2 * q);
    return design(1, -2 * c, 1, 1 + al, -2 * c, 1 - al) || (passthrough(), false);
  }
  double process(double x) noexcept {
    if (!std::isfinite(x)) x = 0;
    const double y = b0_ * x + z1_;
    z1_ = b1_ * x - a1_ * y + z2_;
    z2_ = b2_ * x - a2_ * y;
    return y;
  }
  // Magnitude response at frequency f (for tests and documentation).
  double magnitude_at(double f, double rate) const noexcept {
    const double w = tau * f / rate;
    const std::complex<double> e1 = std::polar(1.0, -w), e2 = std::polar(1.0, -2 * w);
    return std::abs((b0_ + b1_ * e1 + b2_ * e2) / (1.0 + a1_ * e1 + a2_ * e2));
  }
};

// y[n] = x[n] - x[n-1] + R y[n-1]; removes DC / very-low-frequency offset.
class DcBlocker {
  double r_, x1_ = 0, y1_ = 0;
public:
  explicit DcBlocker(double r = 0.995) noexcept : r_(std::isfinite(r) && r > 0 && r < 1 ? r : 0.995) {}
  double process(double x) noexcept {
    if (!std::isfinite(x)) x = 0;
    const double y = x - x1_ + r_ * y1_;
    x1_ = x; y1_ = y;
    return y;
  }
  void reset() noexcept { x1_ = y1_ = 0; }
};

// Exponential moving average with time-constant in samples.
class OnePole {
  double a_ = 1, y_ = 0; bool init_ = false;
public:
  explicit OnePole(double tau_samples = 1) noexcept { set_tau(tau_samples); }
  void set_tau(double s) noexcept { a_ = (std::isfinite(s) && s > 1) ? 1.0 - std::exp(-1.0 / s) : 1.0; }
  double process(double x) noexcept {
    if (!std::isfinite(x)) return y_;
    if (!init_) { y_ = x; init_ = true; } else y_ += a_ * (x - y_);
    return y_;
  }
  double value() const noexcept { return y_; }
  void reset() noexcept { init_ = false; y_ = 0; }
};

// Boxcar mean over the last M samples; O(1) per sample. Sum is recomputed on
// wrap to stop floating-point drift from accumulating.
template <std::size_t M>
class MovingAverage {
  static_assert(M >= 1);
  std::array<double, M> b_{};
  std::size_t i_ = 0, n_ = 0;
  double sum_ = 0;
public:
  double process(double x) noexcept {
    if (!std::isfinite(x)) x = 0;
    if (n_ < M) { ++n_; } else { sum_ -= b_[i_]; }
    b_[i_] = x; sum_ += x;
    if (++i_ == M) { i_ = 0; double s = 0; for (double v : b_) s += v; if (n_ == M) sum_ = s; }
    return sum_ / double(n_);
  }
  bool full() const noexcept { return n_ == M; }
  void reset() noexcept { b_.fill(0); i_ = n_ = 0; sum_ = 0; }
};

}  // namespace fwi
