// fwi_record - experiment recorder / characterisation runner.
//
//   fwi_record <command> [--option value ...]
//
// Commands: record | noise | latency | sweep | thd | crosstalk | help
//
// Backends:  --backend sim     (default) deterministic SIMULATED data - always labelled as such
//            --backend alsa    native full-duplex audio on the Linux host (physical measurement)
//
// Everything written carries metadata (JSON sidecar + '#' comment header in CSV) stating whether
// the data is simulated or measured. Nothing here writes to device registers or firmware.
#include "../engine/correlation.hpp"
#include "../engine/fft.hpp"
#include "../engine/lockin.hpp"
#include "../engine/signal_generator.hpp"
#include "../engine/stats.hpp"
#include "../platform/audio_backend.hpp"
#include "../platform/export.hpp"
#include "../platform/synthetic.hpp"
#include "../sensing/pipeline.hpp"
#ifdef FWI_HAVE_ALSA
#include "../platform/linux/alsa_backend.hpp"
#endif
#include <algorithm>
#include <csignal>
#include <ctime>
#include <iostream>
#include <memory>
#include <sstream>
#include <sys/stat.h>

using namespace fwi;

static volatile std::sig_atomic_t g_stop = 0;
static void on_sigint(int) { g_stop = 1; }

struct Args {
  std::string cmd;
  std::map<std::string, std::string> kv;
  bool has(const std::string& k) const { return kv.count(k) > 0; }
  std::string str(const std::string& k, const std::string& d = "") const { auto i = kv.find(k); return i == kv.end() ? d : i->second; }
  double num(const std::string& k, double d) const { auto i = kv.find(k); if (i == kv.end()) return d; char* e = nullptr; const double v = std::strtod(i->second.c_str(), &e); return (e && *e == 0 && std::isfinite(v)) ? v : std::nan(""); }
};
static bool parse(int argc, char** argv, Args& a, std::string& err) {
  if (argc < 2) { a.cmd = "help"; return true; }
  a.cmd = argv[1];
  for (int i = 2; i < argc; ++i) {
    std::string k = argv[i];
    if (k.rfind("--", 0) != 0) { err = "unexpected argument: " + k; return false; }
    k = k.substr(2);
    static const char* flags[] = {"attest-safe", "allow-high-level", "ultrasonic-ok", "control", "output-off", "quiet"};
    if (std::find_if(std::begin(flags), std::end(flags), [&](const char* f) { return k == f; }) != std::end(flags)) { a.kv[k] = "1"; continue; }
    if (i + 1 >= argc) { err = "missing value for --" + k; return false; }
    a.kv[k] = argv[++i];
  }
  return true;
}

static void usage() {
  std::puts(R"(fwi_record - experiment recorder (SIMULATED unless --backend alsa)

  fwi_record record    --seconds 30 [--carrier 12000] [--amplitude 0.05] [--calibration-seconds 3]
  fwi_record noise     --seconds 10                       (output disabled: idle input noise + spectrum peaks)
  fwi_record latency   [--repeats 5]                      (needs a loopback path out->in)
  fwi_record sweep     --start 100 --stop 18000 --steps 20 [--dwell 0.5] [--control]
  fwi_record thd       [--carrier 1000]                   (harmonic distortion of the loop at one frequency)
  fwi_record crosstalk [--carrier 12000]                  (drive one output, read every input)

Common options
  --backend sim|alsa     --device hw:... (alsa)       --rate 48000
  --in-channels 2        --out-channels 2             --in-channel 0   --out-channel 0
  --block 480            (frames per measurement block; 480 @ 48 kHz = 10 ms)
  --weighting hann|none  (hann: robust to non-integer cycles & mains leakage; none: best white-noise SNR)
  --delay-samples 0      (loop latency compensation; measure it with `latency`)
  --out-dir out          --name <experiment>          --condition "text"     --note "text"
  --model "M-Audio FireWire 410"  --pcb-revision "?"  --gain-note "input trim at 12 o'clock"
  --scenario quiet|approach_retreat|stationary|wave|drift|interference|clipping|varying_coupling   (sim only)
  --seed N   --depth 0.1   --event-start 5 --event-end 8   --wave-hz 2    (sim only)
  --output-off           (control: drive silence)

Safety (real hardware)
  --attest-safe          required for --backend alsa: you confirm phantom power OFF, speakers/headphones
                         disconnected, only line-level connections, nothing connected to the chassis,
                         and no two outputs wired together.
  --allow-high-level     amplitudes above 0.5 FS are refused without this
  --ultrasonic-ok --verified-bandwidth-hz N   frequencies above 20 kHz need both
  Output is silent while starting, ramps in over 0.5 s, and returns to silence on exit/Ctrl-C.
)");
}


// Provenance of ALSA data. We can only call it "measured" when the device is a direct hardware PCM
// of a card whose driver is not a virtual one. Everything else (null, plug, pulse, default, snd-dummy,
// snd-aloop...) is labelled "unverified_device": it may be a sound server or a software loopback.
static std::string classify_alsa_origin(const std::string& device) {
  std::string d = device;
  if (d.rfind("plughw:", 0) == 0) d = "hw:" + d.substr(7);
  if (d.rfind("hw:", 0) != 0) return "unverified_device";
  std::string tok = d.substr(3); tok = tok.substr(0, tok.find(','));
  if (tok.rfind("CARD=", 0) == 0) tok = tok.substr(5);
  std::ifstream f("/proc/asound/cards"); std::string line;
  while (std::getline(f, line)) {
    std::istringstream is(line); std::string num, br, drv; is >> num >> br;
    if (br.size() < 2 || br[0] != '[') continue;
    std::string id = br.substr(1); if (!id.empty() && id.back() == ']') id.pop_back(); else { std::string more; is >> more; (void)more; }
    const auto colon = line.find("]:"); if (colon == std::string::npos) continue;
    std::istringstream rest(line.substr(colon + 2)); rest >> drv;
    if (tok == num || tok == id) {
      for (const char* v : {"Dummy", "Loopback", "aloop", "Null", "VirMIDI"}) if (drv.find(v) != std::string::npos) return "unverified_device";
      return "measured";
    }
  }
  return "unverified_device";   // card not found in /proc/asound/cards: cannot verify
}

struct Ctx {
  Args a;
  std::unique_ptr<AudioBackend> be;
  BackendConfig bc;
  SyntheticConfig sc;
  ExperimentMetadata md;
  std::string dir, name;
  unsigned out_ch = 0, in_ch = 0;
  double amp = 0.05;
  bool sim = true, quiet = false;
  std::vector<float> obuf, ibuf;   // interleaved period buffers
  unsigned long last_xruns = 0;

  bool setup(std::string& err) {
    sim = a.str("backend", "sim") != "alsa";
    bc.rate = a.num("rate", 48000); bc.in_channels = unsigned(a.num("in-channels", 2)); bc.out_channels = unsigned(a.num("out-channels", 2));
    bc.period_frames = unsigned(a.num("block", 480)); bc.device = a.str("device", "default"); bc.periods = unsigned(a.num("periods", 4));
    out_ch = unsigned(a.num("out-channel", 0)); in_ch = unsigned(a.num("in-channel", 0)); amp = a.num("amplitude", 0.05); quiet = a.has("quiet");
    if (!valid_rate(bc.rate) || !(bc.period_frames >= 16) || !bc.in_channels || !bc.out_channels || bc.in_channels > 32 || bc.out_channels > 32) { err = "invalid rate/block/channel configuration"; return false; }
    if (out_ch >= bc.out_channels || in_ch >= bc.in_channels) { err = "channel index out of range"; return false; }
    if (!std::isfinite(amp) || amp < 0 || amp > 1) { err = "invalid --amplitude"; return false; }
    if (amp > 0.5 && !a.has("allow-high-level")) { err = "amplitude > 0.5 FS refused without --allow-high-level (start low: default 0.05)"; return false; }
    if (!sim && !a.has("attest-safe")) { err = "real hardware requires --attest-safe (phantom power OFF, speakers/headphones disconnected, line-level only, chassis not driven, no outputs tied together). Read docs/SAFETY.md."; return false; }
    dir = a.str("out-dir", "out"); name = a.str("name", a.cmd);
    ::mkdir(dir.c_str(), 0755);
    if (sim) {
      sc.rate = bc.rate; sc.seed = std::uint64_t(a.num("seed", 12345)); sc.event_depth = a.num("depth", 0.10);
      sc.event_start_s = a.num("event-start", 5); sc.event_end_s = a.num("event-end", 8); sc.wave_hz = a.num("wave-hz", 2);
      sc.latency_samples = int(a.num("sim-latency", 96));
      if (!parse_scenario(a.str("scenario", "quiet"), sc.scenario)) { err = "unknown --scenario"; return false; }
      be = std::make_unique<SimulatedFieldBackend>(sc);
    } else {
#ifdef FWI_HAVE_ALSA
      be = std::make_unique<AlsaBackend>();
#else
      err = "this build has no ALSA backend (libasound not found at configure time)"; return false;
#endif
    }
    if (!be->open(bc, err)) return false;
    const auto bi = be->info();
    md.created_utc = utc_now(); md.experiment = name; md.data_origin = bi.simulated ? "simulated" : classify_alsa_origin(bc.device);
    md.backend = bi.name; md.device = bi.device; md.sample_format = bi.sample_format; md.sample_rate = bc.rate;
    md.in_channels = bc.in_channels; md.out_channels = bc.out_channels; md.block_frames = bc.period_frames;
    md.device_model = a.str("model", bi.simulated ? "none (simulated)" : "unknown"); md.pcb_revision = a.str("pcb-revision", "unknown");
    md.firmware_version = a.str("firmware", "unknown"); md.gain_settings = a.str("gain-note", "not recorded");
    md.phantom_power = bi.simulated ? "n/a (simulated)" : "off (operator attested)";
    md.conditions = a.str("condition", a.has("output-off") ? "output disabled" : "output enabled"); md.notes = a.str("note", "");
    md.channel_map = a.str("channel-map", "out" + std::to_string(out_ch + 1) + " -> in" + std::to_string(in_ch + 1)); md.drive_amplitude = a.has("output-off") ? 0 : amp;
    md.extra["backend_note"] = bi.note;
    if (md.data_origin == "unverified_device") md.extra["origin_note"] = "device is not a verified physical hw: PCM (could be a sound server, plugin or virtual card); do not treat as a physical measurement";
    if (bi.simulated) md.extra["scenario"] = to_string(sc.scenario);
    obuf.assign(std::size_t(bc.period_frames) * bc.out_channels, 0.f); ibuf.assign(std::size_t(bc.period_frames) * bc.in_channels, 0.f);
    std::signal(SIGINT, on_sigint); std::signal(SIGTERM, on_sigint);
    std::fprintf(stderr, "[%s] backend=%s device=%s rate=%.0f in=%u out=%u block=%u\n", md.data_origin == "simulated" ? "SIMULATED" : (md.data_origin == "measured" ? "MEASURED" : "UNVERIFIED-DEVICE"), bi.name.c_str(), bi.device.c_str(), bc.rate, bc.in_channels, bc.out_channels, bc.period_frames);
    return true;
  }
  static std::string utc_now() { std::time_t t = std::time(nullptr); std::tm g{}; gmtime_r(&t, &g); char b[32]; std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &g); return b; }

  // One period: obuf -> device -> ibuf. Returns false on failure; sets `glitch` if an xrun occurred.
  bool exchange(bool& glitch) {
    const bool ok = be->duplex(obuf.data(), ibuf.data(), bc.period_frames);
    glitch = be->xruns() != last_xruns; last_xruns = be->xruns();
    return ok;
  }
  void silence() { std::fill(obuf.begin(), obuf.end(), 0.f); }
  // Leave the hardware silent no matter how we exit.
  void finish_silent() { silence(); bool g; for (int i = 0; i < 3; ++i) if (!exchange(g)) break; md.xruns = be->xruns(); be->close(); }
  bool check_freq(double hz, std::string& err) const {
    if (!valid_carrier(hz, bc.rate)) { err = "frequency must be between 0 and Nyquist"; return false; }
    if (hz > 20000 && !(a.has("ultrasonic-ok") && a.num("verified-bandwidth-hz", 0) >= hz)) { err = "frequencies above 20 kHz need --ultrasonic-ok and --verified-bandwidth-hz >= the frequency (analog bandwidth is NOT assumed from the sample rate)"; return false; }
    return true;
  }
  std::string path(const std::string& suffix) const { return dir + "/" + name + suffix; }
  bool save_meta() { return write_text(path(".meta.json"), metadata_json(md)); }
};

static double ramp(double t, double fade = 0.5) { return std::clamp(t / fade, 0.0, 1.0); }  // fade-in (default 0.5 s)

// ---------------------------------------------------------------- record
static int cmd_record(Ctx& c) {
  const double hz = c.a.num("carrier", 12000), secs = c.a.num("seconds", 30), cal_s = c.a.num("calibration-seconds", 3);
  std::string err; if (!c.check_freq(hz, err)) { std::cerr << err << "\n"; return 2; }
  if (!(secs > 0) || !(cal_s >= 0)) { std::cerr << "invalid duration\n"; return 2; }
  const Weighting w = c.a.str("weighting", "hann") == "none" ? Weighting::None : Weighting::Hann;
  const double delay = c.a.num("delay-samples", 0), trim = c.a.num("trim-ppm", 0);
  c.md.experiment = "record"; c.md.carrier_hz = hz; c.md.weighting = w == Weighting::Hann ? "hann" : "none"; c.md.latency_samples = delay; c.md.trim_ppm = trim;
  const unsigned N = c.bc.period_frames, IC = c.bc.in_channels; const double dt = double(N) / c.bc.rate;
  std::vector<LockIn> det; std::vector<SensingPipeline> pipe; std::vector<PhaseUnwrapper> unw(IC);
  SensingConfig sc; sc.calibration_blocks = std::size_t(std::max(8.0, cal_s / dt)); sc.block_rate_hz = 1.0 / dt; sc.min_sigma = 1e-9;
  sc.settle_blocks = std::size_t(std::ceil(0.6 / dt));   // skip the 0.5 s soft-start ramp and start-up transients
  c.md.extra["quality_codes"] = "0=ok 1=calibrating 2=invalid 3=clipped 4=nonfinite"; c.md.extra["sigma_units"] = "coupling/quadrature/score are in per-component noise sigma of the lock-in reading, not physical units";
  for (unsigned k = 0; k < IC; ++k) { det.emplace_back(hz, c.bc.rate); det.back().set_block(N, w); det.back().set_delay_samples(delay); det.back().set_trim_ppm(trim); pipe.emplace_back(sc); }
  CsvWriter csv; std::vector<std::string> cols = {"block", "time_s"};
  for (unsigned k = 0; k < IC; ++k) for (const char* n : {"i", "q", "amplitude", "phase_rad", "phase_unwrapped_rad", "clipped", "quality", "coupling_sigma", "quadrature_sigma", "noise_sigma", "score", "moving", "intensity", "coupling_rate_sigma_per_s", "present", "presence_confidence"}) cols.push_back("ch" + std::to_string(k) + "_" + n);
  if (!csv.open(c.path(".processed.csv"), c.md, cols)) { std::cerr << "cannot write " << c.path(".processed.csv") << "\n"; return 1; }
  WavWriter win, wout; win.open(c.path(".in.wav"), IC, c.bc.rate); wout.open(c.path(".out.wav"), c.bc.out_channels, c.bc.rate);
  ReferenceGenerator gen; gen.amplitude = c.a.has("output-off") ? 0 : c.amp; gen.reset(0.25);
  const std::size_t total = std::size_t(secs / dt);
  RunningStats amp_stats; std::vector<double> tt, aa;
  std::fprintf(stderr, "calibrating for %.1f s: keep everything still...\n", cal_s);
  std::size_t b = 0;
  for (; b < total && !g_stop; ++b) {
    const double t = double(b) * dt, g = ramp(t);
    for (unsigned f = 0; f < N; ++f) { const float s = float(g * gen.next(Wave::Sine, hz, c.bc.rate)); for (unsigned o = 0; o < c.bc.out_channels; ++o) c.obuf[std::size_t(f) * c.bc.out_channels + o] = (o == c.out_ch) ? s : 0.f; }
    bool glitch = false;
    if (!c.exchange(glitch)) { std::cerr << "audio backend failure\n"; c.finish_silent(); return 1; }
    win.write(c.ibuf.data(), N); wout.write(c.obuf.data(), N);
    std::vector<double> row = {double(b), t};
    for (unsigned k = 0; k < IC; ++k) {
      for (unsigned f = 0; f < N; ++f) det[k].push(double(c.ibuf[std::size_t(f) * IC + k]));
      Reading r = det[k].finish(); if (glitch) { r.valid = false; }
      const auto s = pipe[k].update(r, dt);
      const double ph = unw[k].update(r.phase());
      for (double v : {r.i, r.q, s.amplitude, s.phase, ph, double(r.clipped), double(int(s.quality)), s.coupling_sigma, s.quadrature_sigma, s.sigma, s.score, double(s.motion.moving), s.motion.intensity, s.motion.coupling_rate, double(s.presence.present), s.presence.confidence}) row.push_back(v);
      if (k == c.in_ch && s.calibrated) { amp_stats.push(s.amplitude); tt.push_back(t); aa.push_back(s.amplitude); }
      if (k == c.in_ch && !c.quiet && b % std::size_t(std::max(1.0, 1.0 / dt)) == 0)
        std::fprintf(stderr, "t=%6.1fs amp=%.3e (%.1f dBFS) %-11s %s%s\n", t, s.amplitude, db20(s.amplitude), to_string(s.quality), s.presence.present ? "PRESENT " : "", s.motion.moving ? "MOVING" : "");
    }
    csv.row(row);
  }
  c.finish_silent(); csv.close(); win.close(); wout.close();
  // Stability summary on the sensing channel: drift = LS slope of amplitude.
  double slope = 0;
  if (tt.size() > 10) { double sx = 0, sy = 0, sxx = 0, sxy = 0; const double n = double(tt.size()); for (std::size_t i = 0; i < tt.size(); ++i) { sx += tt[i]; sy += aa[i]; sxx += tt[i] * tt[i]; sxy += tt[i] * aa[i]; } const double den = n * sxx - sx * sx; if (den > 0) slope = (n * sxy - sx * sy) / den; }
  c.md.extra["blocks"] = std::to_string(b); c.md.extra["amplitude_mean"] = json_num(amp_stats.mean()); c.md.extra["amplitude_std"] = json_num(amp_stats.stddev());
  c.md.extra["amplitude_drift_per_min"] = json_num(slope * 60); c.md.extra["calibration_seconds"] = json_num(cal_s);
  c.save_meta();
  std::printf("wrote %s{.processed.csv,.in.wav,.out.wav,.meta.json}\namplitude mean %.4e std %.4e drift %.3e/min  [data_origin=%s]\n", c.path("").c_str(), amp_stats.mean(), amp_stats.stddev(), slope * 60, c.md.data_origin.c_str());
  return 0;
}

// ---------------------------------------------------------------- noise
static int cmd_noise(Ctx& c) {
  const double secs = c.a.num("seconds", 10); if (!(secs > 0)) { std::cerr << "invalid duration\n"; return 2; }
  c.a.kv["output-off"] = "1"; c.md.conditions = "output disabled (silence driven)"; c.md.drive_amplitude = 0;
  constexpr std::size_t FN = 16384; const unsigned IC = c.bc.in_channels, N = c.bc.period_frames;
  auto spec = std::make_unique<Spectrum<FN>>(Window::BlackmanHarris);
  std::vector<std::vector<double>> hist(IC); std::vector<NoiseFloor> nf(IC); std::vector<std::vector<double>> acc(IC, std::vector<double>(Spectrum<FN>::bins(), 0.0)); std::vector<int> navg(IC, 0);
  WavWriter win; win.open(c.path(".in.wav"), IC, c.bc.rate);
  const std::size_t total = std::size_t(secs * c.bc.rate / N);
  for (std::size_t b = 0; b < total && !g_stop; ++b) {
    c.silence(); bool g; if (!c.exchange(g)) { c.finish_silent(); return 1; }
    win.write(c.ibuf.data(), N);
    if (b < 3) continue;   // settle
    for (unsigned k = 0; k < IC; ++k) {
      std::vector<double> blk(N); for (unsigned f = 0; f < N; ++f) blk[f] = double(c.ibuf[std::size_t(f) * IC + k]);
      nf[k].push_block(blk.data(), N); hist[k].insert(hist[k].end(), blk.begin(), blk.end());
      while (hist[k].size() >= FN) {
        spec->compute(hist[k].data(), FN); const auto& m = spec->magnitude(); for (std::size_t i = 0; i < m.size(); ++i) acc[k][i] += m[i] * m[i]; ++navg[k];
        hist[k].erase(hist[k].begin(), hist[k].begin() + std::ptrdiff_t(FN));
      }
    }
  }
  c.finish_silent(); win.close();
  CsvWriter csv; csv.open(c.path(".noise.csv"), c.md, {"channel", "dc", "ac_rms", "ac_rms_dbfs", "peak", "samples", "peak1_hz", "peak1_dbfs", "peak2_hz", "peak2_dbfs", "peak3_hz", "peak3_dbfs"});
  for (unsigned k = 0; k < IC; ++k) {
    std::vector<std::pair<double, double>> pk;   // (dBFS, Hz) local maxima of the averaged spectrum
    if (navg[k]) for (std::size_t i = 2; i + 1 < acc[k].size(); ++i) { const double v = acc[k][i]; if (v > acc[k][i - 1] && v >= acc[k][i + 1]) pk.push_back({db10(v / navg[k]), spec->bin_hz(i, c.bc.rate)}); }
    std::sort(pk.rbegin(), pk.rend());
    std::vector<double> row = {double(k), nf[k].dc(), nf[k].ac_rms(), nf[k].rms_dbfs(), nf[k].peak(), double(nf[k].samples())};
    for (int p = 0; p < 3; ++p) { row.push_back(p < int(pk.size()) ? pk[std::size_t(p)].second : std::nan("")); row.push_back(p < int(pk.size()) ? pk[std::size_t(p)].first : std::nan("")); }
    csv.row(row);
    std::printf("in%u: DC %+.3e  AC rms %.3e (%.1f dBFS)  peak %.3e  top spectral line %s\n", k + 1, nf[k].dc(), nf[k].ac_rms(), nf[k].rms_dbfs(), nf[k].peak(), pk.empty() ? "n/a" : (std::to_string(pk[0].second) + " Hz @ " + std::to_string(pk[0].first) + " dBFS").c_str());
  }
  csv.close(); c.save_meta(); std::printf("[data_origin=%s]\n", c.md.data_origin.c_str());
  return 0;
}

// ---------------------------------------------------------------- latency
static int cmd_latency(Ctx& c) {
  const int reps = int(c.a.num("repeats", 5)); if (reps < 1 || reps > 100) { std::cerr << "invalid --repeats\n"; return 2; }
  const unsigned N = c.bc.period_frames, IC = c.bc.in_channels, OC = c.bc.out_channels;
  SweepConfig sw; sw.rate = c.bc.rate; sw.start_hz = 200; sw.stop_hz = std::min(12000.0, 0.45 * c.bc.rate); sw.seconds = 0.25; sw.amplitude = c.amp; sw.mode = SweepMode::Log;
  std::vector<double> chirp; { Sweep s(sw); while (!s.done()) chirp.push_back(s.next()); }
  const std::size_t lead = std::size_t(0.05 * c.bc.rate), tail = std::size_t(0.3 * c.bc.rate), total = ((lead + chirp.size() + tail + N - 1) / N) * N;
  std::vector<double> est; std::vector<double> conf;
  for (int r = 0; r < reps && !g_stop; ++r) {
    std::vector<double> rec; rec.reserve(total);
    for (std::size_t pos = 0; pos < total; pos += N) {
      for (unsigned f = 0; f < N; ++f) { const std::size_t i = pos + f; const double v = (i >= lead && i - lead < chirp.size()) ? chirp[i - lead] : 0.0; for (unsigned o = 0; o < OC; ++o) c.obuf[std::size_t(f) * OC + o] = (o == c.out_ch) ? float(v) : 0.f; }
      bool g; if (!c.exchange(g)) { c.finish_silent(); return 1; }
      for (unsigned f = 0; f < N; ++f) rec.push_back(double(c.ibuf[std::size_t(f) * IC + c.in_ch]));
    }
    const std::size_t maxlag = std::min<std::size_t>(tail - 1, std::size_t(0.25 * c.bc.rate));
    const auto e = estimate_lag(chirp.data(), rec.data() + lead, chirp.size(), maxlag);
    if (e.valid) { est.push_back(e.lag_samples); conf.push_back(e.score); std::printf("run %d: lag %.2f samples (%.3f ms)  corr %.3f\n", r + 1, e.lag_samples, 1e3 * e.lag_samples / c.bc.rate, e.score); }
    else std::printf("run %d: no valid correlation peak (is an analog/optical loopback connected from out%u to in%u?)\n", r + 1, c.out_ch + 1, c.in_ch + 1);
  }
  c.finish_silent();
  RunningStats rs; for (double v : est) rs.push(v);
  CsvWriter csv; csv.open(c.path(".latency.csv"), c.md, {"run", "lag_samples", "lag_ms", "correlation"});
  for (std::size_t i = 0; i < est.size(); ++i) csv.row({double(i), est[i], 1e3 * est[i] / c.bc.rate, conf[i]});
  csv.close();
  c.md.extra["latency_runs_valid"] = std::to_string(est.size()); c.md.extra["latency_mean_samples"] = json_num(rs.mean()); c.md.extra["latency_std_samples"] = json_num(rs.stddev());
  c.save_meta();
  if (est.empty()) { std::printf("RESULT: no latency measured.\n"); return 3; }
  std::printf("RESULT: round-trip %.2f +- %.2f samples = %.3f ms  [data_origin=%s]\nUse --delay-samples %.1f for lock-in phase compensation.\n", rs.mean(), rs.stddev(), 1e3 * rs.mean() / c.bc.rate, c.md.data_origin.c_str(), rs.mean());
  return 0;
}

// ---------------------------------------------------------------- stepped measurement helper
// Drives `hz` for dwell seconds (output optionally disabled), returns per-input lock-in over the settled part.
struct StepResult { std::vector<Reading> r; double drive = 0; };
static bool measure_step(Ctx& c, double hz, double dwell, bool output_on, double delay, Weighting w, StepResult& out, ReferenceGenerator& gen, double fade) {
  const unsigned N = c.bc.period_frames, IC = c.bc.in_channels, OC = c.bc.out_channels;
  const std::size_t blocks = std::max<std::size_t>(3, std::size_t(dwell * c.bc.rate / N)) + std::size_t(std::ceil(fade * c.bc.rate / N)), settle = std::max<std::size_t>(std::size_t(std::ceil(fade * c.bc.rate / N)) + 1, blocks / 5);   // measured window starts after the fade-in
  std::vector<LockIn> det; for (unsigned k = 0; k < IC; ++k) { det.emplace_back(hz, c.bc.rate); det.back().set_delay_samples(delay); det.back().set_block(N * (blocks - settle), w); }
  gen.amplitude = output_on ? c.amp : 0.0;
  gen.reset(0.25);   // sin(2*pi*(phi+0.25)) = cos(2*pi*phi): drive phase == detector phase, so an ideal zero-latency unity loop reads phase 0
  for (std::size_t b = 0; b < blocks && !g_stop; ++b) {
    const double g = ramp(double(b) * N / c.bc.rate, fade);
    for (unsigned f = 0; f < N; ++f) { const float s = float(g * gen.next(Wave::Sine, hz, c.bc.rate)); for (unsigned o = 0; o < OC; ++o) c.obuf[std::size_t(f) * OC + o] = (o == c.out_ch) ? s : 0.f; }
    bool glitch; if (!c.exchange(glitch)) return false;
    // Push every block so the detector phase keeps advancing with the drive; discard the settling blocks' accumulation.
    for (unsigned k = 0; k < IC; ++k) for (unsigned f = 0; f < N; ++f) det[k].push(double(c.ibuf[std::size_t(f) * IC + k]));
    if (b < settle) for (auto& d : det) (void)d.finish();
  }
  out.r.clear(); for (auto& d : det) out.r.push_back(d.finish()); out.drive = gen.amplitude; return true;
}

static int cmd_sweep(Ctx& c) {
  const double f0 = c.a.num("start", 100), f1 = c.a.num("stop", 18000), dwell = c.a.num("dwell", 0.5); const int steps = int(c.a.num("steps", 20));
  std::string err; if (!c.check_freq(f0, err) || !c.check_freq(f1, err)) { std::cerr << err << "\n"; return 2; }
  if (steps < 1 || steps > 2000 || !(dwell >= 0.05)) { std::cerr << "invalid --steps/--dwell\n"; return 2; }
  const bool control = c.a.has("control"); const double delay = c.a.num("delay-samples", 0);
  const Weighting w = c.a.str("weighting", "hann") == "none" ? Weighting::None : Weighting::Hann;
  SteppedFrequencies sf; sf.start_hz = f0; sf.stop_hz = f1; sf.steps = steps; sf.spacing = c.a.str("spacing", "log") == "linear" ? SweepMode::Linear : SweepMode::Log;
  c.md.experiment = "sweep"; c.md.weighting = w == Weighting::Hann ? "hann" : "none"; c.md.latency_samples = delay;
  std::vector<std::string> cols = {"freq_hz", "drive_amplitude"};
  for (unsigned k = 0; k < c.bc.in_channels; ++k) for (const char* n : {"amp", "phase_rad", "gain_db", "ctrl_amp", "ctrl_amp_dbfs", "clipped"}) cols.push_back("in" + std::to_string(k + 1) + "_" + n);
  CsvWriter csv; csv.open(c.path(".sweep.csv"), c.md, cols);
  ReferenceGenerator gen;
  for (int i = 0; i < steps && !g_stop; ++i) {
    const double hz = sf.at(i); StepResult on, off;
    if (!measure_step(c, hz, dwell, true, delay, w, on, gen, 0.05)) { c.finish_silent(); return 1; }
    if (control && !measure_step(c, hz, dwell, false, delay, w, off, gen, 0.05)) { c.finish_silent(); return 1; }
    std::vector<double> row = {hz, on.drive};
    for (unsigned k = 0; k < c.bc.in_channels; ++k) {
      const double a = on.r[k].amplitude(), ca = control ? off.r[k].amplitude() : std::nan("");
      for (double v : {a, on.r[k].phase(), db20(a / std::max(c.amp, 1e-12)), ca, control ? db20(ca) : std::nan(""), double(on.r[k].clipped)}) row.push_back(v);
    }
    csv.row(row);
    std::printf("%9.1f Hz  in%u amp %.3e (%.1f dB re drive)%s\n", hz, c.in_ch + 1, on.r[c.in_ch].amplitude(), db20(on.r[c.in_ch].amplitude() / std::max(c.amp, 1e-12)), control ? ("  control(out off) " + std::to_string(db20(off.r[c.in_ch].amplitude())) + " dBFS").c_str() : "");
  }
  c.finish_silent(); csv.close(); c.save_meta(); std::printf("[data_origin=%s] Frequencies above the real analog bandwidth will show roll-off; that is a measurement, not an error.\n", c.md.data_origin.c_str());
  return 0;
}

static int cmd_thd(Ctx& c) {
  const double hz = c.a.num("carrier", 1000); std::string err; if (!c.check_freq(hz, err)) { std::cerr << err << "\n"; return 2; }
  constexpr std::size_t FN = 16384; auto spec = std::make_unique<Spectrum<FN>>(Window::BlackmanHarris);
  const unsigned N = c.bc.period_frames, IC = c.bc.in_channels, OC = c.bc.out_channels; std::vector<double> rec; ReferenceGenerator gen; gen.amplitude = c.amp;
  const std::size_t total = std::size_t((FN + 0.8 * c.bc.rate) / N) + 2;
  for (std::size_t b = 0; b < total && !g_stop; ++b) {
    const double g = ramp(double(b) * N / c.bc.rate);
    for (unsigned f = 0; f < N; ++f) { const float s = float(g * gen.next(Wave::Sine, hz, c.bc.rate)); for (unsigned o = 0; o < OC; ++o) c.obuf[std::size_t(f) * OC + o] = (o == c.out_ch) ? s : 0.f; }
    bool gl; if (!c.exchange(gl)) { c.finish_silent(); return 1; }
    for (unsigned f = 0; f < N; ++f) rec.push_back(double(c.ibuf[std::size_t(f) * IC + c.in_ch]));
  }
  c.finish_silent();
  if (rec.size() < FN + 100) { std::cerr << "interrupted\n"; return 1; }
  spec->compute(rec.data() + rec.size() - FN, FN);
  const auto p1 = spec->peak(c.bc.rate, hz * 0.9, hz * 1.1); if (!p1.valid) { std::puts("no fundamental found (no loopback path?)"); return 3; }
  // Noise floor of this spectrum: median magnitude (robust against the tone and its harmonics).
  std::vector<double> mags(spec->magnitude().begin(), spec->magnitude().end()); std::nth_element(mags.begin(), mags.begin() + std::ptrdiff_t(mags.size() / 2), mags.end());
  const double noise = mags[mags.size() / 2], detect_floor = 6 * noise;   // a harmonic must stand 6x (15.6 dB) above the median bin to count
  double hsum = 0, hbound = 0; std::printf("fundamental %.2f Hz  %.3e (%.1f dBFS)   spectrum median (noise) %.1f dBFS\n", p1.hz, p1.amplitude, db20(p1.amplitude), db20(noise));
  CsvWriter csv; csv.open(c.path(".thd.csv"), c.md, {"harmonic", "freq_hz", "amplitude", "dbc", "detected"}); csv.row({1, p1.hz, p1.amplitude, 0, 1});
  for (int h = 2; h <= 6; ++h) {
    const double fh = h * p1.hz; if (fh >= c.bc.rate / 2 * 0.98) break;
    const auto ph = spec->peak(c.bc.rate, fh * 0.99, fh * 1.01); const double a = ph.valid ? ph.amplitude : 0; const bool det = a > detect_floor;
    if (det) hsum += a * a;
    hbound += std::max(a, detect_floor) * std::max(a, detect_floor);   // upper bound: undetected harmonics counted at the detection floor
    csv.row({double(h), fh, a, db20(a / p1.amplitude), double(det)});
    if (det) std::printf("H%d %.1f Hz  %.1f dBc\n", h, fh, db20(a / p1.amplitude)); else std::printf("H%d %.1f Hz  not detected (below %.1f dBc noise limit)\n", h, fh, db20(detect_floor / p1.amplitude));
  }
  const double thd = std::sqrt(hsum) / p1.amplitude, bound = std::sqrt(hbound) / p1.amplitude;
  c.md.extra["thd_detected_ratio"] = json_num(thd); c.md.extra["thd_upper_bound_ratio"] = json_num(bound); csv.close(); c.save_meta();
  std::printf("THD of detected harmonics %.5f%% (%.1f dB); noise-limited upper bound %.4f%% (%.1f dB)  [data_origin=%s]\n", 100 * thd, db20(thd), 100 * bound, db20(bound), c.md.data_origin.c_str());
  return 0;
}

static int cmd_crosstalk(Ctx& c) {
  const double hz = c.a.num("carrier", 12000), dwell = c.a.num("dwell", 2.0); std::string err; if (!c.check_freq(hz, err)) { std::cerr << err << "\n"; return 2; }
  const Weighting w = c.a.str("weighting", "hann") == "none" ? Weighting::None : Weighting::Hann; ReferenceGenerator gen; StepResult on, off;
  if (!measure_step(c, hz, dwell, true, c.a.num("delay-samples", 0), w, on, gen, 0.5) || !measure_step(c, hz, dwell, false, 0, w, off, gen, 0.5)) { c.finish_silent(); return 1; }
  c.finish_silent();
  CsvWriter csv; csv.open(c.path(".crosstalk.csv"), c.md, {"input", "amp_output_on", "amp_output_off", "dbfs_on", "relative_to_selected_db"});
  const double ref = on.r[c.in_ch].amplitude();
  for (unsigned k = 0; k < c.bc.in_channels; ++k) { const double a = on.r[k].amplitude(); csv.row({double(k + 1), a, off.r[k].amplitude(), db20(a), db20(a / std::max(ref, 1e-300))}); std::printf("in%u: on %.3e (%.1f dBFS)  off %.3e  %.1f dB vs in%u%s\n", k + 1, a, db20(a), off.r[k].amplitude(), db20(a / std::max(ref, 1e-300)), c.in_ch + 1, k == c.in_ch ? " <- selected" : ""); }
  csv.close(); c.save_meta(); std::printf("[data_origin=%s] drive: out%u only\n", c.md.data_origin.c_str(), c.out_ch + 1);
  return 0;
}

int main(int argc, char** argv) {
  Ctx c; std::string err;
  if (!parse(argc, argv, c.a, err)) { std::cerr << err << "\n"; usage(); return 2; }
  if (c.a.cmd == "help" || c.a.cmd == "--help" || c.a.cmd == "-h") { usage(); return 0; }
  static const char* cmds[] = {"record", "noise", "latency", "sweep", "thd", "crosstalk"};
  if (std::find_if(std::begin(cmds), std::end(cmds), [&](const char* s) { return c.a.cmd == s; }) == std::end(cmds)) { std::cerr << "unknown command: " << c.a.cmd << "\n"; usage(); return 2; }
  for (auto& kv : c.a.kv) if (kv.first != "scenario" && kv.first != "device" && kv.first != "backend" && kv.first != "out-dir" && kv.first != "name" && kv.first != "condition" && kv.first != "note" && kv.first != "model" && kv.first != "pcb-revision" && kv.first != "firmware" && kv.first != "gain-note" && kv.first != "channel-map" && kv.first != "weighting" && kv.first != "spacing" && std::isnan(c.a.num(kv.first, 0))) { std::cerr << "invalid numeric value for --" << kv.first << "\n"; return 2; }
  if (!c.setup(err)) { std::cerr << "error: " << err << "\n"; return 2; }
  int rc = 2;
  if (c.a.cmd == "record") rc = cmd_record(c); else if (c.a.cmd == "noise") rc = cmd_noise(c); else if (c.a.cmd == "latency") rc = cmd_latency(c);
  else if (c.a.cmd == "sweep") rc = cmd_sweep(c); else if (c.a.cmd == "thd") rc = cmd_thd(c); else if (c.a.cmd == "crosstalk") rc = cmd_crosstalk(c);
  return rc;
}
