// Linux ALSA full-duplex backend (blocking, interleaved).
//
// Uses only the public ALSA PCM API (snd_pcm_*). It performs ordinary audio
// streaming; it does NOT touch IEEE 1394 registers, AV/C, or raw firewire
// character devices. For FireWire interfaces the snd-bebob driver (if it
// supports the unit) exposes the unit as a normal ALSA card, e.g. "hw:FW410"
// (device naming is an assumption until observed on a real unit).
//
// Compile only with FWI_HAVE_ALSA defined and link libasound.
#pragma once
#ifdef FWI_HAVE_ALSA
#include "../audio_backend.hpp"
#include <alsa/asoundlib.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fwi {

class AlsaBackend final : public AudioBackend {
  snd_pcm_t *pb_ = nullptr, *cap_ = nullptr;
  BackendConfig cfg_;
  snd_pcm_format_t fmt_ = SND_PCM_FORMAT_UNKNOWN;
  std::vector<std::int32_t> o32_, i32_;
  std::vector<std::int16_t> o16_, i16_;
  std::vector<float> ofl_, ifl_;
  unsigned long xruns_ = 0;
  bool linked_ = false;
  std::string fmt_name_;

  static const char* fmt_str(snd_pcm_format_t f) {
    switch (f) { case SND_PCM_FORMAT_FLOAT_LE: return "FLOAT_LE"; case SND_PCM_FORMAT_S32_LE: return "S32_LE"; case SND_PCM_FORMAT_S16_LE: return "S16_LE"; default: return "?"; }
  }
  bool setup(snd_pcm_t* h, unsigned ch, snd_pcm_format_t f, std::string& err, snd_pcm_uframes_t& period, snd_pcm_uframes_t& buffer) {
    snd_pcm_hw_params_t* hw; snd_pcm_hw_params_alloca(&hw);
    int e;
    if ((e = snd_pcm_hw_params_any(h, hw)) < 0) { err = std::string("hw_params_any: ") + snd_strerror(e); return false; }
    if ((e = snd_pcm_hw_params_set_access(h, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) { err = std::string("access: ") + snd_strerror(e); return false; }
    if ((e = snd_pcm_hw_params_set_format(h, hw, f)) < 0) { err = std::string("format: ") + snd_strerror(e); return false; }
    if ((e = snd_pcm_hw_params_set_channels(h, hw, ch)) < 0) { err = std::string("channels ") + std::to_string(ch) + ": " + snd_strerror(e); return false; }
    unsigned r = unsigned(std::lround(cfg_.rate));
    if ((e = snd_pcm_hw_params_set_rate(h, hw, r, 0)) < 0) { err = std::string("rate (exact) ") + std::to_string(r) + ": " + snd_strerror(e); return false; }  // exact: never silently resample
    period = cfg_.period_frames; buffer = snd_pcm_uframes_t(cfg_.period_frames) * cfg_.periods;
    if ((e = snd_pcm_hw_params_set_period_size_near(h, hw, &period, nullptr)) < 0) { err = std::string("period: ") + snd_strerror(e); return false; }
    if ((e = snd_pcm_hw_params_set_buffer_size_near(h, hw, &buffer)) < 0) { err = std::string("buffer: ") + snd_strerror(e); return false; }
    if ((e = snd_pcm_hw_params(h, hw)) < 0) { err = std::string("hw_params: ") + snd_strerror(e); return false; }
    snd_pcm_sw_params_t* sw; snd_pcm_sw_params_alloca(&sw);
    snd_pcm_sw_params_current(h, sw);
    snd_pcm_sw_params_set_start_threshold(h, sw, 0x7fffffff);   // we start explicitly, both streams together
    if ((e = snd_pcm_sw_params(h, sw)) < 0) { err = std::string("sw_params: ") + snd_strerror(e); return false; }
    return true;
  }
  bool restart(std::string* err = nullptr) {
    snd_pcm_drop(pb_); snd_pcm_drop(cap_);
    if (snd_pcm_prepare(pb_) < 0 || snd_pcm_prepare(cap_) < 0) { if (err) *err = "prepare failed after xrun"; return false; }
    prefill();
    if (!linked_) snd_pcm_start(cap_);
    snd_pcm_start(pb_);
    return true;
  }
  void prefill() {
    // Silence only: never emit signal before the operator-visible ramp.
    const std::size_t n = std::size_t(cfg_.period_frames) * cfg_.out_channels;
    std::fill(o32_.begin(), o32_.end(), 0); std::fill(o16_.begin(), o16_.end(), 0); std::fill(ofl_.begin(), ofl_.end(), 0.f);
    for (unsigned p = 0; p + 1 < cfg_.periods; ++p) { write_raw(n / cfg_.out_channels); }
  }
  bool write_raw(std::size_t frames) {
    const void* b = fmt_ == SND_PCM_FORMAT_FLOAT_LE ? static_cast<const void*>(ofl_.data()) : fmt_ == SND_PCM_FORMAT_S32_LE ? static_cast<const void*>(o32_.data()) : static_cast<const void*>(o16_.data());
    std::size_t done = 0;
    while (done < frames) {
      const std::size_t bytes = fmt_ == SND_PCM_FORMAT_S16_LE ? 2 : 4;
      const snd_pcm_sframes_t w = snd_pcm_writei(pb_, static_cast<const char*>(b) + done * cfg_.out_channels * bytes, frames - done);
      if (w == -EPIPE || w == -ESTRPIPE) { ++xruns_; if (snd_pcm_recover(pb_, int(w), 1) < 0) return false; continue; }
      if (w < 0) return false;
      done += std::size_t(w);
    }
    return true;
  }
public:
  ~AlsaBackend() override { close(); }
  bool open(const BackendConfig& cfg, std::string& error) override {
    close(); cfg_ = cfg;
    if (cfg.in_channels == 0 || cfg.out_channels == 0 || cfg.period_frames == 0 || cfg.periods < 2) { error = "invalid backend configuration"; return false; }
    int e;
    if ((e = snd_pcm_open(&pb_, cfg.device.c_str(), SND_PCM_STREAM_PLAYBACK, 0)) < 0) { error = "open playback '" + cfg.device + "': " + snd_strerror(e); pb_ = nullptr; return false; }
    if ((e = snd_pcm_open(&cap_, cfg.device.c_str(), SND_PCM_STREAM_CAPTURE, 0)) < 0) { error = "open capture '" + cfg.device + "': " + snd_strerror(e); close(); return false; }
    std::string last;
    for (snd_pcm_format_t f : {SND_PCM_FORMAT_FLOAT_LE, SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_S16_LE}) {
      snd_pcm_uframes_t p1, b1, p2, b2; std::string e1, e2;
      if (setup(pb_, cfg.out_channels, f, e1, p1, b1) && setup(cap_, cfg.in_channels, f, e2, p2, b2)) { fmt_ = f; break; }
      last = e1.empty() ? e2 : e1;
      snd_pcm_close(pb_); snd_pcm_close(cap_); pb_ = cap_ = nullptr;   // hw_params can only be set once: reopen for next attempt
      if (snd_pcm_open(&pb_, cfg.device.c_str(), SND_PCM_STREAM_PLAYBACK, 0) < 0 || snd_pcm_open(&cap_, cfg.device.c_str(), SND_PCM_STREAM_CAPTURE, 0) < 0) { error = "reopen failed"; close(); return false; }
    }
    if (fmt_ == SND_PCM_FORMAT_UNKNOWN) { error = "no usable sample format/rate/channel combination: " + last; close(); return false; }
    fmt_name_ = fmt_str(fmt_);
    const std::size_t on = std::size_t(cfg.period_frames) * cfg.out_channels, in = std::size_t(cfg.period_frames) * cfg.in_channels;
    o32_.assign(fmt_ == SND_PCM_FORMAT_S32_LE ? on : 0, 0); i32_.assign(fmt_ == SND_PCM_FORMAT_S32_LE ? in : 0, 0);
    o16_.assign(fmt_ == SND_PCM_FORMAT_S16_LE ? on : 0, 0); i16_.assign(fmt_ == SND_PCM_FORMAT_S16_LE ? in : 0, 0);
    ofl_.assign(fmt_ == SND_PCM_FORMAT_FLOAT_LE ? on : 0, 0.f); ifl_.assign(fmt_ == SND_PCM_FORMAT_FLOAT_LE ? in : 0, 0.f);
    linked_ = snd_pcm_link(cap_, pb_) == 0;   // not all plugins support linking; start individually if not
    if (!restart(&error)) { close(); return false; }
    return true;
  }
  bool duplex(const float* out, float* in, std::size_t frames) override {
    if (!pb_ || !cap_ || frames != cfg_.period_frames || !in) return false;   // exactly one period per call
    const std::size_t on = frames * cfg_.out_channels, inn = frames * cfg_.in_channels;
    for (std::size_t i = 0; i < on; ++i) {
      const float v = out ? std::clamp(out[i], -1.f, 1.f) : 0.f;
      if (fmt_ == SND_PCM_FORMAT_FLOAT_LE) ofl_[i] = v;
      else if (fmt_ == SND_PCM_FORMAT_S32_LE) o32_[i] = std::int32_t(std::lround(double(v) * 2147483647.0));
      else o16_[i] = std::int16_t(std::lround(double(v) * 32767.0));
    }
    if (!write_raw(frames)) { if (!restart()) return false; ++xruns_; std::fill(in, in + inn, 0.f); return true; }
    void* rb = fmt_ == SND_PCM_FORMAT_FLOAT_LE ? static_cast<void*>(ifl_.data()) : fmt_ == SND_PCM_FORMAT_S32_LE ? static_cast<void*>(i32_.data()) : static_cast<void*>(i16_.data());
    const std::size_t bytes = fmt_ == SND_PCM_FORMAT_S16_LE ? 2 : 4;
    std::size_t got = 0;
    while (got < frames) {
      const snd_pcm_sframes_t r = snd_pcm_readi(cap_, static_cast<char*>(rb) + got * cfg_.in_channels * bytes, frames - got);
      if (r == -EPIPE || r == -ESTRPIPE) { ++xruns_; if (!restart()) return false; std::fill(in, in + inn, 0.f); return true; }
      if (r < 0) return false;
      got += std::size_t(r);
    }
    for (std::size_t i = 0; i < inn; ++i)
      in[i] = fmt_ == SND_PCM_FORMAT_FLOAT_LE ? ifl_[i] : fmt_ == SND_PCM_FORMAT_S32_LE ? float(double(i32_[i]) / 2147483648.0) : float(i16_[i] / 32768.0);
    return true;
  }
  void close() override {
    if (pb_) { snd_pcm_drop(pb_); snd_pcm_close(pb_); pb_ = nullptr; }
    if (cap_) { snd_pcm_drop(cap_); snd_pcm_close(cap_); cap_ = nullptr; }
  }
  BackendInfo info() const override {
    BackendInfo i; i.name = "alsa"; i.device = cfg_.device; i.simulated = false; i.rate = cfg_.rate;
    i.in_channels = cfg_.in_channels; i.out_channels = cfg_.out_channels; i.period_frames = cfg_.period_frames; i.sample_format = fmt_name_;
    i.note = "native ALSA PCM; sample values are whatever the driver delivers (24-bit converters usually arrive in S32_LE MSB-justified - unverified on this hardware)";
    return i;
  }
  unsigned long xruns() const override { return xruns_; }
};

}  // namespace fwi
#endif  // FWI_HAVE_ALSA
