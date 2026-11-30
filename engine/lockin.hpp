// Digital lock-in amplifier / coherent I/Q demodulator.
//
//   I =  2/N * sum x[n] cos(phi[n])
//   Q = -2/N * sum x[n] sin(phi[n])      (so x = A cos(wt + p) gives I=A cos p, Q=A sin p)
//   amplitude = hypot(I,Q), phase = atan2(Q,I)
//
// Properties
//  * The reference phase accumulator is continuous across blocks: finish()
//    never resets phase, so consecutive blocks are mutually coherent.
//  * Optional Hann weighting makes the estimate insensitive to the 2f image term
//    when the block does not hold an integer number of carrier cycles. Without
//    weighting, non-integer cycles bias amplitude/phase (see cycles_per_block()).
//  * set_delay_samples(): compensates known output->input latency in the
//    reference phase. set_trim_ppm(): compensates a measured clock-rate offset
//    between DAC and ADC domains. set_phase_offset(): fixed calibration offset.
//  * Non-finite input samples are counted in `rejected` and treated as 0;
//    samples at/above clip_threshold are counted in `clipped`.
//  * No heap allocation; O(1) memory.
#pragma once
#include "common.hpp"
#include <array>
#include <cstdint>

namespace fwi {

struct Reading {
  double i = 0, q = 0;
  std::size_t n = 0, rejected = 0, clipped = 0;
  bool valid = false;
  double amplitude() const { return std::hypot(i, q); }
  double phase() const { return std::atan2(q, i); }
  // Rotate by `radians` (positive = advance phase); used for calibration offsets.
  Reading rotated(double radians) const {
    Reading r = *this;
    const double c = std::cos(radians), s = std::sin(radians);
    r.i = i * c - q * s; r.q = i * s + q * c;
    return r;
  }
};

enum class Weighting { None, Hann };

// Shared reference oscillator (cos/sin of the detector phase).
class LockInReference {
  double hz_ = 0, rate_ = 0, trim_ = 0, offset_ = 0, delay_ = 0, phase_ = 0, step_ = 0;
  std::size_t idx_ = 0, block_ = 0;
  Weighting w_ = Weighting::None;
  bool ok_ = false;
  void recompute() noexcept { step_ = ok_ ? hz_ * (1.0 + trim_ * 1e-6) / rate_ : 0; }
public:
  bool configure(double hz, double rate) noexcept {
    ok_ = valid_carrier(hz, rate);
    hz_ = ok_ ? hz : 0; rate_ = ok_ ? rate : 0;
    recompute();
    return ok_;
  }
  bool valid() const noexcept { return ok_; }
  double hz() const noexcept { return hz_; }
  double rate() const noexcept { return rate_; }
  void set_block(std::size_t n, Weighting w) noexcept { block_ = n; w_ = (n >= 2) ? w : Weighting::None; }
  void set_trim_ppm(double ppm) noexcept { trim_ = std::isfinite(ppm) && std::fabs(ppm) < 1e5 ? ppm : 0; recompute(); }
  void set_phase_offset(double rad) noexcept { offset_ = std::isfinite(rad) ? rad : 0; }
  // The input lags the output by `d` samples, so the detector reference lags too.
  void set_delay_samples(double d) noexcept { delay_ = std::isfinite(d) ? d : 0; }
  double trim_ppm() const noexcept { return trim_; }

  // Phase (radians) the detector uses for the current sample.
  double detector_phase() const noexcept { return tau * phase_ + offset_ - tau * hz_ / (rate_ > 0 ? rate_ : 1) * delay_; }
  // Un-offset phase (what a synthesizer driving the DAC would use).
  double drive_phase() const noexcept { return tau * phase_; }
  double weight() const noexcept {
    if (w_ == Weighting::None || block_ < 2) return 1;
    const std::size_t i = idx_ < block_ ? idx_ : block_ - 1;
    return 0.5 - 0.5 * std::cos(tau * double(i) / double(block_));
  }
  void advance() noexcept { phase_ += step_; phase_ -= std::floor(phase_); ++idx_; }
  void block_boundary() noexcept { idx_ = 0; }
  void reset_phase(double cycles = 0) noexcept { phase_ = cycles - std::floor(cycles); idx_ = 0; }
  // Number of carrier cycles in a block of n samples (integer => clean rejection).
  static double cycles_per_block(double hz, double rate, std::size_t n) noexcept { return rate > 0 ? hz * double(n) / rate : 0; }
};

class LockInAccumulator {
  double i_ = 0, q_ = 0, w_ = 0;
  std::size_t n_ = 0, rej_ = 0, clip_ = 0;
public:
  static constexpr double clip_threshold = 0.999;
  void add(double x, double c, double s, double w) noexcept {
    if (!std::isfinite(x)) { ++rej_; x = 0; }
    if (std::fabs(x) >= clip_threshold) ++clip_;
    i_ += w * x * c; q_ -= w * x * s; w_ += w; ++n_;
  }
  Reading finish(bool ref_ok) noexcept {
    Reading r;
    if (ref_ok && n_ && w_ > 0) { r.i = 2 * i_ / w_; r.q = 2 * q_ / w_; r.valid = true; }
    r.n = n_; r.rejected = rej_; r.clipped = clip_;
    i_ = q_ = w_ = 0; n_ = rej_ = clip_ = 0;
    return r;
  }
};

// Single-channel lock-in. Backward compatible with the original interface:
// LockIn(hz, rate), reference(), push(), finish().
class LockIn {
  LockInReference ref_;
  LockInAccumulator acc_;
public:
  LockIn(double hz, double rate) noexcept { ref_.configure(hz, rate); }
  LockInReference& reference_state() noexcept { return ref_; }
  const LockInReference& reference_state() const noexcept { return ref_; }
  bool valid() const noexcept { return ref_.valid(); }
  void set_block(std::size_t n, Weighting w) noexcept { ref_.set_block(n, w); }
  void set_trim_ppm(double p) noexcept { ref_.set_trim_ppm(p); }
  void set_delay_samples(double d) noexcept { ref_.set_delay_samples(d); }
  void set_phase_offset(double r) noexcept { ref_.set_phase_offset(r); }

  // cos of the detector phase (with delay/offset applied).
  double reference() const noexcept { return std::cos(ref_.detector_phase()); }
  // What a DAC should be driven with so that the undelayed loop returns I=A, Q=0.
  double drive() const noexcept { return std::cos(ref_.drive_phase()); }
  void push(double x) noexcept {
    const double p = ref_.detector_phase();
    acc_.add(x, std::cos(p), std::sin(p), ref_.weight());
    ref_.advance();
  }
  Reading finish() noexcept { ref_.block_boundary(); return acc_.finish(ref_.valid()); }
};

// C channels sharing one reference (cos/sin evaluated once per frame).
template <std::size_t C>
class MultiLockIn {
  static_assert(C >= 1);
  LockInReference ref_;
  std::array<LockInAccumulator, C> acc_{};
public:
  MultiLockIn(double hz, double rate) noexcept { ref_.configure(hz, rate); }
  LockInReference& reference_state() noexcept { return ref_; }
  bool valid() const noexcept { return ref_.valid(); }
  void set_block(std::size_t n, Weighting w) noexcept { ref_.set_block(n, w); }
  void push_frame(const double* frame) noexcept {  // frame[0..C)
    const double p = ref_.detector_phase(), c = std::cos(p), s = std::sin(p), w = ref_.weight();
    for (std::size_t k = 0; k < C; ++k) acc_[k].add(frame ? frame[k] : 0.0, c, s, w);
    ref_.advance();
  }
  std::array<Reading, C> finish() noexcept {
    std::array<Reading, C> out{};
    ref_.block_boundary();
    for (std::size_t k = 0; k < C; ++k) out[k] = acc_[k].finish(ref_.valid());
    return out;
  }
};

// Phase unwrapper: turns wrapped (-pi,pi] readings into a continuous phase.
// Valid while true phase changes < pi between readings.
class PhaseUnwrapper {
  double last_ = 0, out_ = 0; bool init_ = false;
public:
  double update(double wrapped) noexcept {
    if (!std::isfinite(wrapped)) return out_;
    if (!init_) { init_ = true; last_ = out_ = wrapped; return out_; }
    out_ += wrap_pi(wrapped - last_);
    last_ = wrapped;
    return out_;
  }
  double value() const noexcept { return out_; }
  void reset() noexcept { init_ = false; out_ = last_ = 0; }
};

// Original amplitude-derivative helper, retained for compatibility. The
// sensing/ layer provides the calibrated detector.
class Motion {
  double previous = 0; bool ready = false;
public:
  double update(double amplitude, double seconds) {
    if (!std::isfinite(amplitude) || !std::isfinite(seconds) || seconds <= 0) return 0;
    double v = ready ? (amplitude - previous) / seconds : 0;
    previous = amplitude; ready = true;
    return v;
  }
};

}  // namespace fwi
