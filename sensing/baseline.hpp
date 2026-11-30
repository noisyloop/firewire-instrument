// Adaptive baseline + online noise-floor tracking.
//
// The baseline follows slow drift (thermal, gain, humidity) with time constant
// tau_s, but only while the caller says it is safe to adapt (no presence, no
// motion). The noise floor is estimated from consecutive-reading differences,
// which cancel slow drift, and only updated while quiet.
#pragma once
#include "calibration.hpp"

namespace fwi {

class AdaptiveBaseline {
  cplx z0_{0, 0};
  double sigma_ = 0, floor_ = 0, tau_s_, sigma_tau_s_;
  cplx prev_{0, 0}; bool have_prev_ = false;
  bool init_ = false;
public:
  explicit AdaptiveBaseline(double tau_s = 30.0, double sigma_tau_s = 60.0) noexcept
      : tau_s_(tau_s > 0 ? tau_s : 30.0), sigma_tau_s_(sigma_tau_s > 0 ? sigma_tau_s : 60.0) {}
  void init(const Calibration& c) noexcept { z0_ = c.z0; sigma_ = floor_ = c.sigma; init_ = c.valid; have_prev_ = false; }
  bool initialised() const noexcept { return init_; }
  cplx z0() const noexcept { return z0_; }
  double sigma() const noexcept { return sigma_; }

  // quiet=true allows adaptation. dt in seconds.
  void update(const cplx& z, double dt, bool quiet) noexcept {
    if (!init_ || !(dt > 0) || !std::isfinite(z.real()) || !std::isfinite(z.imag())) return;
    if (quiet) {
      z0_ += (1.0 - std::exp(-dt / tau_s_)) * (z - z0_);
      if (have_prev_) {
        // Consecutive noise-only readings: |dz| is Rayleigh with scale sigma*sqrt(2),
        // mean = sigma * sqrt(2) * 1.2533 = 1.7725 sigma.
        const double est = std::abs(z - prev_) / 1.7725;
        const double a = 1.0 - std::exp(-dt / sigma_tau_s_);
        // Clamp so a burst of interference cannot desensitise (or over-sensitise) the detector.
        sigma_ += a * (std::clamp(est, 0.5 * floor_, 20.0 * floor_) - sigma_);
      }
    }
    prev_ = z; have_prev_ = true;
  }
};

}  // namespace fwi
