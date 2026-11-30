// Baseline calibration: learn the quiescent I/Q response and noise floor from a
// run of readings taken while nothing nearby moves.
//
// Robustness: the estimate uses the median and MAD to find outliers (start-up
// transients, a bump of the table) and then averages the inliers, so a few bad
// blocks cannot inflate the noise floor and desensitise every detector built
// on it. (A single transient block once inflated sigma 3.9x in testing.)
//
// Units: everything downstream is expressed in "sigma" (per-component noise
// standard deviation of I or Q), so thresholds do not depend on absolute gain.
// Sigma is NOT a physical distance or field strength.
#pragma once
#include "../engine/lockin.hpp"
#include "../engine/stats.hpp"
#include <algorithm>
#include <array>
#include <complex>

namespace fwi {

using cplx = std::complex<double>;

struct Calibration {
  cplx z0{0, 0};       // quiescent I + jQ
  double sigma = 0;    // per-component noise std (floored at min_sigma)
  std::size_t n = 0, skipped = 0, outliers = 0;
  bool valid = false;  // enough clean blocks collected
  bool stable = true;  // false if first-half/second-half means disagree (something moved or drifted)
  double amplitude() const { return std::abs(z0); }
};

class Calibrator {
public:
  static constexpr std::size_t kMax = 256;   // fixed storage: bounded memory, no heap
private:
  std::size_t need_, got_ = 0, skipped_ = 0;
  double min_sigma_;
  std::array<double, kMax> i_{}, q_{};

  static double median(std::array<double, kMax>& tmp, std::size_t n) noexcept {
    std::sort(tmp.begin(), tmp.begin() + static_cast<std::ptrdiff_t>(n));
    return n % 2 ? tmp[n / 2] : 0.5 * (tmp[n / 2 - 1] + tmp[n / 2]);
  }
public:
  // need is clamped to [8, kMax]. min_sigma is the quantisation/ADC floor in the
  // same units as the readings.
  explicit Calibrator(std::size_t need = 100, double min_sigma = 1e-9) noexcept
      : need_(std::clamp<std::size_t>(need, 8, kMax)), min_sigma_(std::isfinite(min_sigma) && min_sigma > 0 ? min_sigma : 1e-9) {}

  // Blocks that are invalid, clipped or contain rejected/non-finite samples are skipped.
  void push(const Reading& r) noexcept {
    if (ready()) return;
    if (!r.valid || r.clipped || r.rejected || !std::isfinite(r.i) || !std::isfinite(r.q)) { ++skipped_; return; }
    i_[got_] = r.i; q_[got_] = r.q; ++got_;
  }
  bool ready() const noexcept { return got_ >= need_; }
  std::size_t collected() const noexcept { return got_; }
  std::size_t skipped() const noexcept { return skipped_; }

  Calibration result() const noexcept {
    Calibration c; c.n = got_; c.skipped = skipped_; c.valid = ready();
    if (!c.valid) { c.sigma = min_sigma_; return c; }
    std::array<double, kMax> t{};
    // Robust centre and scale (MAD * 1.4826 = sigma for Gaussian noise).
    t = i_; const double mi = median(t, got_);
    t = q_; const double mq = median(t, got_);
    for (std::size_t k = 0; k < got_; ++k) t[k] = std::fabs(i_[k] - mi);
    const double madi = median(t, got_);
    for (std::size_t k = 0; k < got_; ++k) t[k] = std::fabs(q_[k] - mq);
    const double madq = median(t, got_);
    const double s0 = std::max(min_sigma_, 1.4826 * 0.5 * (madi + madq));
    // Inlier statistics: within 5 robust-sigma of the median on both axes.
    RunningStats ri, rq, ha_i, ha_q, hb_i, hb_q;
    std::size_t kept = 0;
    for (std::size_t k = 0; k < got_; ++k) {
      if (std::fabs(i_[k] - mi) > 5 * s0 || std::fabs(q_[k] - mq) > 5 * s0) { ++c.outliers; continue; }
      ri.push(i_[k]); rq.push(q_[k]); ++kept;
      (k < got_ / 2 ? ha_i : hb_i).push(i_[k]); (k < got_ / 2 ? ha_q : hb_q).push(q_[k]);
    }
    c.z0 = {ri.mean(), rq.mean()};
    c.sigma = std::max(min_sigma_, std::sqrt(0.5 * (ri.variance() + rq.variance())));
    // Stability: first-half vs second-half inlier means must agree within statistical expectation.
    const double h = std::max(1.0, double(kept) / 2);
    const double tol = 4.0 * c.sigma * std::sqrt(2.0 / h) * 1.5 + 1e-15;
    c.stable = std::abs(cplx(ha_i.mean() - hb_i.mean(), ha_q.mean() - hb_q.mean())) <= tol && c.outliers * 10 <= got_;
    return c;
  }
  void reset() noexcept { got_ = skipped_ = 0; }
};

}  // namespace fwi
