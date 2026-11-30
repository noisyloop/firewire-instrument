// SensingPipeline: Reading -> calibrated movement / presence / gesture state.
//
//   Calibrating --(N clean blocks)--> Running
//
// Per-block call:  state = pipeline.update(reading, block_seconds)
//
// Quality handling: blocks that are invalid, clipped or contain non-finite
// samples are flagged (state.quality != Ok), do not move detector state, and
// do not adapt the baseline.
#pragma once
#include "baseline.hpp"
#include "gesture.hpp"
#include "motion.hpp"
#include "presence.hpp"

namespace fwi {

enum class Quality { Ok, Calibrating, Invalid, Clipped, Rejected };
inline const char* to_string(Quality q) noexcept {
  switch (q) { case Quality::Ok: return "ok"; case Quality::Calibrating: return "calibrating"; case Quality::Invalid: return "invalid";
    case Quality::Clipped: return "clipped"; case Quality::Rejected: return "nonfinite"; }
  return "?";
}

struct SensingConfig {
  std::size_t settle_blocks = 3;         // discarded at start (DAC/ADC/delay-line start-up transients)
  std::size_t calibration_blocks = 100;  // 1 s at 100 blocks/s
  double min_sigma = 1e-9;
  double baseline_tau_s = 30.0;
  MotionConfig motion;
  PresenceConfig presence;
  GestureConfig gesture;
  double block_rate_hz = 100;  // for repetition analysis
};

struct SensingState {
  Quality quality = Quality::Calibrating;
  bool calibrated = false, calibration_stable = true;
  double amplitude = 0, phase = 0;           // raw measurement
  double coupling_sigma = 0;                 // signed change along baseline phasor, in sigma
  double quadrature_sigma = 0;               // change orthogonal to baseline phasor (phase-like), in sigma
  double sigma = 0;                          // current noise floor estimate (per-component, same units as I/Q)
  double score = 0;                          // |z-z0|/sigma, raw
  MotionState motion;
  PresenceState presence;
  GestureEvent gesture;                      // completed==true only on the block that ends a gesture
  RepetitionResult repetition;               // refreshed every 32 blocks
  double ref_amplitude = 0;                  // |z0|
};

class SensingPipeline {
  SensingConfig c_;
  Calibrator cal_;
  AdaptiveBaseline base_;
  MotionDetector motion_;
  PresenceDetector presence_;
  GestureDetector gesture_;
  RepetitionDetector<256> rep_;
  bool calibrated_ = false, stable_ = true;
  std::size_t blocks_ = 0;
  RepetitionResult last_rep_;
  // approach teaching
  bool teaching_ = false; double teach_sum_ = 0; std::size_t teach_n_ = 0;
public:
  explicit SensingPipeline(const SensingConfig& c = {}) noexcept
      : c_(c), cal_(c.calibration_blocks, c.min_sigma), base_(c.baseline_tau_s), motion_(c.motion),
        presence_(c.presence), gesture_(c.gesture), rep_(c.block_rate_hz) {}

  bool calibrated() const noexcept { return calibrated_; }
  const AdaptiveBaseline& baseline() const noexcept { return base_; }
  void recalibrate() noexcept { cal_.reset(); calibrated_ = false; motion_.reset(); presence_.reset(); gesture_.reset(); rep_.reset(); blocks_ = 0; }

  // Guided teaching of the approach sign: call begin, let the user bring a hand
  // toward the sensor and hold, call end. Returns false (sign stays unknown) if
  // the change was too small to be trusted.
  void begin_teach_approach() noexcept { teaching_ = true; teach_sum_ = 0; teach_n_ = 0; }
  bool end_teach_approach(double min_sigma = 8.0) noexcept {
    teaching_ = false;
    if (!teach_n_) return false;
    const double m = teach_sum_ / double(teach_n_);
    if (std::fabs(m) < min_sigma) return false;
    motion_.set_approach_sign(m > 0 ? 1 : -1);
    return true;
  }
  int approach_sign() const noexcept { return motion_.approach_sign(); }

  SensingState update(const Reading& r, double dt) noexcept {
    SensingState s;
    s.amplitude = r.amplitude(); s.phase = r.phase();
    ++blocks_;
    if (!calibrated_) {
      if (blocks_ > c_.settle_blocks) cal_.push(r);
      s.quality = Quality::Calibrating;
      if (cal_.ready()) {
        const Calibration c = cal_.result();
        base_.init(c); calibrated_ = c.valid; stable_ = c.stable;
      }
      s.calibration_stable = stable_;
      return s;
    }
    s.calibrated = true; s.calibration_stable = stable_;
    s.quality = (!r.valid || !std::isfinite(r.i) || !std::isfinite(r.q)) ? Quality::Invalid : (r.rejected ? Quality::Rejected : (r.clipped ? Quality::Clipped : Quality::Ok));
    const bool good = s.quality == Quality::Ok && dt > 0;
    const cplx z(r.i, r.q), z0 = base_.z0();
    const double sg = base_.sigma(), a0 = std::abs(z0);
    s.sigma = sg; s.ref_amplitude = a0;
    if (good && sg > 0) {
      const cplx d = z - z0;
      s.score = std::abs(d) / sg;
      if (a0 > 0) {
        const cplx u = z0 / a0;  // unit phasor of baseline
        const cplx dr = d * std::conj(u);
        s.coupling_sigma = dr.real() / sg; s.quadrature_sigma = dr.imag() / sg;
      } else s.coupling_sigma = d.real() / sg;
    }
    s.motion = motion_.update(z, s.coupling_sigma, sg, dt, good);
    bool absorb = false;
    s.presence = presence_.update(s.score, dt, good, s.motion.moving, &absorb);
    if (teaching_ && good) { teach_sum_ += s.coupling_sigma; ++teach_n_; }
    if (good) {
      rep_.push(s.coupling_sigma);
      if (blocks_ % 32 == 0 && rep_.full()) last_rep_ = rep_.analyse();
      s.gesture = gesture_.update(s.motion.moving, s.coupling_sigma, s.motion.intensity, dt, motion_.approach_sign());
      const bool quiet = !presence_.present() && !s.motion.moving;
      base_.update(z, dt, quiet);
      if (absorb) { // stationary object accepted as the new baseline
        Calibration c; c.z0 = z; c.sigma = sg; c.valid = true; base_.init(c); presence_.reset();
      }
    }
    s.repetition = last_rep_;
    return s;
  }
};

// Several independent sensing channels (e.g. multiple input pairs). Reports
// per-channel states plus a coarse activity summary. The "weights" are relative
// response strengths between channels; whether they carry any spatial
// information depends on the electrode geometry and has NOT been demonstrated.
template <std::size_t C>
class MultiChannelSensing {
  std::array<SensingPipeline, C> ch_;
public:
  struct Summary {
    std::array<SensingState, C> channel{};
    std::size_t active_channels = 0, strongest = 0;
    std::array<double, C> weights{};  // normalised |coupling|; sums to 1 when any channel active
  };
  explicit MultiChannelSensing(const SensingConfig& c = {}) noexcept { for (auto& p : ch_) p = SensingPipeline(c); }
  SensingPipeline& channel(std::size_t i) noexcept { return ch_[i]; }
  Summary update(const std::array<Reading, C>& r, double dt) noexcept {
    Summary s; double tot = 0, best = -1;
    for (std::size_t k = 0; k < C; ++k) {
      s.channel[k] = ch_[k].update(r[k], dt);
      const bool act = s.channel[k].presence.present || s.channel[k].motion.moving;
      if (act) { ++s.active_channels; const double m = std::fabs(s.channel[k].coupling_sigma); s.weights[k] = m; tot += m; if (m > best) { best = m; s.strongest = k; } }
    }
    if (tot > 0) for (auto& w : s.weights) w /= tot;
    return s;
  }
};

}  // namespace fwi
