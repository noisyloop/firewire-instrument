// Movement detection from lock-in readings.
//
// All quantities are in sigma units (see calibration.hpp). Nothing here is a
// physical distance, velocity (m/s) or spatial direction. "Approach/Retreat"
// is only reported after the sign convention has been taught
// (set_approach_sign), because the sign of the coupling change depends on the
// physical geometry and is not known a priori.
#pragma once
#include "calibration.hpp"
#include <array>

namespace fwi {

enum class Direction { None, Unknown, Approach, Retreat };

struct MotionConfig {
  double intensity_tau_s = 0.08;  // smoothing of per-block change magnitude
  double on_threshold = 2.6;      // noise-only intensity has mean ~1.25 (Rayleigh); see tests
  double off_threshold = 1.9;     // hysteresis
  int on_blocks = 3, off_blocks = 12;  // debounce
  // Slope channel: least-squares slope of coupling over ~0.32 s (32 blocks @100 Hz). Much better SNR than the
  // per-block change for slow movement (noise slope std ~ 2 sigma/s at 100 blocks/s). Also gates direction.
  double rate_on_threshold = 10.0;   // sigma/s  (~5 noise-sigma of the slope estimate)
  double rate_off_threshold = 5.0;
};

struct MotionState {
  bool moving = false;
  double intensity = 0;      // smoothed |dz| / (sigma sqrt2); noise-only mean ~1.25
  double coupling = 0;       // signed projection of (z - z0) on the baseline phasor, in sigma
  double coupling_rate = 0;  // least-squares slope of coupling, sigma/s
  Direction direction = Direction::None;
};

class MotionDetector {
  static constexpr std::size_t W = 32;  // slope window (blocks)
  MotionConfig c_;
  cplx prev_{0, 0}; bool have_prev_ = false;
  double intensity_ = 0; bool moving_ = false; int on_ = 0, off_ = 0;
  std::array<double, W> ring_{}; std::size_t head_ = 0, count_ = 0;
  int approach_sign_ = 0;
public:
  explicit MotionDetector(const MotionConfig& c = {}) noexcept : c_(c) {}
  void set_approach_sign(int s) noexcept { approach_sign_ = s > 0 ? 1 : (s < 0 ? -1 : 0); }
  int approach_sign() const noexcept { return approach_sign_; }
  bool moving() const noexcept { return moving_; }

  // Quality-flagged blocks (valid=false) hold state: they neither start nor stop motion.
  MotionState update(const cplx& z, double coupling_sigma, double sigma, double dt, bool valid) noexcept {
    MotionState s;
    if (valid && sigma > 0 && dt > 0 && std::isfinite(coupling_sigma)) {
      if (have_prev_) {
        const double step = std::abs(z - prev_) / (sigma * 1.41421356237);
        const double a = 1.0 - std::exp(-dt / std::max(c_.intensity_tau_s, 1e-6));
        intensity_ += a * (step - intensity_);
      }
      prev_ = z; have_prev_ = true;
      ring_[head_] = coupling_sigma; head_ = (head_ + 1) % W; count_ = std::min(count_ + 1, W);
    }
    s.intensity = intensity_; s.coupling = coupling_sigma;
    // Least-squares slope over the window (oldest -> newest).
    if (count_ >= W && dt > 0) {   // full window only: slope noise at n=8 is ~15 sigma/s vs ~2 at n=32
      const std::size_t n = count_, start = (head_ + W - n) % W;
      double sx = 0, sy = 0, sxx = 0, sxy = 0;
      for (std::size_t k = 0; k < n; ++k) { const double x = double(k), y = ring_[(start + k) % W]; sx += x; sy += y; sxx += x * x; sxy += x * y; }
      const double den = double(n) * sxx - sx * sx;
      if (den > 0) s.coupling_rate = (double(n) * sxy - sx * sy) / den / dt;
    }
    if (valid && sigma > 0 && dt > 0) {
      const bool fast_on = intensity_ > c_.on_threshold, slow_on = std::fabs(s.coupling_rate) > c_.rate_on_threshold;
      const bool still = intensity_ < c_.off_threshold && std::fabs(s.coupling_rate) < c_.rate_off_threshold;
      if (!moving_) { if (fast_on || slow_on) { if (++on_ >= c_.on_blocks) { moving_ = true; on_ = off_ = 0; } } else on_ = 0; }
      else { if (still) { if (++off_ >= c_.off_blocks) { moving_ = false; off_ = on_ = 0; } } else off_ = 0; }
    }
    s.moving = moving_;
    if (moving_ && std::fabs(s.coupling_rate) > c_.rate_on_threshold)
      s.direction = approach_sign_ == 0 ? Direction::Unknown : ((s.coupling_rate * approach_sign_ > 0) ? Direction::Approach : Direction::Retreat);
    return s;
  }
  void reset() noexcept { have_prev_ = false; intensity_ = 0; moving_ = false; on_ = off_ = 0; head_ = count_ = 0; ring_.fill(0); }
};

}  // namespace fwi
