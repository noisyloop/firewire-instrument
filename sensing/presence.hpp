// Presence = sustained displacement of the reading from the calibrated baseline.
// Hysteresis (separate on/off thresholds) + debounce (consecutive-block counts)
// reject single-block spikes. This detects *a change in coupling*, which a
// nearby hand is one possible cause of; it cannot identify the cause.
#pragma once
#include "calibration.hpp"

namespace fwi {

struct PresenceConfig {
  double smooth_tau_s = 0.15;
  double on_threshold = 6.0;   // in sigma of |z - z0| (noise-only: Rayleigh mean 1.25, rarely > 4.5)
  double off_threshold = 3.0;
  int on_blocks = 5, off_blocks = 25;
  double absorb_after_s = 0;   // >0: after this long present *and still*, re-baseline (treat as stationary object). 0 = never.
};

struct PresenceState {
  bool present = false;
  double score = 0;        // smoothed |z - z0| / sigma
  double confidence = 0;   // heuristic 0..1 (persistence x margin above off-threshold); not a probability
  double present_seconds = 0;
};

class PresenceDetector {
  PresenceConfig c_;
  double score_ = 0, held_ = 0; bool present_ = false, init_ = false; int on_ = 0, off_ = 0;
public:
  explicit PresenceDetector(const PresenceConfig& c = {}) noexcept : c_(c) {}
  bool present() const noexcept { return present_; }
  const PresenceConfig& config() const noexcept { return c_; }
  // Returns true when the caller should re-baseline (absorb_after_s elapsed while still).
  PresenceState update(double raw_score, double dt, bool valid, bool moving, bool* absorb = nullptr) noexcept {
    if (absorb) *absorb = false;
    if (valid && std::isfinite(raw_score) && dt > 0) {
      if (!init_) { score_ = raw_score; init_ = true; }
      else score_ += (1.0 - std::exp(-dt / std::max(c_.smooth_tau_s, 1e-6))) * (raw_score - score_);
      if (!present_) {
        if (score_ > c_.on_threshold) { if (++on_ >= c_.on_blocks) { present_ = true; held_ = 0; on_ = off_ = 0; } } else on_ = 0;
      } else {
        if (score_ < c_.off_threshold) { if (++off_ >= c_.off_blocks) { present_ = false; off_ = 0; on_ = 0; held_ = 0; } } else off_ = 0;
        if (present_) {
          held_ = moving ? 0 : held_ + dt;  // "held" counts still time
          if (c_.absorb_after_s > 0 && held_ >= c_.absorb_after_s) { if (absorb) *absorb = true; present_ = false; held_ = 0; off_ = on_ = 0; }
        }
      }
    }
    PresenceState s; s.present = present_; s.score = score_; s.present_seconds = held_;
    const double margin = std::clamp((score_ - c_.off_threshold) / std::max(c_.on_threshold, 1e-9), 0.0, 1.0);
    const double persist = present_ ? 1.0 : std::min(1.0, double(on_) / std::max(1, c_.on_blocks));
    s.confidence = present_ ? std::clamp(0.5 + 0.5 * margin, 0.0, 1.0) : std::clamp(0.5 * margin * persist, 0.0, 0.5);
    return s;
  }
  void reset() noexcept { score_ = held_ = 0; present_ = init_ = false; on_ = off_ = 0; }
};

}  // namespace fwi
