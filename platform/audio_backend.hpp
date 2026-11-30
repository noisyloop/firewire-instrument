// Full-duplex audio backend interface. Interleaved float32 in [-1,1].
//
// Contract
//  * open() may allocate; duplex() must not allocate (real-time safe on
//    well-behaved implementations) and blocks until a whole period is
//    transferred.
//  * Every backend reports `simulated`. Anything recorded from a simulated
//    backend MUST be labelled as such in exported metadata.
#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace fwi {

struct BackendConfig {
  std::string device = "default";  // e.g. "hw:FW410", "hw:2,0"; backend specific
  double rate = 48000;
  unsigned in_channels = 2, out_channels = 2;
  unsigned period_frames = 480;    // matches the 10 ms measurement block at 48 kHz
  unsigned periods = 4;            // buffer = periods * period_frames
};

struct BackendInfo {
  std::string name;
  std::string device;
  bool simulated = true;
  double rate = 0;
  unsigned in_channels = 0, out_channels = 0, period_frames = 0;
  std::string sample_format;       // native format negotiated with the driver, if any
  std::string note;
};

class AudioBackend {
public:
  virtual ~AudioBackend() = default;
  virtual bool open(const BackendConfig& cfg, std::string& error) = 0;
  // Writes `frames` frames from `out` and reads `frames` frames into `in`.
  // Returns false on unrecoverable failure; xruns are counted, not fatal.
  virtual bool duplex(const float* out, float* in, std::size_t frames) = 0;
  virtual void close() = 0;
  virtual BackendInfo info() const = 0;
  virtual unsigned long xruns() const { return 0; }
};

}  // namespace fwi
