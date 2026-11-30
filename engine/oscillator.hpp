#pragma once
#include <cmath>
namespace fwi {
class Oscillator {
 double phase_ = 0;
public:
 float next(double hz, double rate) noexcept {
  if (!std::isfinite(hz) || !std::isfinite(rate) || rate <= 0 || hz < 0 || hz >= rate/2) return 0;
  const float sample = static_cast<float>(std::sin(6.283185307179586 * phase_));
  phase_ += hz/rate;
  phase_ -= std::floor(phase_);
  return sample;
 }
};
}
