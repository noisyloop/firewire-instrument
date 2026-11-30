#include "check.hpp"
#include "../engine/lockin.hpp"
#include "../platform/synthetic.hpp"
#include <vector>
using namespace fwi;

static Reading run_block(LockIn& d, double amp, double hz, double rate, double ph, std::size_t start, std::size_t n, double drift_ppm = 0) {
  for (std::size_t i = 0; i < n; ++i) d.push(amp * std::cos(tau * hz * (1 + drift_ppm * 1e-6) * double(start + i) / rate + ph));
  return d.finish();
}

TEST(lockin_amplitude_phase_exact) {
  for (double ph : {0.0, 0.3, -1.2, 3.0, -3.0}) {
    LockIn d(12000, 48000); const auto r = run_block(d, 0.02, 12000, 48000, ph, 0, 480);
    CHECK(r.valid); CHECK(r.n == 480);
    CHECK_NEAR(r.amplitude(), 0.02, 1e-12); CHECK_NEAR(wrap_pi(r.phase() - ph), 0, 1e-10);
    CHECK_NEAR(r.i, 0.02 * std::cos(ph), 1e-12); CHECK_NEAR(r.q, 0.02 * std::sin(ph), 1e-12);   // sign convention from the spec
  }
}
TEST(lockin_rejects_offchannel_interference) {
  LockIn d(12000, 48000);
  for (int i = 0; i < 480; ++i) d.push(.02 * std::cos(tau * i / 4 + .3) + .1 * std::sin(tau * i / 48) + 0.5 + 0.05 * std::sin(tau * 3000.0 * i / 48000.0));  // 1 kHz, DC, 3 kHz
  const auto r = d.finish(); CHECK_NEAR(r.amplitude(), .02, 1e-12); CHECK_NEAR(r.phase(), .3, 1e-10);
}
TEST(lockin_noise_rejection_scales_with_block_length) {
  // White noise sigma_x -> per-component sigma = sigma_x * sqrt(2/N).
  Rng rng(7); const double sx = 0.01;
  for (std::size_t N : {240u, 480u, 4800u}) {
    LockIn d(12000, 48000);
    double sum = 0, sq = 0; const int trials = 300;
    for (int t = 0; t < trials; ++t) {
      for (std::size_t i = 0; i < N; ++i) d.push(0.05 * std::cos(tau * 0.25 * double(i)) + sx * rng.gauss());
      const auto r = d.finish(); const double e = r.i - 0.05; sum += e; sq += e * e + r.q * r.q;
    }
    const double sigma_pred = sx * std::sqrt(2.0 / double(N));
    const double sigma_meas = std::sqrt(sq / (2.0 * trials));
    CHECK_NEAR(sigma_meas / sigma_pred, 1.0, 0.12); CHECK(std::fabs(sum / trials) < 4 * sigma_pred / std::sqrt(double(trials)));
  }
}
TEST(lockin_phase_continuity_across_blocks) {
  // Consecutive blocks of one continuous tone: each block's phase must equal the true phase,
  // because the reference phase carries over from block to block (finish() never resets it).
  const double fs = 48000, A = 0.01, p0 = 0.5;
  LockIn d(12000, fs); std::size_t pos = 0;   // integer cycles per block: exact
  for (int b = 0; b < 7; ++b) { const auto r = run_block(d, A, 12000, fs, p0, pos, 480); pos += 480; CHECK_NEAR(r.amplitude(), A, 1e-9); CHECK_NEAR(wrap_pi(r.phase() - p0), 0, 1e-8); }
  // 477-sample blocks (non-integer cycles at 7 kHz): continuity still holds; Hann weighting removes the image error,
  // an unweighted detector shows ~1e-3 rad of bias (measured).
  double worst_rect = 0, worst_hann = 0;
  for (int hann = 0; hann < 2; ++hann) {
    LockIn e(7000, fs); if (hann) e.set_block(477, Weighting::Hann); pos = 0;
    for (int b = 0; b < 5; ++b) { const auto r = run_block(e, A, 7000, fs, p0, pos, 477); pos += 477; (hann ? worst_hann : worst_rect) = std::max(hann ? worst_hann : worst_rect, std::fabs(wrap_pi(r.phase() - p0))); }
  }
  CHECK(worst_hann < 1e-6); CHECK(worst_rect > 1e-5 && worst_rect < 5e-3); CHECK(worst_hann < worst_rect / 100);
}
TEST(lockin_non_integer_cycles_hann_removes_image_bias) {
  // The 2f image term is what a non-integer block leaves behind. Use an off-frequency component
  // (11 kHz tone, not the reference) so the leakage is visible; with 477 samples the rectangular window leaks more than Hann.
  const double fs = 48000, hz = 12000; const std::size_t N = 477;
  auto leak = [&](Weighting w) {
    LockIn d(hz, fs); d.set_block(N, w);
    for (std::size_t i = 0; i < N; ++i) d.push(0.1 * std::cos(tau * 11000.0 * double(i) / fs + 0.4));
    return d.finish().amplitude();
  };
  const double rect = leak(Weighting::None), hann = leak(Weighting::Hann);
  CHECK(hann < rect * 0.2);
  // Hann-weighted measurement of the *on-frequency* tone remains accurate for arbitrary block lengths.
  for (std::size_t n : {477u, 480u, 333u, 1001u}) {
    LockIn d(hz, fs); d.set_block(n, Weighting::Hann);
    for (std::size_t i = 0; i < n; ++i) d.push(0.02 * std::cos(tau * hz * double(i) / fs + 1.0));
    const auto r = d.finish(); CHECK_NEAR(r.amplitude(), 0.02, 1e-9); CHECK_NEAR(r.phase(), 1.0, 1e-9);
  }
  CHECK_NEAR(LockInReference::cycles_per_block(12000, 48000, 480), 120.0, 1e-12);
}
TEST(lockin_image_term_with_nonintegral_cycles_unweighted) {
  // 15 kHz reference at 48 kHz in a 100-sample block = 31.25 cycles; a DC offset leaks into I/Q unweighted.
  LockIn rect(15000, 48000), hann(15000, 48000); hann.set_block(100, Weighting::Hann);
  for (int i = 0; i < 100; ++i) { rect.push(0.3); hann.push(0.3); }
  const double lr = rect.finish().amplitude(), lh = hann.finish().amplitude();
  CHECK(lr > 1e-3); CHECK(lh < lr / 500);   // measured ~5e-3 vs ~4e-6
}
TEST(lockin_delay_compensation) {
  // Input is the drive delayed by 96 samples. Detector without delay sees phase -2*pi*f*96/fs; with delay set, phase 0.
  const double fs = 48000, hz = 12000; const int L = 96;
  LockIn plain(hz, fs), comp(hz, fs); comp.set_delay_samples(L);
  for (int i = 0; i < 480; ++i) { const double x = 0.01 * std::cos(tau * hz * double(i - L) / fs); plain.push(x); comp.push(x); }
  const auto a = plain.finish(), b = comp.finish();
  CHECK_NEAR(wrap_pi(a.phase() - wrap_pi(-tau * hz * L / fs)), 0, 1e-9);
  CHECK_NEAR(b.phase(), 0, 1e-9); CHECK_NEAR(b.amplitude(), 0.01, 1e-12);
  // Fractional delay.
  LockIn f(hz, fs); f.set_delay_samples(2.5);
  for (int i = 0; i < 480; ++i) f.push(0.01 * std::cos(tau * hz * (double(i) - 2.5) / fs));
  CHECK_NEAR(f.finish().phase(), 0, 1e-9);
  // Calibration offset rotates the reading.
  LockIn o(hz, fs); o.set_phase_offset(0.25); for (int i = 0; i < 480; ++i) o.push(0.01 * std::cos(tau * hz * double(i) / fs));
  CHECK_NEAR(o.finish().phase(), -0.25, 1e-9);
  const Reading r{0.01, 0.0}; CHECK_NEAR(r.rotated(pi / 2).q, 0.01, 1e-15);
}
TEST(lockin_clock_drift_trim) {
  // ADC clock 50 ppm fast relative to the DAC: tone appears at hz*(1+50e-6). Over 100 s the untrimmed
  // detector's phase walks by 2*pi*12000*50e-6*100 = 37.7 rad; with trim it stays put.
  // Note: trimming makes cycles-per-block non-integer (120.006), so the trimmed detector uses Hann weighting;
  // an unweighted one carries a ~8e-5 rad image-term bias (measured).
  const double fs = 48000, hz = 12000, ppm = 50;
  LockIn plain(hz, fs), trimmed(hz, fs); trimmed.set_trim_ppm(ppm); trimmed.set_block(480, Weighting::Hann);
  std::size_t pos = 0; double ph_plain = 0, ph_trim = 0; PhaseUnwrapper u;
  for (int b = 0; b < 10000; ++b) {   // 100 s of 10 ms blocks
    for (int i = 0; i < 480; ++i) { const double x = 0.01 * std::cos(tau * hz * (1 + ppm * 1e-6) * double(pos + i) / fs); plain.push(x); trimmed.push(x); }
    pos += 480; ph_plain = u.update(plain.finish().phase()); ph_trim = trimmed.finish().phase();
  }
  CHECK_NEAR(std::fabs(ph_plain), tau * hz * ppm * 1e-6 * 100.0, 0.05);   // phase walk is measurable ...
  CHECK_NEAR(ph_trim, 0, 1e-8);                                           // ... and removed by trimming
  CHECK_NEAR(std::fabs(ph_plain) / 100.0 / (tau * hz) * 1e6, ppm, 0.2);   // drift (ppm) recovered from the phase slope
}
TEST(phase_unwrap) {
  PhaseUnwrapper u; double last = 0;
  for (int k = 0; k < 100; ++k) last = u.update(wrap_pi(0.3 * k));   // ramp through many wraps
  CHECK_NEAR(last, 0.3 * 99, 1e-9);
  last = 0; PhaseUnwrapper d; for (int k = 0; k < 100; ++k) last = d.update(wrap_pi(-0.3 * k)); CHECK_NEAR(last, -0.3 * 99, 1e-9);
  CHECK(std::isfinite(u.update(NAN))); CHECK_NEAR(wrap_pi(3 * pi), pi, 1e-12); CHECK_NEAR(wrap_pi(-pi), pi, 1e-12); CHECK(wrap_pi(INFINITY) == 0);
}
TEST(lockin_multichannel_independent_and_shared_reference) {
  const double fs = 48000, hz = 12000; MultiLockIn<3> m(hz, fs);
  const double amp[3] = {0.01, 0.002, 0.03}, ph[3] = {0.0, 1.0, -2.0};
  for (int i = 0; i < 480; ++i) { double f[3]; for (int c = 0; c < 3; ++c) f[c] = amp[c] * std::cos(tau * hz * i / fs + ph[c]); m.push_frame(f); }
  const auto r = m.finish();
  for (int c = 0; c < 3; ++c) { CHECK_NEAR(r[c].amplitude(), amp[c], 1e-12); CHECK_NEAR(wrap_pi(r[c].phase() - ph[c]), 0, 1e-9); }
  // Matches the single-channel detector bit for bit.
  LockIn s(hz, fs); for (int i = 0; i < 480; ++i) s.push(amp[2] * std::cos(tau * hz * i / fs + ph[2]));
  const auto rs = s.finish(); CHECK(rs.i == r[2].i && rs.q == r[2].q);
  m.push_frame(nullptr); CHECK(m.finish()[0].n == 1);   // null frame handled
}
TEST(lockin_invalid_input_handling) {
  LockIn bad1(0, 48000), bad2(12000, 0), bad3(24000, 48000), bad4(NAN, 48000), bad5(30000, 48000);
  for (LockIn* d : {&bad1, &bad2, &bad3, &bad4, &bad5}) { CHECK(!d->valid()); d->push(1.0); const auto r = d->finish(); CHECK(!r.valid); CHECK(r.amplitude() == 0); CHECK(std::isfinite(d->reference())); }
  LockIn d(12000, 48000);
  for (int i = 0; i < 480; ++i) d.push(i % 100 == 0 ? NAN : (i % 97 == 0 ? INFINITY : 0.01 * std::cos(tau * i / 4.0)));
  const auto r = d.finish(); CHECK(r.valid); CHECK(r.rejected == 5 + 5 - 1 || r.rejected > 0); CHECK(std::isfinite(r.i) && std::isfinite(r.q));
  CHECK(!d.finish().valid);   // empty block
  LockIn t(12000, 48000); t.set_trim_ppm(NAN); t.set_delay_samples(INFINITY); t.set_phase_offset(NAN); t.push(0.1); CHECK(std::isfinite(t.finish().i));
}
TEST(lockin_counts_clipped_samples) {
  LockIn d(12000, 48000); for (int i = 0; i < 480; ++i) d.push(i < 10 ? 1.0 : 0.01);
  CHECK(d.finish().clipped == 10);
}
TEST(legacy_motion_helper_unchanged) {
  Motion m; CHECK(m.update(.01, .01) == 0); CHECK_NEAR(m.update(.02, .01), 1, 1e-8); CHECK(m.update(.01, .01) < 0);
  CHECK(m.update(NAN, .01) == 0); CHECK(m.update(.01, 0) == 0);
}
TEST_MAIN()
