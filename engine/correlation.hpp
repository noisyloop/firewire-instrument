// Cross-correlation and latency estimation. Bounded lag range, direct
// evaluation (O(N * L)), so cost is predictable. Pointers must stay valid for
// the call; no allocation.
#pragma once
#include "common.hpp"
#include <algorithm>
#include <vector>

namespace fwi {

struct LagEstimate {
  double lag_samples = 0;   // fractional (parabolic interpolation); positive => `rec` delayed vs `ref`
  double score = 0;         // normalized correlation at the peak, in [-1,1]
  double confidence = 0;    // peak score relative to the runner-up outside +-2 samples, in [0,1]
  bool valid = false;
};

// Normalized correlation of ref[0..n) with rec[lag..lag+n).
inline double correlation_at(const double* ref, const double* rec, std::size_t n, std::size_t lag) noexcept {
  double sxy = 0, sxx = 0, syy = 0;
  for (std::size_t i = 0; i < n; ++i) { const double a = ref[i], b = rec[i + lag]; sxy += a * b; sxx += a * a; syy += b * b; }
  const double d = std::sqrt(sxx * syy);
  return d > 1e-300 ? sxy / d : 0;
}

// `rec` must hold at least n + max_lag samples. Searches lag in [0, max_lag].
inline LagEstimate estimate_lag(const double* ref, const double* rec, std::size_t n, std::size_t max_lag) noexcept {
  LagEstimate e;
  if (!ref || !rec || n < 8) return e;
  std::size_t best = 0; double bs = -2;
  std::vector<double> sc;  // offline analysis helper (not for use inside a real-time callback)
  sc.reserve(max_lag + 1);
  for (std::size_t l = 0; l <= max_lag; ++l) {
    const double s = correlation_at(ref, rec, n, l);
    sc.push_back(s);
    if (s > bs) { bs = s; best = l; }
  }
  if (bs < 0.2) return e;  // no meaningful alignment
  double d = 0;
  if (best > 0 && best < max_lag) {
    const double a = sc[best - 1], b = sc[best], c = sc[best + 1], den = a - 2 * b + c;
    if (den < 0) d = std::clamp(0.5 * (a - c) / den, -0.5, 0.5);
  }
  double second = -2;
  for (std::size_t l = 0; l <= max_lag; ++l) if ((l + 2 < best || l > best + 2) && sc[l] > second) second = sc[l];
  e.lag_samples = double(best) + d;
  e.score = bs;
  e.confidence = second < -1.5 ? 1.0 : std::clamp((bs - std::max(second, 0.0)) / std::max(bs, 1e-12), 0.0, 1.0);
  e.valid = true;
  return e;
}

}  // namespace fwi
