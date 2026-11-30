#include "check.hpp"
#include "../engine/correlation.hpp"
#include "../engine/fft.hpp"
#include "../engine/filters.hpp"
#include "../engine/signal_generator.hpp"
#include "../engine/stats.hpp"
#include <vector>
using namespace fwi;

TEST(reference_sine_accuracy) {
  ReferenceGenerator g; g.amplitude = 0.5;
  double maxerr = 0;
  for (int i = 0; i < 48000; ++i) { const double x = g.next(Wave::Sine, 1000, 48000), e = 0.5 * std::sin(tau * 1000.0 * i / 48000.0); maxerr = std::max(maxerr, std::fabs(x - e)); }
  CHECK(maxerr < 1e-9);
}
TEST(reference_square_triangle_levels) {
  ReferenceGenerator g; g.amplitude = 1;
  double mx = -9, mn = 9, sum = 0; int pos = 0;
  for (int i = 0; i < 4800; ++i) { const double x = g.next(Wave::Square, 100, 48000); mx = std::max(mx, x); mn = std::min(mn, x); sum += x; pos += x > 0; }
  CHECK_NEAR(mx, 1, 0); CHECK_NEAR(mn, -1, 0); CHECK(std::fabs(sum) <= 20); CHECK(std::abs(pos - 2400) <= 10);  // phase-accumulator rounding: at most +-1 sample per period
  g.reset(); mx = -9; mn = 9; sum = 0;
  for (int i = 0; i < 4800; ++i) { const double x = g.next(Wave::Triangle, 100, 48000); mx = std::max(mx, x); mn = std::min(mn, x); sum += x; }
  CHECK_NEAR(mx, 1, 1e-9); CHECK_NEAR(mn, -1, 1e-9); CHECK(std::fabs(sum) < 1e-6);
}
TEST(generator_invalid_parameters_are_silent) {
  ReferenceGenerator g;
  CHECK(g.next(Wave::Sine, 0, 48000) == 0); CHECK(g.next(Wave::Sine, 30000, 48000) == 0); CHECK(g.next(Wave::Sine, NAN, 48000) == 0);
  CHECK(g.next(Wave::Sine, 100, 0) == 0); CHECK(g.next(Wave::Sine, INFINITY, 48000) == 0);
  SweepConfig c; c.start_hz = -1; CHECK(!c.valid()); Sweep s(c); CHECK(!s.valid()); CHECK(s.done()); CHECK(s.next() == 0);
  c = {}; c.stop_hz = 30000; CHECK(!c.valid()); c = {}; c.seconds = 0; CHECK(!c.valid()); c = {}; c.amplitude = 2; CHECK(!c.valid());
}
TEST(sweep_instantaneous_frequency_and_continuity) {
  for (SweepMode m : {SweepMode::Linear, SweepMode::Log}) {
    SweepConfig c; c.start_hz = 200; c.stop_hz = 8000; c.seconds = 1; c.mode = m; c.amplitude = 1;
    Sweep s(c); CHECK(s.valid());
    CHECK(s.length() == 48000);
    CHECK_NEAR(s.frequency_at(0), 200, 1e-9); CHECK_NEAR(s.frequency_at(1), 8000, 1e-6);
    if (m == SweepMode::Log) CHECK_NEAR(s.frequency_at(0.5), std::sqrt(200.0 * 8000.0), 1e-6);   // geometric midpoint
    else CHECK_NEAR(s.frequency_at(0.5), 4100, 1e-9);
    // d(phase)/dt matches frequency_at (numerical derivative), and output is within [-1,1] and ends at silence.
    for (double t : {0.1, 0.4, 0.9}) {
      const double h = 1e-6, f = (s.phase_cycles_at(t + h) - s.phase_cycles_at(t - h)) / (2 * h);
      CHECK_NEAR(f, s.frequency_at(t), 1e-3);
    }
    double mx = 0; std::uint64_t n = 0; while (!s.done()) { mx = std::max(mx, std::fabs(s.next())); ++n; }
    CHECK(n == 48000); CHECK(mx <= 1.0); CHECK(s.next() == 0);
  }
}
TEST(sweep_descending_and_degenerate_log) {
  SweepConfig c; c.start_hz = 5000; c.stop_hz = 500; c.seconds = 0.5; Sweep s(c); CHECK(s.valid());
  CHECK_NEAR(s.frequency_at(0.25), std::sqrt(5000.0 * 500.0), 1e-6);
  c.stop_hz = c.start_hz; Sweep d(c); CHECK(d.valid());   // equal endpoints: constant tone, no NaN
  double x = 0; for (int i = 0; i < 1000; ++i) x += std::fabs(d.next()); CHECK(std::isfinite(x) && x > 0);
}
TEST(stepped_frequencies) {
  SteppedFrequencies f; f.start_hz = 100; f.stop_hz = 10000; f.steps = 3;
  CHECK_NEAR(f.at(0), 100, 1e-9); CHECK_NEAR(f.at(1), 1000, 1e-6); CHECK_NEAR(f.at(2), 10000, 1e-6); CHECK(f.at(3) == 0); CHECK(f.at(-1) == 0);
}
TEST(fft_identifies_frequency_and_amplitude) {
  constexpr std::size_t N = 4096; const double fs = 48000;
  Spectrum<N> sp(Window::Hann);
  std::vector<double> x(N);
  // bin-centred and deliberately off-bin-centre frequencies
  for (double f : {fs * 100 / N, 1234.5, 12000.0, 17777.7}) {
    for (std::size_t i = 0; i < N; ++i) x[i] = 0.25 * std::sin(tau * f * double(i) / fs + 0.7);
    CHECK(sp.compute(x.data(), N));
    const auto p = sp.peak(fs);
    CHECK(p.valid); CHECK_NEAR(p.hz, f, 0.02 * fs / N * 5);  // within 0.1 bin
    CHECK_NEAR(p.amplitude, 0.25, 0.25 * 0.02);              // within 2 %
  }
  // Flat-top window gives amplitude accuracy < 0.1 % anywhere between bins.
  Spectrum<N> ft(Window::FlatTop);
  for (std::size_t i = 0; i < N; ++i) x[i] = 0.25 * std::sin(tau * 1234.5 * double(i) / fs);
  ft.compute(x.data(), N);
  double peakmag = 0; for (double m : ft.magnitude()) peakmag = std::max(peakmag, m);
  CHECK_NEAR(peakmag, 0.25, 0.25 * 0.002);
}
TEST(fft_two_tones_and_band_limit) {
  constexpr std::size_t N = 2048; const double fs = 48000;
  Spectrum<N> sp(Window::BlackmanHarris); std::vector<double> x(N);
  for (std::size_t i = 0; i < N; ++i) x[i] = 0.5 * std::sin(tau * 3000.0 * double(i) / fs) + 0.05 * std::sin(tau * 9000.0 * double(i) / fs);
  sp.compute(x.data(), N);
  auto a = sp.peak(fs, 0, 5000), b = sp.peak(fs, 5000, 20000);
  CHECK(a.valid && b.valid); CHECK_NEAR(a.hz, 3000, 15); CHECK_NEAR(b.hz, 9000, 15); CHECK_NEAR(b.amplitude, 0.05, 0.003);
}
TEST(fft_buffer_boundaries_and_nonfinite) {
  constexpr std::size_t N = 256; Spectrum<N> sp; std::vector<double> x(N, 0.1);
  CHECK(!sp.compute(x.data(), N - 1));     // too short
  CHECK(!sp.compute(nullptr, N));
  for (double m : sp.magnitude()) CHECK(m == 0);
  x[10] = NAN; x[20] = INFINITY;
  CHECK(!sp.compute(x.data(), N));          // reported unclean ...
  bool finite = true; for (double m : sp.magnitude()) finite = finite && std::isfinite(m);
  CHECK(finite);                            // ... but never NaN
  CHECK(!sp.peak(0).valid);                 // bad rate
  std::vector<double> big(N * 3, 0.0); CHECK(sp.compute(big.data(), big.size()));  // longer than N: uses first N
}
TEST(window_properties) {
  const std::size_t n = 1024;
  double s = 0; for (std::size_t i = 0; i < n; ++i) s += window_value(Window::Hann, i, n);
  CHECK_NEAR(s / n, 0.5, 1e-12);
  CHECK_NEAR(window_value(Window::Hann, 0, n), 0, 1e-12); CHECK_NEAR(window_value(Window::Hann, n / 2, n), 1, 1e-12);
  Spectrum<1024> sp(Window::Hann); CHECK_NEAR(sp.enbw_bins(), 1.5, 1e-3);
  Spectrum<1024> bh(Window::BlackmanHarris); CHECK_NEAR(bh.enbw_bins(), 2.0044, 5e-3);
}
TEST(filters_biquad_responses) {
  const double fs = 48000; Biquad lp, hp, bp, nt;
  CHECK(lp.lowpass(1000, fs)); CHECK(hp.highpass(1000, fs)); CHECK(bp.bandpass(1000, fs, 5)); CHECK(nt.notch(50, fs, 10));
  CHECK_NEAR(lp.magnitude_at(1000, fs), 0.70710678, 1e-4);   // -3 dB at cutoff (Butterworth Q)
  CHECK(lp.magnitude_at(10, fs) > 0.999); CHECK(lp.magnitude_at(10000, fs) < 0.02);
  CHECK(hp.magnitude_at(10, fs) < 1e-3); CHECK_NEAR(hp.magnitude_at(1000, fs), 0.70710678, 1e-4);
  CHECK_NEAR(bp.magnitude_at(1000, fs), 1.0, 1e-6); CHECK(bp.magnitude_at(100, fs) < 0.1);
  CHECK(nt.magnitude_at(50, fs) < 1e-6); CHECK(nt.magnitude_at(5000, fs) > 0.999);
  // time-domain: 12 kHz band-pass passes a 12 kHz tone, rejects 50 Hz
  Biquad b; b.bandpass(12000, fs, 10);
  double e12 = 0, e50 = 0;
  for (int i = 0; i < 48000; ++i) { const double y = b.process(std::sin(tau * 12000.0 * i / fs)); if (i > 4800) e12 += y * y; }
  b.reset();
  for (int i = 0; i < 48000; ++i) { const double y = b.process(std::sin(tau * 50.0 * i / fs)); if (i > 4800) e50 += y * y; }
  CHECK(e12 > 1000 * e50);
}
TEST(filters_invalid_design_is_passthrough) {
  Biquad b; CHECK(!b.lowpass(0, 48000)); CHECK(b.process(0.3) == 0.3);
  CHECK(!b.lowpass(30000, 48000)); CHECK(!b.lowpass(100, 48000, -1)); CHECK(!b.bandpass(NAN, 48000, 1));
  CHECK(std::isfinite(b.process(NAN)));
  DcBlocker d(2.0); double y = 0; for (int i = 0; i < 100; ++i) y = d.process(0.5); CHECK(std::isfinite(y));
}
TEST(filters_dc_blocker_and_averages) {
  DcBlocker d; double y = 0; for (int i = 0; i < 5000; ++i) y = d.process(0.7 + 0.1 * std::sin(i * 0.3)); CHECK(std::fabs(y) < 0.2);
  y = 1; for (int i = 0; i < 5000; ++i) y = d.process(0.7); CHECK(std::fabs(y) < 1e-6);
  MovingAverage<4> m; CHECK_NEAR(m.process(4), 4, 1e-12); CHECK_NEAR(m.process(8), 6, 1e-12); m.process(0); m.process(0); CHECK(m.full()); CHECK_NEAR(m.process(0), 2, 1e-12);
  // long run: no drift of the running sum
  MovingAverage<7> ma; double last = 0; for (int i = 0; i < 2000000; ++i) last = ma.process((i % 7) * 0.1 + 1e3); CHECK_NEAR(last, 1e3 + 0.3, 1e-6);
  OnePole p(10); for (int i = 0; i < 200; ++i) p.process(1.0); CHECK_NEAR(p.value(), 1.0, 1e-6); p.process(NAN); CHECK_NEAR(p.value(), 1.0, 1e-6);
}
TEST(correlation_latency_estimation) {
  const std::size_t N = 2048, L = 400;
  std::vector<double> ref(N), rec(N + L, 0.0);
  Sweep sw([] { SweepConfig c; c.start_hz = 200; c.stop_hz = 12000; c.seconds = 2048.0 / 48000; c.amplitude = 1; return c; }());
  for (auto& v : ref) v = sw.next();
  for (std::size_t delay : {0u, 1u, 96u, 237u, 400u}) {
    std::fill(rec.begin(), rec.end(), 0.0);
    for (std::size_t i = 0; i < N && i + delay < rec.size(); ++i) rec[i + delay] = 0.01 * ref[i];  // attenuated copy
    const auto e = estimate_lag(ref.data(), rec.data(), N - 0, L);
    // For delay==400 the truncated copy still has most energy in-window.
    CHECK(e.valid); CHECK_NEAR(e.lag_samples, double(delay), 0.1); CHECK(e.score > 0.7);
  }
  // Silence / noise only -> no valid lag
  std::fill(rec.begin(), rec.end(), 0.0); CHECK(!estimate_lag(ref.data(), rec.data(), N, L).valid);
  CHECK(!estimate_lag(nullptr, rec.data(), N, L).valid); CHECK(!estimate_lag(ref.data(), rec.data(), 4, L).valid);
}
TEST(correlation_fractional_lag) {
  const std::size_t N = 1024, L = 64; std::vector<double> ref(N), rec(N + L);
  const double d = 10.4;  // fractional delay of a band-limited signal (sum of sines)
  auto f = [](double t) { return std::sin(0.05 * t) + 0.7 * std::sin(0.11 * t + 1) + 0.4 * std::sin(0.23 * t + 2); };
  for (std::size_t i = 0; i < N; ++i) ref[i] = f(double(i));
  for (std::size_t i = 0; i < N + L; ++i) rec[i] = f(double(i) - d);
  const auto e = estimate_lag(ref.data(), rec.data(), N, L);
  CHECK(e.valid); CHECK_NEAR(e.lag_samples, d, 0.1);
}
TEST(stats_rms_peak_snr) {
  std::vector<double> x(4800); for (std::size_t i = 0; i < x.size(); ++i) x[i] = 0.3 * std::sin(tau * 1000.0 * double(i) / 48000.0) + 0.1;
  const auto s = block_stats(x.data(), x.size());
  CHECK_NEAR(s.rms, std::sqrt(0.09 / 2 + 0.01), 1e-9); CHECK_NEAR(s.ac_rms, 0.3 / std::sqrt(2.0), 1e-9); CHECK_NEAR(s.peak, 0.4, 1e-3); CHECK_NEAR(s.mean, 0.1, 1e-9);
  x[3] = NAN; const auto s2 = block_stats(x.data(), x.size()); CHECK(s2.nonfinite == 1); CHECK(std::isfinite(s2.rms));
  CHECK(block_stats(nullptr, 5).n == 0);
  // SNR: tone amplitude 1 plus known uncorrelated residual.
  Spectrum<256> dummy; (void)dummy;
  std::vector<double> y(4800); double noise_pow = 0; 
  for (std::size_t i = 0; i < y.size(); ++i) { const double nz = 0.01 * std::sin(tau * 1700.0 * double(i) / 48000.0 + 0.3); y[i] = std::sin(tau * 12000.0 * double(i) / 48000.0) + nz; noise_pow += nz * nz; }
  const auto sn = tone_snr(y.data(), y.size(), 12000, 48000);
  CHECK_NEAR(sn.snr_db, db20((1 / std::sqrt(2.0)) / std::sqrt(noise_pow / double(y.size()))), 0.2);
  CHECK(tone_snr(y.data(), 1, 12000, 48000).snr_db < -200);
}
TEST(stats_clipping_detection) {
  std::vector<double> x(100, 0.1);
  CHECK(!detect_clipping(x.data(), x.size()).clipping);
  x[10] = 1.0; auto r = detect_clipping(x.data(), x.size()); CHECK(!r.clipping); CHECK(r.clipped == 1); CHECK(r.near_full_scale);   // single peak != clip
  x[11] = -1.0; x[12] = -1.0; r = detect_clipping(x.data(), x.size()); CHECK(r.clipping); CHECK(r.longest_run == 3);
  x[50] = NAN; CHECK(detect_clipping(x.data(), x.size()).clipped == 3);
  CHECK(!detect_clipping(nullptr, 10).clipping);
}
TEST(stats_noise_floor_and_running) {
  NoiseFloor nf; std::vector<double> a(1000), b(1000);
  for (std::size_t i = 0; i < 1000; ++i) { a[i] = 0.001 * ((i % 2) ? 1 : -1) + 0.0005; b[i] = a[i]; }
  nf.push_block(a.data(), 1000); nf.push_block(b.data(), 1000);
  CHECK(nf.samples() == 2000); CHECK_NEAR(nf.dc(), 0.0005, 1e-12); CHECK_NEAR(nf.ac_rms(), 0.001, 1e-9); CHECK_NEAR(nf.rms_dbfs(), -60, 1e-3);
  RunningStats rs; for (int i = 1; i <= 5; ++i) rs.push(i); rs.push(NAN); CHECK(rs.count() == 5); CHECK_NEAR(rs.mean(), 3, 1e-12); CHECK_NEAR(rs.variance(), 2.5, 1e-12);
}
TEST(numerical_stability_long_run) {
  ReferenceGenerator g; g.amplitude = 1;
  double last = 0; const long N = 20000000;   // ~7 minutes at 48 kHz
  for (long i = 0; i < N; ++i) last = g.next(Wave::Sine, 12000.0, 48000.0);
  CHECK(std::isfinite(last)); CHECK(g.phase() >= 0 && g.phase() < 1);
  // 12 kHz at 48 kHz => phase advances exactly 1/4 cycle per sample; after N samples phase = frac(N/4)
  CHECK_NEAR(g.phase(), std::fmod(double(N) / 4.0, 1.0), 1e-6);
}
TEST_MAIN()
