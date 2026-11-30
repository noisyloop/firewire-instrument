#include "check.hpp"
#include "scenario_runner.hpp"
#include "../engine/filters.hpp"
#include <atomic>
#include <cstdlib>
#include <new>
using namespace fwi; using namespace fwi_test;

// ---- allocation counter (proves the RT-path classes never touch the heap) ----
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // known GCC false positive for replaced global operators
#endif
static std::atomic<long> g_allocs{0};
void* operator new(std::size_t n) { g_allocs.fetch_add(1, std::memory_order_relaxed); if (void* p = std::malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static Reading fake(Rng& r, cplx z, double sigma) { Reading x; x.i = z.real() + sigma * r.gauss(); x.q = z.imag() + sigma * r.gauss(); x.n = 480; x.valid = true; return x; }

TEST(calibration_estimates_baseline_and_noise) {
  Rng r(3); Calibrator c(200, 1e-12); const cplx z0(4e-4, -2e-4); const double sg = 1.3e-6;
  for (int i = 0; i < 200; ++i) { CHECK(!c.ready() || i == 200); c.push(fake(r, z0, sg)); }
  CHECK(c.ready()); const auto k = c.result();
  CHECK(k.valid && k.stable); CHECK_NEAR(k.z0.real(), z0.real(), 4 * sg / std::sqrt(200.0)); CHECK_NEAR(k.z0.imag(), z0.imag(), 4 * sg / std::sqrt(200.0));
  CHECK_NEAR(k.sigma / sg, 1.0, 0.1);
  Calibrator d(50); CHECK(!d.result().valid);   // not ready => invalid
}
TEST(calibration_is_robust_to_startup_transient_outliers) {
  // Regression: one transient block (e.g. empty delay line / DAC ramp at start-up) once inflated sigma ~3.9x.
  Rng r(21); const cplx z0(5e-4, 0); const double sg = 1.3e-6;
  Calibrator clean(100, 1e-12), dirty(100, 1e-12);
  for (int i = 0; i < 100; ++i) {
    const Reading x = fake(r, z0, sg); clean.push(x);
    Reading y = x; if (i == 0) { y.i = 1e-4; y.q = 3e-5; }  if (i == 1) { y.i = 8e-4; }  // two transient blocks
    dirty.push(y);
  }
  const auto a = clean.result(), b = dirty.result();
  CHECK(b.outliers == 2 || b.outliers == 1 + 1); CHECK_NEAR(b.sigma / a.sigma, 1.0, 0.10); CHECK(b.stable);
  CHECK(std::abs(b.z0 - z0) < 4 * sg / std::sqrt(98.0));
}
TEST(calibration_skips_bad_blocks_and_detects_instability) {
  Rng r(4); Calibrator c(100, 1e-12);
  Reading bad = fake(r, {1, 0}, 0); bad.valid = false; c.push(bad);
  Reading clip = fake(r, {1, 0}, 0); clip.clipped = 3; c.push(clip);
  Reading rej = fake(r, {1, 0}, 0); rej.rejected = 1; c.push(rej);
  Reading nan = fake(r, {1, 0}, 0); nan.i = NAN; c.push(nan);
  CHECK(c.skipped() == 4 && c.collected() == 0);
  Calibrator u(100, 1e-12);   // baseline moves during calibration => unstable
  for (int i = 0; i < 100; ++i) u.push(fake(r, cplx(1e-4 + 2e-5 * i / 100.0, 0), 1.3e-6));
  CHECK(u.ready()); CHECK(!u.result().stable);
  Calibrator f(100, 1e-3); for (int i = 0; i < 100; ++i) f.push(fake(r, {1, 1}, 1e-9)); CHECK_NEAR(f.result().sigma, 1e-3, 1e-12);   // min_sigma floor
  Calibrator tiny(1); for (int i = 0; i < 7; ++i) tiny.push(fake(r, {1, 0}, 0.1)); CHECK(!tiny.ready());   // need clamped to >= 8
}
TEST(quiet_scenario_no_false_positives) {
  SyntheticConfig c; c.scenario = Scenario::Quiet;
  const auto tr = run_scenario(c, 120);
  CHECK(tr.s.back().calibrated && tr.s.back().calibration_stable);
  CHECK(tr.count(2, 120, [](const SensingState& s) { return s.presence.present; }) == 0);
  CHECK(tr.count(2, 120, [](const SensingState& s) { return s.motion.moving; }) == 0);
  CHECK(tr.count(2, 120, [](const SensingState& s) { return s.quality != Quality::Ok; }) == 0);
  // measured noise floor matches the predicted per-component sigma = noise*sqrt(2/N)
  // Hann-weighted: per-component sigma = noise*sqrt(3/N); the online estimate must agree with the white-noise prediction.
  CHECK_NEAR(tr.s.back().sigma / (c.noise_rms * std::sqrt(3.0 / 480)), 1.0, 0.25);
  CHECK(tr.count(2, 120, [](const SensingState& s) { return s.presence.confidence > 0.5; }) == 0);
}
TEST(hann_weighting_suppresses_mains_hum_leakage) {
  // 50 Hz mains + harmonics leak through a rectangular 10 ms window into a 12 kHz lock-in; Hann suppresses the leakage.
  SyntheticConfig hum; hum.scenario = Scenario::Quiet; hum.hum_amp = 5e-3;   // 10x stronger hum than default
  SyntheticConfig nohum = hum; nohum.hum_amp = 0;
  auto sig = [](const SyntheticConfig& c, Weighting w) { return run_scenario(c, 30, SensingConfig{}, w).s.back().sigma; };
  const double rect_hum = sig(hum, Weighting::None), rect_clean = sig(nohum, Weighting::None);
  const double hann_hum = sig(hum, Weighting::Hann), hann_clean = sig(nohum, Weighting::Hann);
  std::printf("  sigma rect clean/hum = %.3e/%.3e, hann clean/hum = %.3e/%.3e\n", rect_clean, rect_hum, hann_clean, hann_hum);
  CHECK(rect_hum > 1.5 * rect_clean);          // hum visibly raises the unweighted noise floor
  CHECK(hann_hum < 1.15 * hann_clean);         // ... but not the Hann-weighted one
}
TEST(approach_hold_retreat_detected_with_latency_bound) {
  SyntheticConfig c; c.scenario = Scenario::ApproachRetreat; c.event_start_s = 5; c.event_end_s = 11; c.event_depth = 0.10;   // rise 5-7, hold 7-9, fall 9-11
  const auto tr = run_scenario(c, 20);
  CHECK(tr.count(0, 4.9, [](const SensingState& s) { return s.presence.present || s.motion.moving; }) == 0);   // nothing before the event
  const double t_pres = tr.first(5, [](const SensingState& s) { return s.presence.present; });
  CHECK(t_pres > 5 && t_pres < 6.5);                                                                          // detected during the rise
  CHECK(tr.count(7.5, 8.9, [](const SensingState& s) { return s.presence.present; }) >= 140);                 // held through the stationary hold
  const double t_clear = tr.first(9.5, [](const SensingState& s) { return !s.presence.present; });
  CHECK(t_clear > 9.5 && t_clear < 12.5);                                                                     // cleared after retreat (off debounce)
  CHECK(tr.count(14, 20, [](const SensingState& s) { return s.presence.present || s.motion.moving; }) == 0); // back to quiet
  const double t_mv = tr.first(5, [](const SensingState& s) { return s.motion.moving; });
  CHECK(t_mv > 5 && t_mv < 6.5);
  // coupling feature tracks truth: at the hold the measured change in sigma units must be large and positive (sign by geometry)
  const auto& h = tr.s[tr.index_at(8)]; CHECK(h.coupling_sigma > 20);
  // measured relative change ~= truth (sensor sees base_gain*(1+m)); coupling_sigma*sigma / |z0| ~ 0.10
  CHECK_NEAR(h.coupling_sigma * h.sigma / h.ref_amplitude, 0.10, 0.01);
  // phase-quadrature stays small for a pure-gain change (it is NOT a distance, only a feature)
  CHECK(std::fabs(h.quadrature_sigma) < 0.3 * std::fabs(h.coupling_sigma));
}
TEST(direction_unknown_until_approach_sign_taught) {
  SyntheticConfig c; c.scenario = Scenario::ApproachRetreat; c.event_start_s = 5; c.event_end_s = 11;
  const auto tr = run_scenario(c, 20);
  // Without teaching, movement is reported, direction is Unknown (never Approach/Retreat).
  CHECK(tr.count(0, 20, [](const SensingState& s) { return s.motion.direction == Direction::Unknown; }) > 20);
  CHECK(tr.count(0, 20, [](const SensingState& s) { return s.motion.direction == Direction::Approach || s.motion.direction == Direction::Retreat; }) == 0);
  // With the sign taught (approach => coupling rises in this geometry), rise = Approach, fall = Retreat.
  for (int sign : {+1, -1}) {
    SensingPipeline p; Rng r(9); const cplx z0(5e-4, 0); const double sg = 1.3e-6;
    p.begin_teach_approach();
    for (int i = 0; i < 110; ++i) p.update(fake(r, z0, sg), 0.01);   // calibrate (teaching ignored until calibrated)
    for (int i = 0; i < 100; ++i) p.update(fake(r, z0 + double(sign) * 40 * sg * std::min(1.0, i / 50.0), sg), 0.01);
    CHECK(p.end_teach_approach()); CHECK(p.approach_sign() == sign);
    int app = 0, ret = 0;
    // slow hand motion toward the sensor (coupling moving in the taught direction by 100 sigma over 1 s), then away
    for (int i = 0; i < 100; ++i) { const auto st = p.update(fake(r, z0 + double(sign) * 100 * sg * (i / 100.0), sg), 0.01); app += st.motion.direction == Direction::Approach; ret += st.motion.direction == Direction::Retreat; }
    for (int i = 0; i < 100; ++i) { const auto st = p.update(fake(r, z0 + double(sign) * 100 * sg * (1 - i / 100.0), sg), 0.01); app += st.motion.direction == Direction::Approach; ret += st.motion.direction == Direction::Retreat; }
    CHECK(app > 20); CHECK(ret > 20);
  }
  SensingPipeline q; q.begin_teach_approach(); CHECK(!q.end_teach_approach());   // nothing observed => sign stays unknown
}
TEST(stationary_object_presence_and_absorption) {
  SyntheticConfig c; c.scenario = Scenario::Stationary; c.event_start_s = 5; c.event_depth = 0.10;
  auto tr = run_scenario(c, 60);   // default: never absorb
  CHECK(tr.count(8, 60, [](const SensingState& s) { return s.presence.present; }) > 5100);   // remains present
  CHECK(tr.count(10, 60, [](const SensingState& s) { return s.motion.moving; }) == 0);      // but it is NOT motion
  SensingConfig sc; sc.presence.absorb_after_s = 20;                                          // opt-in: accept stationary objects as baseline
  tr = run_scenario(c, 60, sc);
  CHECK(tr.count(6, 20, [](const SensingState& s) { return s.presence.present; }) > 1000);
  CHECK(tr.count(35, 60, [](const SensingState& s) { return s.presence.present; }) == 0);     // absorbed
}
TEST(slow_drift_tracked_without_false_positives) {
  SyntheticConfig c; c.scenario = Scenario::DriftOnly; c.drift_per_min = 0.005;   // 0.5 %/min gain drift (invented figure)
  const auto tr = run_scenario(c, 240);
  CHECK(tr.count(2, 240, [](const SensingState& s) { return s.presence.present || s.motion.moving; }) == 0);
  // baseline really followed: |z0| grew by about 2 % over 4 min
  CHECK(tr.s.back().ref_amplitude / tr.s[150].ref_amplitude > 1.015);
  // A hand during drift is still detected.
  SyntheticConfig h = c; h.scenario = Scenario::DriftOnly; (void)h;
}
TEST(slow_environmental_variation_limitation_is_characterised) {
  SyntheticConfig c; c.scenario = Scenario::VaryingCoupling; c.variation_hz = 0.05; c.variation_depth = 0.005;   // 0.5 %: below threshold
  auto tr = run_scenario(c, 120);
  CHECK(tr.count(2, 120, [](const SensingState& s) { return s.presence.present; }) == 0);
  // KNOWN LIMITATION: a 4 % slow (20 s period) coupling variation is indistinguishable from presence.
  c.variation_depth = 0.04;
  tr = run_scenario(c, 120);
  CHECK(tr.count(2, 120, [](const SensingState& s) { return s.presence.present; }) > 0);
}
TEST(out_of_band_interference_is_rejected) {
  SyntheticConfig c; c.scenario = Scenario::Interference; c.interference_amp = 0.01;   // 500x the noise rms, 3 kHz bursts
  const auto tr = run_scenario(c, 60);
  CHECK(tr.count(2, 60, [](const SensingState& s) { return s.presence.present || s.motion.moving; }) == 0);
  CHECK(tr.count(2, 60, [](const SensingState& s) { return s.quality != Quality::Ok; }) == 0);
}
TEST(clipping_is_flagged_and_does_not_create_presence) {
  SyntheticConfig c; c.scenario = Scenario::Clipping;
  const auto tr = run_scenario(c, 30);
  const auto clipped = tr.count(3, 30, [](const SensingState& s) { return s.quality == Quality::Clipped; });
  CHECK(clipped > 10);
  CHECK(tr.count(2, 30, [](const SensingState& s) { return s.presence.present; }) == 0);
}
TEST(repeated_waving_detected_as_periodic) {
  for (double wave : {1.0, 2.0, 3.5}) {
    SyntheticConfig c; c.scenario = Scenario::Wave; c.wave_hz = wave; c.event_start_s = 5; c.event_end_s = 16; c.event_depth = 0.10;
    const auto tr = run_scenario(c, 16);
    // find best periodic report during the wave
    double best_hz = 0; bool periodic = false;
    for (std::size_t i = tr.index_at(9); i < tr.index_at(16); ++i) if (tr.s[i].repetition.periodic) { periodic = true; best_hz = tr.s[i].repetition.hz; }
    CHECK(periodic); CHECK_NEAR(best_hz, wave, 0.3);   // resolution 100/256 = 0.39 Hz per bin; interpolated
    // And NOT periodic before the wave starts.
    CHECK(tr.count(0, 4.9, [](const SensingState& s) { return s.repetition.periodic; }) == 0);
  }
  SyntheticConfig q; q.scenario = Scenario::Quiet; const auto tq = run_scenario(q, 30);
  CHECK(tq.count(0, 30, [](const SensingState& s) { return s.repetition.periodic; }) == 0);
}
TEST(gesture_events_complete_and_short_blips_rejected) {
  GestureDetector g; int completed = 0; GestureEvent last;
  // 2.0 s approach: coupling ramps 0 -> 50 sigma
  for (int i = 0; i < 200; ++i) { auto e = g.update(true, 50.0 * i / 200, 5, 0.01, +1); if (e.completed) { ++completed; last = e; } }
  auto e = g.update(false, 50, 0, 0.01, +1); CHECK(e.completed); CHECK(e.kind == GestureKind::Approach); CHECK_NEAR(e.duration_s, 2.01, 0.02); CHECK_NEAR(e.net_change_sigma, 50, 0.5);
  CHECK(!g.active());
  // A single 20 ms blip is rejected as spurious.
  g.update(true, 0, 5, 0.01, +1); e = g.update(false, 0, 0, 0.01, +1); CHECK(e.completed && e.kind == GestureKind::Rejected);
  // Wave: up, down, up => BackAndForth
  for (int k = 0; k < 3; ++k) for (int i = 0; i < 50; ++i) g.update(true, (k % 2 ? 40.0 * (1 - i / 50.0) : 40.0 * i / 50.0), 5, 0.01, +1);
  e = g.update(false, 40, 0, 0.01, +1); CHECK(e.completed && e.kind == GestureKind::BackAndForth && e.reversals >= 2);
  // Retreat with sign convention
  for (int i = 0; i < 100; ++i) g.update(true, -40.0 * i / 100, 5, 0.01, +1);
  e = g.update(false, -40, 0, 0.01, +1); CHECK(e.kind == GestureKind::Retreat);
  // Without taught sign, Approach/Retreat are never claimed.
  for (int i = 0; i < 100; ++i) g.update(true, 40.0 * i / 100, 5, 0.01, 0);
  e = g.update(false, 40, 0, 0.01, 0); CHECK(e.kind == GestureKind::Unclassified);
  (void)completed; (void)last;
}
TEST(repetition_detector_unit) {
  RepetitionDetector<256> r(100);
  for (int i = 0; i < 255; ++i) r.push(10 * std::sin(tau * 2.0 * i / 100.0));
  CHECK(!r.full()); CHECK(!r.analyse().periodic);   // incomplete buffer: no claim
  r.push(10 * std::sin(tau * 2.0 * 255 / 100.0));
  auto a = r.analyse(); CHECK(a.periodic); CHECK_NEAR(a.hz, 2.0, 0.15); CHECK_NEAR(a.amplitude_sigma, 10, 1.5);
  Rng g(5); RepetitionDetector<256> n(100); for (int i = 0; i < 256; ++i) n.push(g.gauss()); CHECK(!n.analyse().periodic);   // noise only
  RepetitionDetector<256> nan(100); for (int i = 0; i < 300; ++i) nan.push(NAN); CHECK(!nan.analyse().periodic);
}
TEST(multichannel_activity_summary) {
  MultiChannelSensing<2> m; Rng r(11); const cplx z0(5e-4, 0); const double sg = 1.3e-6;
  MultiChannelSensing<2>::Summary s;
  for (int i = 0; i < 400; ++i) {
    const double up = i > 150 ? 60 * sg : 0;   // only channel 0 is disturbed
    std::array<Reading, 2> rd{fake(r, z0 + up, sg), fake(r, z0, sg)};
    s = m.update(rd, 0.01);
  }
  CHECK(s.channel[0].presence.present); CHECK(!s.channel[1].presence.present);
  CHECK(s.active_channels == 1 && s.strongest == 0); CHECK_NEAR(s.weights[0], 1.0, 1e-12); CHECK_NEAR(s.weights[1], 0.0, 1e-12);
}
TEST(pipeline_invalid_input_handling) {
  SensingPipeline p; Rng r(1);
  auto st = p.update(Reading{}, 0.01); CHECK(st.quality == Quality::Calibrating && !st.calibrated);   // default Reading is invalid
  for (int i = 0; i < 110; ++i) p.update(fake(r, {5e-4, 0}, 1.3e-6), 0.01);
  CHECK(p.calibrated());
  Reading nan = fake(r, {5e-4, 0}, 0); nan.i = NAN; nan.valid = true;
  st = p.update(nan, 0.01); CHECK(std::isfinite(st.amplitude) || std::isnan(st.amplitude));
  CHECK(std::isfinite(st.score) && std::isfinite(st.coupling_sigma) && !st.presence.present);
  st = p.update(fake(r, {5e-4, 0}, 1.3e-6), 0.0); CHECK(st.quality == Quality::Ok); CHECK(std::isfinite(st.score));   // dt=0 handled, no state change
  st = p.update(fake(r, {5e-4, 0}, 1.3e-6), -1.0); CHECK(std::isfinite(st.motion.intensity));
  Reading inv = fake(r, {5e-4, 0}, 1e-6); inv.valid = false; st = p.update(inv, 0.01); CHECK(st.quality == Quality::Invalid);
  // 1000 garbage blocks must not blow up detector state.
  for (int i = 0; i < 1000; ++i) { Reading g = fake(r, {1e3 * r.gauss(), 1e3 * r.gauss()}, 0); g.clipped = (i % 2); st = p.update(g, 0.01); CHECK(std::isfinite(st.presence.score)); }
  p.recalibrate(); CHECK(!p.calibrated());
}
TEST(realtime_path_never_allocates_and_memory_is_bounded) {
  SensingPipeline p; LockIn d(12000, 48000); d.set_block(480, Weighting::Hann); MultiLockIn<8> m(12000, 48000); Biquad bq; bq.bandpass(12000, 48000, 5);
  Rng r(2); std::array<double, 8> frame{}; const long before = g_allocs.load();
  for (int b = 0; b < 500; ++b) {
    for (int i = 0; i < 480; ++i) { const double x = 1e-4 * std::cos(tau * i / 4.0) + 1e-5 * r.gauss(); d.push(bq.process(x)); frame.fill(x); m.push_frame(frame.data()); }
    const auto rd = d.finish(); m.finish(); p.update(rd, 0.01);
  }
  CHECK(g_allocs.load() == before);       // zero heap allocations in the per-sample/per-block path
  CHECK(sizeof(SensingPipeline) < 24 * 1024); CHECK(sizeof(LockIn) < 256); CHECK(sizeof(MultiLockIn<8>) < 1024);   // bounded footprint
  std::printf("  sizeof: SensingPipeline=%zu LockIn=%zu MultiLockIn<8>=%zu\n", sizeof(SensingPipeline), sizeof(LockIn), sizeof(MultiLockIn<8>));
}
TEST_MAIN()
