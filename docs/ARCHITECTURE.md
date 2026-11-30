# Architecture and decisions

```
engine/      header-only DSP, no heap/platform deps: common, signal_generator, fft, filters, correlation, stats, lockin
             (+ original oscillator, granular, instrument)
sensing/     calibration -> baseline -> motion / presence -> gesture -> pipeline (multi-channel wrapper)
platform/    audio_backend.hpp (interface), synthetic.hpp (SIMULATED data + simulated backend),
             export.hpp (CSV/JSON/WAV + provenance), linux/alsa_backend.hpp, simulated.hpp (original channel-count stub)
hardware/    firewire/known_devices.hpp (IDs from kernel source). bridgeco/, converters/, optical/ intentionally absent until real content exists.
tools/       fwi_record (experiments), fwi_discover (read-only discovery), original demos
tests/       check.hpp harness; dsp / lockin / sensing / scenario / export suites
```

## Decisions
- **D1 Header-only, C++17, doubles.** Portable, embeddable; float conversion is a later, measured decision. `Spectrum`/`FFT` are fixed-size templates; the sensing path allocates nothing (tested by a counting `operator new`). `estimate_lag` uses a vector and is offline-only. `SensingPipeline` is ~18 KB (dominated by the 256-point repetition FFT and calibrator storage).
- **D2 Sigma units.** All sensing outputs are in noise-sigma of the lock-in reading, not metres or volts. Prevents unfounded distance/velocity claims.
- **D3 Hann weighting is the sensing default.** Measured (simulated): an unweighted 10 ms window leaks mains hum (rect noise floor 1.36e-6 -> 5.86e-6 with strong 50 Hz hum, Hann unchanged), and trimming for clock drift makes cycles-per-block non-integer (rect image bias ~8e-5 rad; Hann 6e-14). Cost: sqrt(1.5) = 1.22x white-noise sigma.
- **D4 Robust calibration (median/MAD + inlier mean + settle blocks).** A single start-up transient block inflated sigma 3.9x and desensitised detection; found by testing, now a regression test.
- **D5 Movement = fast channel OR windowed slope.** Per-block change cannot see slow ramps (~0.2 sigma/block); a 32-block LS slope has ~2 sigma/s noise. Slope is used only with a full window (n=8 gave ~15 sigma/s noise and false motion).
- **D6 Direction is `Unknown` until the approach sign is taught** (`begin/end_teach_approach`). Sign depends on unknown geometry.
- **D7 Provenance is part of the data.** Simulated backend, CSV header, JSON sidecar all carry `data_origin`. ALSA data is `measured` only for a direct `hw:` PCM of a non-virtual card, else `unverified_device` (found when ALSA `null` was first labelled "measured").
- **D8 No raw 1394 access yet.** Discovery reads sysfs/procfs only.
