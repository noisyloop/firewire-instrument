// Runs the full chain on SIMULATED data:
//   ReferenceGenerator -> SyntheticLoopback -> LockIn -> SensingPipeline
// Used by tests; results validate algorithms only, not physical hardware.
#pragma once
#include "../engine/lockin.hpp"
#include "../engine/signal_generator.hpp"
#include "../platform/synthetic.hpp"
#include "../sensing/pipeline.hpp"
#include <functional>
#include <vector>

namespace fwi_test {
using namespace fwi;

struct Trace {
  std::vector<SensingState> s;
  std::vector<double> truth;  // ground-truth fractional coupling change at each block start
  double dt = 0.01;
  std::size_t index_at(double t) const { return std::min(s.size() - 1, std::size_t(t / dt)); }
  std::size_t count(double t0, double t1, const std::function<bool(const SensingState&)>& p) const {
    std::size_t n = 0;
    for (std::size_t i = index_at(t0); i < s.size() && double(i) * dt < t1; ++i) n += p(s[i]);
    return n;
  }
  // First time >= t0 at which p holds; negative if never.
  double first(double t0, const std::function<bool(const SensingState&)>& p) const {
    for (std::size_t i = index_at(t0); i < s.size(); ++i) if (p(s[i])) return double(i) * dt;
    return -1;
  }
};

inline Trace run_scenario(const SyntheticConfig& cfg, double seconds, const SensingConfig& sc = SensingConfig{}, Weighting w = Weighting::Hann,
                          double carrier_hz = 12000, std::size_t block = 480, double drive_amp = 0.1) {
  Trace tr; tr.dt = double(block) / cfg.rate;
  SyntheticLoopback loop(cfg);
  ReferenceGenerator gen; gen.amplitude = drive_amp;
  LockIn det(carrier_hz, cfg.rate); det.set_delay_samples(cfg.latency_samples); det.set_block(block, w);
  SensingPipeline pipe(sc);
  std::vector<double> out(block), in(block);
  const std::size_t blocks = std::size_t(seconds / tr.dt);
  for (std::size_t b = 0; b < blocks; ++b) {
    tr.truth.push_back(loop.truth_coupling(loop.time()));
    for (auto& v : out) v = gen.next(Wave::Sine, carrier_hz, cfg.rate);
    loop.process(out.data(), in.data(), block);
    for (double v : in) det.push(v);
    tr.s.push_back(pipe.update(det.finish(), tr.dt));
  }
  return tr;
}
}  // namespace fwi_test
