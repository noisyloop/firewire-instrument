// Fixed-size radix-2 FFT, window functions, single-sided amplitude spectrum and
// interpolated peak finding. Template size => all storage is in the object
// (bounded memory, no heap, no allocation in process()).
#pragma once
#include "common.hpp"
#include <array>
#include <complex>
#include <cstdint>
#include <algorithm>
#include <utility>

namespace fwi {

enum class Window { Rectangular, Hann, Hamming, Blackman, BlackmanHarris, FlatTop };

inline double window_value(Window w, std::size_t i, std::size_t n) noexcept {
  if (n < 2) return 1;
  const double x = tau * double(i) / double(n);  // periodic window (DFT-even)
  switch (w) {
    case Window::Rectangular: return 1;
    case Window::Hann: return 0.5 - 0.5 * std::cos(x);
    case Window::Hamming: return 0.54 - 0.46 * std::cos(x);
    case Window::Blackman: return 0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2 * x);
    case Window::BlackmanHarris:
      return 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
    case Window::FlatTop:
      return 0.21557895 - 0.41663158 * std::cos(x) + 0.277263158 * std::cos(2 * x) - 0.083578947 * std::cos(3 * x) +
             0.006947368 * std::cos(4 * x);
  }
  return 1;
}

struct SpectrumPeak {
  double hz = 0, amplitude = 0;  // amplitude: estimated sinusoid peak amplitude
  double bin = 0;
  bool valid = false;
};

template <std::size_t N>
class FFT {
  static_assert(N >= 4 && (N & (N - 1)) == 0, "FFT size must be a power of two >= 4");
  std::array<std::complex<double>, N / 2> tw_{};
public:
  FFT() noexcept {
    for (std::size_t k = 0; k < N / 2; ++k) tw_[k] = std::polar(1.0, -tau * double(k) / double(N));
  }
  // In-place forward transform.
  void forward(std::array<std::complex<double>, N>& a) const noexcept {
    for (std::size_t i = 1, j = 0; i < N; ++i) {  // bit reversal
      std::size_t bit = N >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= N; len <<= 1) {
      const std::size_t step = N / len;
      for (std::size_t i = 0; i < N; i += len)
        for (std::size_t k = 0; k < len / 2; ++k) {
          const auto u = a[i + k], v = a[i + k + len / 2] * tw_[k * step];
          a[i + k] = u + v;
          a[i + k + len / 2] = u - v;
        }
    }
  }
};

// Windowed amplitude spectrum of N real samples.
template <std::size_t N>
class Spectrum {
  FFT<N> fft_;
  std::array<double, N> win_{};
  std::array<std::complex<double>, N> buf_{};
  std::array<double, N / 2 + 1> mag_{};
  double cg_ = 1, enbw_bins_ = 1;
  Window type_;
public:
  explicit Spectrum(Window w = Window::Hann) noexcept : type_(w) {
    double s = 0, s2 = 0;
    for (std::size_t i = 0; i < N; ++i) { win_[i] = window_value(w, i, N); s += win_[i]; s2 += win_[i] * win_[i]; }
    cg_ = s / double(N);
    enbw_bins_ = double(N) * s2 / (s * s);
  }
  Window window() const noexcept { return type_; }
  double coherent_gain() const noexcept { return cg_; }
  double enbw_bins() const noexcept { return enbw_bins_; }

  // Returns false (and zeros the spectrum) if x has fewer than N samples or any
  // non-finite sample (non-finite samples are replaced by 0 and counted by
  // returning true only when all were finite).
  bool compute(const double* x, std::size_t n) noexcept {
    if (!x || n < N) { mag_.fill(0); return false; }
    bool clean = true;
    for (std::size_t i = 0; i < N; ++i) {
      double v = x[i];
      if (!std::isfinite(v)) { v = 0; clean = false; }
      buf_[i] = {v * win_[i], 0};
    }
    fft_.forward(buf_);
    for (std::size_t k = 0; k <= N / 2; ++k) {
      double m = std::abs(buf_[k]) / (double(N) * cg_);
      mag_[k] = (k == 0 || k == N / 2) ? m : 2 * m;  // single-sided; a sine of amplitude A reads A
    }
    return clean;
  }
  const std::array<double, N / 2 + 1>& magnitude() const noexcept { return mag_; }
  static constexpr std::size_t bins() noexcept { return N / 2 + 1; }
  double bin_hz(std::size_t k, double rate) const noexcept { return rate * double(k) / double(N); }

  // Largest peak in [lo_hz, hi_hz], parabolic interpolation on log-magnitude
  // (accurate for Gaussian-like main lobes such as Hann/Blackman-Harris).
  SpectrumPeak peak(double rate, double lo_hz = 0, double hi_hz = 1e30) const noexcept {
    SpectrumPeak p;
    if (!std::isfinite(rate) || rate <= 0) return p;   // any positive rate: also used on 100 Hz block-rate series
    std::size_t best = 0; double bm = 0;
    for (std::size_t k = 1; k + 1 < mag_.size(); ++k) {
      const double f = bin_hz(k, rate);
      if (f < lo_hz || f > hi_hz) continue;
      if (mag_[k] > bm && mag_[k] >= mag_[k - 1] && mag_[k] >= mag_[k + 1]) { bm = mag_[k]; best = k; }
    }
    if (!best || bm <= 0) return p;
    double d = 0;
    const double a = std::log(std::max(mag_[best - 1], 1e-300)), b = std::log(bm), c = std::log(std::max(mag_[best + 1], 1e-300));
    const double den = a - 2 * b + c;
    if (den < 0) d = std::clamp(0.5 * (a - c) / den, -0.5, 0.5);
    p.bin = double(best) + d;
    p.hz = p.bin * rate / double(N);
    p.amplitude = std::exp(b - 0.25 * (a - c) * d);
    p.valid = true;
    return p;
  }
};

}  // namespace fwi
