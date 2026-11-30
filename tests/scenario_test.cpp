#include "check.hpp"
#include "scenario_runner.hpp"
#include "../engine/correlation.hpp"
using namespace fwi; using namespace fwi_test;

TEST(synthetic_generator_is_deterministic) {
  SyntheticConfig c; c.scenario = Scenario::Wave; c.seed = 99;
  std::vector<double> out(4800, 0.05), a(4800), b(4800); SyntheticLoopback x(c), y(c);
  x.process(out.data(), a.data(), out.size()); y.process(out.data(), b.data(), out.size());
  CHECK(a == b);
  SyntheticConfig d = c; d.seed = 100; SyntheticLoopback z(d); std::vector<double> e(4800); z.process(out.data(), e.data(), out.size()); CHECK(a != e);
  x.reset(); std::vector<double> a2(4800); x.process(out.data(), a2.data(), out.size()); CHECK(a == a2);   // reset restores the stream
  Rng r1(5), r2(5); for (int i = 0; i < 1000; ++i) CHECK(r1.gauss() == r2.gauss());
}
TEST(rng_gaussian_statistics) {
  Rng r(1); double s = 0, s2 = 0; const int n = 200000; for (int i = 0; i < n; ++i) { const double g = r.gauss(); s += g; s2 += g * g; }
  CHECK_NEAR(s / n, 0, 0.01); CHECK_NEAR(s2 / n, 1.0, 0.02);
}
TEST(scenario_names_round_trip) {
  for (Scenario s : {Scenario::Quiet, Scenario::ApproachRetreat, Scenario::Stationary, Scenario::Wave, Scenario::DriftOnly, Scenario::Interference, Scenario::Clipping, Scenario::VaryingCoupling}) { Scenario o = Scenario::Quiet; CHECK(parse_scenario(to_string(s), o)); CHECK(o == s); }
  Scenario o = Scenario::Quiet; CHECK(!parse_scenario("bogus", o));
}
TEST(synthetic_truth_shapes) {
  SyntheticConfig c; c.scenario = Scenario::ApproachRetreat; c.event_start_s = 5; c.event_end_s = 11; c.event_depth = 0.2; SyntheticLoopback l(c);
  CHECK(l.truth_coupling(4.99) == 0); CHECK_NEAR(l.truth_coupling(8), 0.2, 1e-12); CHECK_NEAR(l.truth_coupling(6), 0.1, 1e-12); CHECK(l.truth_coupling(11.5) == 0); CHECK_NEAR(l.truth_coupling(10), 0.1, 1e-12);
  c.scenario = Scenario::Stationary; SyntheticLoopback s(c); CHECK(s.truth_coupling(4) == 0); CHECK_NEAR(s.truth_coupling(100), 0.2, 1e-12);
  c.scenario = Scenario::DriftOnly; c.drift_per_min = 0.01; SyntheticLoopback d(c); CHECK_NEAR(d.truth_coupling(60), 0.01, 1e-12);
}
TEST(latency_estimation_through_simulated_backend) {
  for (int lat : {0, 17, 96, 480, 1000}) {
    SyntheticConfig sc; sc.latency_samples = lat; sc.hum_amp = 0; sc.noise_rms = 1e-5; sc.base_gain = 0.5;
    SimulatedFieldBackend be(sc); BackendConfig bc; bc.in_channels = 1; bc.out_channels = 1; bc.period_frames = 480; std::string err; CHECK(be.open(bc, err));
    SweepConfig sw; sw.start_hz = 200; sw.stop_hz = 12000; sw.seconds = 0.25; sw.amplitude = 0.3; Sweep s(sw);
    std::vector<double> chirp; while (!s.done()) chirp.push_back(s.next());
    const std::size_t total = 480 * 60; std::vector<float> out(total, 0.f), in(total, 0.f);
    const std::size_t lead = 2400; for (std::size_t i = 0; i < chirp.size(); ++i) out[lead + i] = float(chirp[i]);
    for (std::size_t p = 0; p < total; p += 480) CHECK(be.duplex(out.data() + p, in.data() + p, 480));
    std::vector<double> rec(in.begin(), in.end());
    const auto e = estimate_lag(chirp.data(), rec.data() + lead, chirp.size(), 1500);
    CHECK(e.valid); CHECK_NEAR(e.lag_samples, double(lat), 0.15); CHECK(e.score > 0.9);
    CHECK(be.info().simulated);
  }
}
TEST(simulated_backend_multichannel_and_validation) {
  SyntheticConfig sc; sc.base_gain = 0.1; sc.noise_rms = 0; sc.hum_amp = 0; sc.latency_samples = 3;
  SimulatedFieldBackend be(sc); BackendConfig bc; bc.in_channels = 4; bc.out_channels = 2; bc.period_frames = 64; std::string err; CHECK(be.open(bc, err));
  std::vector<float> out(64 * 2), in(64 * 4);
  for (int k = 0; k < 64; ++k) { out[k * 2] = k == 0 ? 1.f : 0.f; out[k * 2 + 1] = k == 1 ? 1.f : 0.f; }   // impulses on out0@0 and out1@1
  CHECK(be.duplex(out.data(), in.data(), 64));
  // input c listens to output c%2: in0,in2 <- out0 (impulse at 0 => 3), in1,in3 <- out1 (impulse at 1 => 4)
  CHECK_NEAR(in[3 * 4 + 0], 0.1, 1e-6); CHECK_NEAR(in[3 * 4 + 2], 0.1, 1e-6); CHECK_NEAR(in[4 * 4 + 1], 0.1, 1e-6); CHECK_NEAR(in[4 * 4 + 3], 0.1, 1e-6);
  CHECK_NEAR(in[4 * 4 + 0], 0, 1e-9);   // out0's impulse isn't heard at sample 4
  SimulatedFieldBackend bad; BackendConfig b0; b0.in_channels = 0; CHECK(!bad.open(b0, err)); CHECK(!err.empty());
  BackendConfig b1; b1.rate = NAN; CHECK(!bad.open(b1, err));
  CHECK(!bad.duplex(out.data(), in.data(), 64));   // not open
  CHECK(be.duplex(nullptr, in.data(), 64));        // null output = silence
  be.close(); CHECK(!be.duplex(out.data(), in.data(), 64));
  // frame counts larger than the configured period are processed in chunks
  SimulatedFieldBackend be2(sc); CHECK(be2.open(bc, err)); std::vector<float> o2(500 * 2, 0.f), i2(500 * 4); CHECK(be2.duplex(o2.data(), i2.data(), 500));
}
TEST(multichannel_end_to_end_two_inputs_one_disturbed) {
  // Two independent simulated channels; only channel 0 gets the event (others quiet): sensing tells them apart.
  const double fs = 48000; const std::size_t N = 480;
  SyntheticConfig a; a.scenario = Scenario::ApproachRetreat; a.event_start_s = 4; a.event_end_s = 10; a.seed = 1;
  SyntheticConfig b; b.scenario = Scenario::Quiet; b.seed = 2;
  SyntheticLoopback la(a), lb(b); ReferenceGenerator g; g.amplitude = 0.1;
  MultiLockIn<2> m(12000, fs); m.set_block(N, Weighting::Hann); m.reference_state().set_delay_samples(96);
  MultiChannelSensing<2> ms; std::vector<double> out(N), ia(N), ib(N); MultiChannelSensing<2>::Summary s; double max_w0 = 0; std::size_t both_active = 0;
  for (int blk = 0; blk < 1600; ++blk) {
    for (auto& v : out) v = g.next(Wave::Sine, 12000, fs);
    la.process(out.data(), ia.data(), N); lb.process(out.data(), ib.data(), N);
    for (std::size_t i = 0; i < N; ++i) { const double f[2] = {ia[i], ib[i]}; m.push_frame(f); }
    s = ms.update(m.finish(), 0.01);
    if (blk > 700 && blk < 900) { max_w0 = std::max(max_w0, s.weights[0]); both_active += s.channel[1].presence.present; }
  }
  CHECK(max_w0 > 0.99); CHECK(both_active == 0);   // during the hold only channel 0 is active
  CHECK(!s.channel[0].presence.present && !s.channel[1].presence.present);   // after retreat
}
TEST_MAIN()
