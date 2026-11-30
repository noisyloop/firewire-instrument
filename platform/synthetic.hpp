// Deterministic synthetic DAC -> coupling -> ADC loop for algorithm
// development and tests. EVERYTHING produced here is SIMULATED. It validates
// signal-processing code, not hardware feasibility: the coupling model,
// noise levels and depths are invented parameters, not measurements.
#pragma once
#include "audio_backend.hpp"
#include "../engine/common.hpp"
#include <algorithm>
#include <cstdint>
#include <string>

namespace fwi {

// PCG32 + Box-Muller: identical sequences on every platform/stdlib.
class Rng {
  std::uint64_t s_ = 0x853c49e6748fea9bULL, inc_ = 0xda3e39cb94b95bdbULL;
  bool have_ = false; double spare_ = 0;
public:
  explicit Rng(std::uint64_t seed = 1) noexcept { s_ = 0; next_u32(); s_ += seed; next_u32(); }
  std::uint32_t next_u32() noexcept {
    const std::uint64_t old = s_; s_ = old * 6364136223846793005ULL + inc_;
    const std::uint32_t x = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u), r = static_cast<std::uint32_t>(old >> 59u);
    return (x >> r) | (x << ((~r + 1u) & 31u));
  }
  double uniform() noexcept { return (double(next_u32()) + 0.5) / 4294967296.0; }
  double gauss() noexcept {
    if (have_) { have_ = false; return spare_; }
    const double u = uniform(), v = uniform(), r = std::sqrt(-2 * std::log(u));
    spare_ = r * std::sin(tau * v); have_ = true;
    return r * std::cos(tau * v);
  }
};

enum class Scenario {
  Quiet,             // nothing moves
  ApproachRetreat,   // one hand approach, hold, retreat
  Stationary,        // object placed at t=event_start and left
  Wave,              // repeated waving at wave_hz during [event_start, event_end]
  DriftOnly,         // slow gain drift, no event
  Interference,      // out-of-band interference bursts, no coupling event
  Clipping,          // ADC overload bursts
  VaryingCoupling    // slow environmental coupling variation, no hand
};
inline const char* to_string(Scenario s) noexcept {
  switch (s) { case Scenario::Quiet: return "quiet"; case Scenario::ApproachRetreat: return "approach_retreat"; case Scenario::Stationary: return "stationary";
    case Scenario::Wave: return "wave"; case Scenario::DriftOnly: return "drift"; case Scenario::Interference: return "interference";
    case Scenario::Clipping: return "clipping"; case Scenario::VaryingCoupling: return "varying_coupling"; }
  return "?";
}
inline bool parse_scenario(const std::string& n, Scenario& out) noexcept {
  for (Scenario s : {Scenario::Quiet, Scenario::ApproachRetreat, Scenario::Stationary, Scenario::Wave, Scenario::DriftOnly,
                     Scenario::Interference, Scenario::Clipping, Scenario::VaryingCoupling})
    if (n == to_string(s)) { out = s; return true; }
  return false;
}

struct SyntheticConfig {
  Scenario scenario = Scenario::Quiet;
  double rate = 48000;
  int latency_samples = 96;          // DAC->ADC round trip (integer, invented)
  double base_gain = 5e-3;           // loop gain at baseline (invented)
  double event_depth = 0.10;         // fractional gain change at event peak; negative = coupling decreases
  double event_start_s = 5, event_end_s = 8;
  double wave_hz = 2.0;
  double noise_rms = 2e-5;           // white input noise per sample
  double hum_hz = 50, hum_amp = 5e-4;// mains + 2nd/3rd harmonic
  double drift_per_min = 0.005;      // fractional gain drift per minute (DriftOnly)
  double interference_hz = 3000, interference_amp = 0.01;
  double variation_hz = 0.05, variation_depth = 0.04;
  std::uint64_t seed = 12345;
};

class SyntheticLoopback {
  SyntheticConfig c_;
  Rng rng_;
  std::vector<double> line_;
  std::size_t pos_ = 0;
  std::uint64_t n_ = 0;
public:
  explicit SyntheticLoopback(const SyntheticConfig& c = {}) : c_(c), rng_(c.seed), line_(std::size_t(std::max(c.latency_samples, 0)) + 1, 0.0) {}
  const SyntheticConfig& config() const noexcept { return c_; }
  double time() const noexcept { return double(n_) / c_.rate; }
  void reset() { n_ = 0; pos_ = 0; std::fill(line_.begin(), line_.end(), 0.0); rng_ = Rng(c_.seed); }

  // Ground-truth relative coupling change m(t) (fractional gain change).
  double truth_coupling(double t) const noexcept {
    const double s = c_.event_start_s, e = c_.event_end_s, d = c_.event_depth;
    switch (c_.scenario) {
      case Scenario::ApproachRetreat: {
        if (t < s || t > e) return 0;
        const double u = (t - s) / (e - s);  // 0..1: rise 0-1/3, hold 1/3-2/3, fall 2/3-1
        if (u < 1.0 / 3) return d * 0.5 * (1 - std::cos(pi * u * 3));
        if (u < 2.0 / 3) return d;
        return d * 0.5 * (1 + std::cos(pi * (u - 2.0 / 3) * 3));
      }
      case Scenario::Stationary: return t < s ? 0 : d * std::min(1.0, (t - s) / 0.5);
      case Scenario::Wave: return (t < s || t > e) ? 0 : d * 0.5 * (1 - std::cos(tau * c_.wave_hz * (t - s)));
      case Scenario::DriftOnly: return c_.drift_per_min * t / 60.0;
      case Scenario::VaryingCoupling: return c_.variation_depth * std::sin(tau * c_.variation_hz * t);
      default: return 0;
    }
  }

  // out[0..n) -> in[0..n). Same buffer must not alias.
  void process(const double* out, double* in, std::size_t n) {
    for (std::size_t k = 0; k < n; ++k) {
      const double t = double(n_) / c_.rate;
      line_[pos_] = out ? out[k] : 0.0;
      const std::size_t rd = (pos_ + 1) % line_.size();  // oldest sample = latency_samples ago
      const double delayed = line_[rd];
      pos_ = (pos_ + 1) % line_.size();
      double x = c_.base_gain * (1.0 + truth_coupling(t)) * delayed;
      x += c_.noise_rms * rng_.gauss();
      x += c_.hum_amp * (std::sin(tau * c_.hum_hz * t) + 0.5 * std::sin(tau * 2 * c_.hum_hz * t + 1.0) + 0.25 * std::sin(tau * 3 * c_.hum_hz * t + 2.0));
      if (c_.scenario == Scenario::Interference) {
        const double ph = std::fmod(t, 1.5);  // 0.3 s bursts every 1.5 s, after t=1 s
        if (t > 1.0 && ph < 0.3) x += c_.interference_amp * std::sin(tau * c_.interference_hz * t);
      }
      if (c_.scenario == Scenario::Clipping && t > 3.0 && std::fmod(t, 2.0) < 0.05) x += 1.5 * std::sin(tau * 400 * t);
      in[k] = std::clamp(x, -1.0, 1.0);  // ADC full scale
      ++n_;
    }
  }
};

// Simulated duplex backend. Input channel c is a SyntheticLoopback of output
// channel (c % out_channels), each with its own noise seed.
class SimulatedFieldBackend final : public AudioBackend {
  SyntheticConfig sc_;
  BackendConfig cfg_;
  std::vector<SyntheticLoopback> ch_;
  std::vector<double> tmp_out_, tmp_in_;
  bool open_ = false;
public:
  explicit SimulatedFieldBackend(const SyntheticConfig& sc = {}) : sc_(sc) {}
  bool open(const BackendConfig& cfg, std::string& error) override {
    if (!valid_rate(cfg.rate) || cfg.in_channels == 0 || cfg.out_channels == 0 || cfg.period_frames == 0) { error = "invalid backend configuration"; return false; }
    cfg_ = cfg; sc_.rate = cfg.rate;
    ch_.clear();
    for (unsigned c = 0; c < cfg.in_channels; ++c) { SyntheticConfig s = sc_; s.seed = sc_.seed + 7919ULL * c; ch_.emplace_back(s); }
    tmp_out_.assign(cfg.period_frames, 0.0); tmp_in_.assign(cfg.period_frames, 0.0);
    open_ = true; return true;
  }
  bool duplex(const float* out, float* in, std::size_t frames) override {
    if (!open_ || !in) return false;
    for (std::size_t base = 0; base < frames; base += tmp_out_.size()) {
      const std::size_t n = std::min(tmp_out_.size(), frames - base);
      for (unsigned c = 0; c < cfg_.in_channels; ++c) {
        const unsigned oc = c % cfg_.out_channels;
        for (std::size_t k = 0; k < n; ++k) tmp_out_[k] = out ? out[(base + k) * cfg_.out_channels + oc] : 0.0f;
        ch_[c].process(tmp_out_.data(), tmp_in_.data(), n);
        for (std::size_t k = 0; k < n; ++k) in[(base + k) * cfg_.in_channels + c] = float(tmp_in_[k]);
      }
    }
    return true;
  }
  void close() override { open_ = false; }
  BackendInfo info() const override {
    BackendInfo i; i.name = "simulated-field"; i.device = std::string("scenario:") + to_string(sc_.scenario); i.simulated = true;
    i.rate = cfg_.rate; i.in_channels = cfg_.in_channels; i.out_channels = cfg_.out_channels; i.period_frames = cfg_.period_frames;
    i.sample_format = "float32 (synthetic)"; i.note = "SIMULATED DATA - not a physical measurement";
    return i;
  }
};

}  // namespace fwi
