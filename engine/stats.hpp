// Block statistics: RMS, peak, SNR, clipping/overload detection, running
// statistics and noise-floor measurement.
#pragma once
#include "common.hpp"
#include <algorithm>

namespace fwi {

struct BlockStats {
  double mean = 0, rms = 0, ac_rms = 0, peak = 0;  // peak = max |x|
  std::size_t n = 0, nonfinite = 0;
};

inline BlockStats block_stats(const double* x, std::size_t n) noexcept {
  BlockStats s;
  if (!x) return s;
  double sum = 0, sq = 0;
  for (std::size_t i = 0; i < n; ++i) {
    if (!std::isfinite(x[i])) { ++s.nonfinite; continue; }
    sum += x[i]; sq += x[i] * x[i]; s.peak = std::max(s.peak, std::fabs(x[i])); ++s.n;
  }
  if (s.n) { s.mean = sum / double(s.n); s.rms = std::sqrt(sq / double(s.n)); s.ac_rms = std::sqrt(std::max(0.0, sq / double(s.n) - s.mean * s.mean)); }
  return s;
}

struct ClipReport {
  std::size_t clipped = 0, longest_run = 0;
  bool clipping = false;  // true if a run >= min_run samples at/above threshold
  bool near_full_scale = false;
};
// Digital clipping: consecutive samples at/above `threshold` (fraction of full
// scale). A single sample near full scale is a peak, not necessarily a clip.
inline ClipReport detect_clipping(const double* x, std::size_t n, double threshold = 0.999, std::size_t min_run = 2) noexcept {
  ClipReport r; std::size_t run = 0;
  if (!x) return r;
  for (std::size_t i = 0; i < n; ++i) {
    if (std::isfinite(x[i]) && std::fabs(x[i]) >= threshold) { ++r.clipped; r.longest_run = std::max(r.longest_run, ++run); }
    else run = 0;
    if (std::isfinite(x[i]) && std::fabs(x[i]) >= 0.9) r.near_full_scale = true;
  }
  r.clipping = r.longest_run >= min_run;
  return r;
}

// Fit a tone of known frequency (least squares, via coherent I/Q with the
// given reference) and compare fitted power to residual power. Works for any
// number of cycles because the residual includes whatever the fit misses; for
// non-integer cycles the fit is biased, so choose blocks with integer cycles
// when SNR accuracy matters.
struct ToneSnr { double signal_rms = 0, residual_rms = 0, snr_db = -300; };
inline ToneSnr tone_snr(const double* x, std::size_t n, double hz, double rate) noexcept {
  ToneSnr r;
  if (!x || n < 2 || !valid_carrier(hz, rate)) return r;
  double ci = 0, cq = 0, cc = 0, ss = 0, cs = 0;
  for (std::size_t k = 0; k < n; ++k) {
    const double p = tau * hz * double(k) / rate, c = std::cos(p), s = std::sin(p), v = std::isfinite(x[k]) ? x[k] : 0;
    ci += v * c; cq += v * s; cc += c * c; ss += s * s; cs += c * s;
  }
  const double det = cc * ss - cs * cs;
  if (std::fabs(det) < 1e-12) return r;
  const double a = (ci * ss - cq * cs) / det, b = (cq * cc - ci * cs) / det;  // x ~ a cos + b sin
  double res = 0;
  for (std::size_t k = 0; k < n; ++k) {
    const double p = tau * hz * double(k) / rate, v = std::isfinite(x[k]) ? x[k] : 0, e = v - a * std::cos(p) - b * std::sin(p);
    res += e * e;
  }
  r.signal_rms = std::hypot(a, b) / std::sqrt(2.0);
  r.residual_rms = std::sqrt(res / double(n));
  r.snr_db = r.residual_rms > 0 ? db20(r.signal_rms / r.residual_rms) : 300;
  return r;
}

// Welford running mean/variance.
class RunningStats {
  std::size_t n_ = 0; double mean_ = 0, m2_ = 0;
public:
  void push(double x) noexcept { if (!std::isfinite(x)) return; ++n_; const double d = x - mean_; mean_ += d / double(n_); m2_ += d * (x - mean_); }
  std::size_t count() const noexcept { return n_; }
  double mean() const noexcept { return mean_; }
  double variance() const noexcept { return n_ > 1 ? m2_ / double(n_ - 1) : 0; }
  double stddev() const noexcept { return std::sqrt(variance()); }
  void reset() noexcept { n_ = 0; mean_ = m2_ = 0; }
};

// Noise floor of an idle input: accumulates over many blocks; reports DC,
// RMS and dBFS. Call push_block() with output disabled.
class NoiseFloor {
  std::size_t n_ = 0; double sum_ = 0, sq_ = 0, peak_ = 0;
public:
  void push_block(const double* x, std::size_t n) noexcept {
    if (!x) return;
    for (std::size_t i = 0; i < n; ++i) if (std::isfinite(x[i])) { sum_ += x[i]; sq_ += x[i] * x[i]; peak_ = std::max(peak_, std::fabs(x[i])); ++n_; }
  }
  std::size_t samples() const noexcept { return n_; }
  double dc() const noexcept { return n_ ? sum_ / double(n_) : 0; }
  double rms() const noexcept { return n_ ? std::sqrt(sq_ / double(n_)) : 0; }
  double ac_rms() const noexcept { return n_ ? std::sqrt(std::max(0.0, sq_ / double(n_) - dc() * dc())) : 0; }
  double peak() const noexcept { return peak_; }
  double rms_dbfs() const noexcept { return db20(ac_rms()); }
};

}  // namespace fwi
