// Gesture onset/completion and repetitive-movement (periodicity) analysis.
// "Gesture" here is a bout of detected motion; classification is coarse and
// based only on the coupling time series (no spatial information).
#pragma once
#include "../engine/fft.hpp"
#include "motion.hpp"

namespace fwi {

enum class GestureKind { Rejected, Approach, Retreat, BackAndForth, Unclassified };

struct GestureEvent {
  bool completed = false;
  GestureKind kind = GestureKind::Rejected;
  double duration_s = 0, peak_intensity = 0, net_change_sigma = 0;
  int reversals = 0;
};

struct GestureConfig {
  double min_duration_s = 0.15;   // shorter bouts are rejected as spurious
  double min_net_sigma = 6.0;     // net coupling change needed for Approach/Retreat
  double reversal_hysteresis_sigma = 4.0;  // movement must exceed this to count a direction reversal
};

class GestureDetector {
  GestureConfig c_;
  bool active_ = false;
  double t_ = 0, start_coupling_ = 0, peak_ = 0, ext_ = 0, last_coupling_ = 0;
  int reversals_ = 0, dir_ = 0;
public:
  explicit GestureDetector(const GestureConfig& c = {}) noexcept : c_(c) {}
  bool active() const noexcept { return active_; }
  // Feed every block. Returns an event with completed=true on the block that ends a bout.
  GestureEvent update(bool moving, double coupling, double intensity, double dt, int approach_sign) noexcept {
    GestureEvent e;
    if (!(dt > 0) || !std::isfinite(coupling)) return e;
    if (moving && !active_) {
      active_ = true; t_ = 0; start_coupling_ = ext_ = last_coupling_ = coupling; peak_ = intensity; reversals_ = 0; dir_ = 0;
    }
    if (active_) {
      t_ += dt; peak_ = std::max(peak_, intensity);
      // Direction reversals with hysteresis around the running extremum.
      const double h = c_.reversal_hysteresis_sigma;
      if (dir_ == 0) {
        if (coupling - start_coupling_ > h) { dir_ = 1; ext_ = coupling; }
        else if (start_coupling_ - coupling > h) { dir_ = -1; ext_ = coupling; }
      } else if (dir_ > 0) {
        if (coupling > ext_) ext_ = coupling; else if (ext_ - coupling > h) { dir_ = -1; ++reversals_; ext_ = coupling; }
      } else {
        if (coupling < ext_) ext_ = coupling; else if (coupling - ext_ > h) { dir_ = 1; ++reversals_; ext_ = coupling; }
      }
      last_coupling_ = coupling;
      if (!moving) {
        active_ = false;
        e.completed = true; e.duration_s = t_; e.peak_intensity = peak_; e.reversals = reversals_;
        e.net_change_sigma = last_coupling_ - start_coupling_;
        if (t_ < c_.min_duration_s) e.kind = GestureKind::Rejected;
        else if (reversals_ >= 2 || (reversals_ >= 1 && std::fabs(e.net_change_sigma) < c_.min_net_sigma)) e.kind = GestureKind::BackAndForth;
        else if (std::fabs(e.net_change_sigma) >= c_.min_net_sigma && approach_sign != 0)
          e.kind = (e.net_change_sigma * approach_sign > 0) ? GestureKind::Approach : GestureKind::Retreat;
        else e.kind = GestureKind::Unclassified;
      }
    }
    return e;
  }
  void reset() noexcept { active_ = false; t_ = 0; }
};

struct RepetitionResult {
  bool periodic = false;
  double hz = 0, amplitude_sigma = 0, prominence = 0;  // prominence: peak / mean of the rest of the band
};

// Looks for a dominant frequency in the coupling time series over the last N
// measurement blocks. At 100 blocks/s, N=256 gives 0.39 Hz resolution and
// 50 Hz bandwidth.
template <std::size_t N>
class RepetitionDetector {
  std::array<double, N> ring_{}; std::size_t head_ = 0, count_ = 0;
  Spectrum<N> spec_{Window::Hann};
  std::array<double, N> tmp_{};
  double rate_;
public:
  explicit RepetitionDetector(double block_rate_hz = 100) noexcept : rate_(block_rate_hz > 0 ? block_rate_hz : 100) {}
  void push(double coupling) noexcept { if (!std::isfinite(coupling)) coupling = 0; ring_[head_] = coupling; head_ = (head_ + 1) % N; count_ = std::min(count_ + 1, N); }
  bool full() const noexcept { return count_ == N; }
  RepetitionResult analyse(double lo_hz = 0.5, double hi_hz = 8.0, double min_prominence = 8.0, double min_amp_sigma = 4.0) noexcept {
    RepetitionResult r;
    if (count_ < N) return r;
    double mean = 0;
    for (std::size_t k = 0; k < N; ++k) { tmp_[k] = ring_[(head_ + k) % N]; mean += tmp_[k]; }
    mean /= double(N);
    for (auto& v : tmp_) v -= mean;
    spec_.compute(tmp_.data(), N);
    const auto pk = spec_.peak(rate_, lo_hz, hi_hz);
    if (!pk.valid) return r;
    const auto& m = spec_.magnitude();
    double rest = 0; std::size_t cnt = 0;
    for (std::size_t k = 1; k < m.size(); ++k) {
      const double f = spec_.bin_hz(k, rate_);
      if (f >= lo_hz && f <= hi_hz && std::fabs(double(k) - pk.bin) > 3.0) { rest += m[k]; ++cnt; }
    }
    const double floor = cnt ? rest / double(cnt) : 0;
    r.hz = pk.hz; r.amplitude_sigma = pk.amplitude; r.prominence = floor > 1e-12 ? pk.amplitude / floor : 1e6;
    r.periodic = r.prominence >= min_prominence && r.amplitude_sigma >= min_amp_sigma;
    return r;
  }
  void reset() noexcept { head_ = count_ = 0; ring_.fill(0); }
};

}  // namespace fwi
