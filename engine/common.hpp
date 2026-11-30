// Shared constants and helpers for the DSP core. No heap allocation, no
// platform dependencies. Everything here is header-only and noexcept.
#pragma once
#include <cmath>
#include <cstddef>

namespace fwi {

constexpr double tau = 6.283185307179586476925287;
constexpr double pi = tau / 2;

// Wrap an angle to (-pi, pi].
inline double wrap_pi(double a) noexcept {
  if (!std::isfinite(a)) return 0;
  a = std::fmod(a + pi, tau);
  if (a <= 0) a += tau;
  return a - pi;
}

inline bool valid_rate(double rate) noexcept { return std::isfinite(rate) && rate >= 1000 && rate <= 768000; }
// A usable carrier is strictly between DC and Nyquist.
inline bool valid_carrier(double hz, double rate) noexcept {
  return valid_rate(rate) && std::isfinite(hz) && hz > 0 && hz < rate / 2;
}
inline bool is_pow2(std::size_t n) noexcept { return n && !(n & (n - 1)); }

inline double db20(double ratio) noexcept { return ratio > 0 && std::isfinite(ratio) ? 20 * std::log10(ratio) : -300; }
inline double db10(double ratio) noexcept { return ratio > 0 && std::isfinite(ratio) ? 10 * std::log10(ratio) : -300; }

// Read-only pointer + length. (C++17 has no std::span.)
template <class T> struct View {
  const T* data = nullptr;
  std::size_t size = 0;
  const T& operator[](std::size_t i) const noexcept { return data[i]; }
};
template <class T> View<T> view(const T* p, std::size_t n) noexcept { return {p, n}; }

}  // namespace fwi
