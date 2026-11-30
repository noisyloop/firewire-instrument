// Experiment export: raw samples (WAV), processed measurements (CSV) and a
// metadata sidecar (JSON). Every artefact records whether the data is
// SIMULATED or MEASURED so the two can never be confused later.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef FWI_VERSION
#define FWI_VERSION "0.2.0"
#endif

namespace fwi {

struct ExperimentMetadata {
  std::string software_version = FWI_VERSION;
  std::string created_utc;                 // ISO-8601, filled by the caller
  std::string experiment = "unnamed";
  std::string data_origin = "simulated";   // "simulated" | "measured"
  std::string backend, device;
  std::string device_model = "unknown";    // e.g. "M-Audio FireWire 410" (user supplied; never guessed)
  std::string pcb_revision = "unknown";
  std::string firmware_version = "unknown";
  std::string sample_format;
  double sample_rate = 0;
  unsigned in_channels = 0, out_channels = 0;
  std::string channel_map;                 // free text, e.g. "out1 -> in1 via 20 cm insulated cable"
  std::string gain_settings;               // free text: the driver cannot read analogue pot positions
  std::string phantom_power = "unknown";   // "off" must be attested by the operator
  std::string conditions;                  // e.g. "output off", "hand wave 1 Hz at ~20 cm"
  double carrier_hz = 0, drive_amplitude = 0;
  unsigned block_frames = 0;
  std::string weighting = "none";
  double latency_samples = 0, trim_ppm = 0;
  unsigned long xruns = 0;
  std::map<std::string, std::string> extra;
  std::string notes;
};

inline std::string json_escape(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
      default: if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += char(c);
    }
  }
  return o;
}
inline std::string json_num(double v) { if (!std::isfinite(v)) return "null"; char b[40]; std::snprintf(b, sizeof b, "%.12g", v); return b; }

inline std::string metadata_json(const ExperimentMetadata& m) {
  std::ostringstream o;
  auto S = [&](const char* k, const std::string& v, bool last = false) { o << "  \"" << k << "\": \"" << json_escape(v) << "\"" << (last ? "\n" : ",\n"); };
  auto N = [&](const char* k, double v) { o << "  \"" << k << "\": " << json_num(v) << ",\n"; };
  o << "{\n";
  S("software_version", m.software_version); S("created_utc", m.created_utc); S("experiment", m.experiment);
  S("data_origin", m.data_origin); S("backend", m.backend); S("device", m.device);
  S("device_model", m.device_model); S("pcb_revision", m.pcb_revision); S("firmware_version", m.firmware_version);
  S("sample_format", m.sample_format); N("sample_rate_hz", m.sample_rate); N("in_channels", m.in_channels); N("out_channels", m.out_channels);
  S("channel_map", m.channel_map); S("gain_settings", m.gain_settings); S("phantom_power", m.phantom_power); S("conditions", m.conditions);
  N("carrier_hz", m.carrier_hz); N("drive_amplitude", m.drive_amplitude); N("block_frames", m.block_frames);
  S("weighting", m.weighting); N("latency_samples", m.latency_samples); N("trim_ppm", m.trim_ppm); N("xruns", double(m.xruns));
  o << "  \"extra\": {";
  bool first = true;
  for (auto& kv : m.extra) { o << (first ? "\n" : ",\n") << "    \"" << json_escape(kv.first) << "\": \"" << json_escape(kv.second) << "\""; first = false; }
  o << (first ? "},\n" : "\n  },\n");
  S("notes", m.notes, true);
  o << "}\n";
  return o.str();
}

inline bool write_text(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;
  f << text; f.close();
  return bool(f);
}

// CSV with '#'-prefixed metadata comment header (pandas: read_csv(..., comment='#')).
class CsvWriter {
  std::ofstream f_; std::size_t cols_ = 0; bool ok_ = false;
public:
  bool open(const std::string& path, const ExperimentMetadata& m, const std::vector<std::string>& columns) {
    f_.open(path, std::ios::binary); if (!f_) return false;
    f_ << "# firewire-instrument " << m.software_version << "\n# data_origin: " << m.data_origin << (m.data_origin == "simulated" ? "  (SIMULATED - NOT A PHYSICAL MEASUREMENT)" : "") << "\n";
    f_ << "# experiment: " << m.experiment << "\n# device_model: " << m.device_model << "\n# sample_rate_hz: " << m.sample_rate << "\n# carrier_hz: " << m.carrier_hz << "\n# conditions: " << m.conditions << "\n";
    for (auto& kv : m.extra) f_ << "# " << kv.first << ": " << kv.second << "\n";
    cols_ = columns.size();
    for (std::size_t i = 0; i < columns.size(); ++i) f_ << (i ? "," : "") << columns[i];
    f_ << "\n"; ok_ = bool(f_); return ok_;
  }
  void row(const std::vector<double>& v) {
    for (std::size_t i = 0; i < v.size(); ++i) { if (i) f_ << ','; if (std::isfinite(v[i])) { char b[40]; std::snprintf(b, sizeof b, "%.10g", v[i]); f_ << b; } else f_ << "nan"; }
    f_ << '\n';
  }
  void row_mixed(const std::string& text_prefix, const std::vector<double>& v) { f_ << text_prefix; for (double x : v) { f_ << ','; if (std::isfinite(x)) { char b[40]; std::snprintf(b, sizeof b, "%.10g", x); f_ << b; } else f_ << "nan"; } f_ << '\n'; }
  bool close() { f_.close(); return ok_ && bool(f_); }
  std::size_t columns() const { return cols_; }
};

// Streaming WAV writer: 32-bit IEEE float, any channel count. Header patched on close.
class WavWriter {
  std::ofstream f_; std::uint32_t channels_ = 0, rate_ = 0; std::uint64_t frames_ = 0;
  static void le(std::ostream& o, std::uint32_t v, int n) { for (int i = 0; i < n; ++i) o.put(char((v >> (8 * i)) & 255)); }
  void header() {
    f_.seekp(0); const std::uint32_t data = std::uint32_t(frames_ * channels_ * 4);
    f_.write("RIFF", 4); le(f_, 36 + data, 4); f_.write("WAVEfmt ", 8); le(f_, 16, 4); le(f_, 3, 2); le(f_, channels_, 2); le(f_, rate_, 4);
    le(f_, rate_ * channels_ * 4, 4); le(f_, channels_ * 4, 2); le(f_, 32, 2); f_.write("data", 4); le(f_, data, 4);
  }
public:
  bool open(const std::string& path, unsigned channels, double rate) {
    if (!channels || !(rate >= 1000)) return false;
    channels_ = channels; rate_ = std::uint32_t(std::lround(rate)); frames_ = 0;
    f_.open(path, std::ios::binary | std::ios::trunc); if (!f_) return false;
    header(); return bool(f_);
  }
  void write(const float* interleaved, std::size_t frames) {
    for (std::size_t i = 0; i < frames * channels_; ++i) { float v = interleaved[i]; std::uint32_t u; static_assert(sizeof u == sizeof v); std::memcpy(&u, &v, 4); le(f_, u, 4); }
    frames_ += frames;
  }
  std::uint64_t frames() const { return frames_; }
  bool close() { if (!f_.is_open()) return false; header(); f_.close(); return bool(f_); }
};

}  // namespace fwi
