# Field sensing and motion experiment

Goal: reuse the stock converters and controller without adding electronic components. Existing cables may be used as passive conductors if safe and available. No claim that stock hardware can sense a hand yet.

## Principle
Drive a low-level coherent tone from a line output; measure a separate line input. Capacitive coupling may vary with nearby conductive objects. Lock-in detection estimates in-phase and quadrature response; amplitude and phase changes are candidate features. Grounded shielding, low input impedance and parasitic coupling may make the effect undetectable. Never drive the chassis, use phantom power, expose internal energized circuitry or connect an antenna to an unknown clock pin. Disconnect speakers/headphones during ultrasonic experiments.

## Frequency inventory
At 48 kHz sample rate, Nyquist is 24 kHz; at 96 kHz it is 48 kHz. Actual analog bandwidth is smaller and must be measured. A 192 kHz DAC mode does not imply matching ADC bandwidth. Example internal clocks at 48 kHz: 3.072 MHz bit clock for 64 bits/frame and 12.288 MHz master clock at 256fs. These are hypothetical, not measured emissions. FireWire 400 is a data rate, not a carrier. No intentional RF transmission is assumed.

## Staged experiment
1. Run synthetic field_demo and field_test; no hardware required.
2. Establish native full-duplex audio at 48 kHz with phantom power off, monitoring muted, low line-level output and ordinary line input. Use an existing suitable line cable for loopback calibration, never a mic input with phantom power.
3. Measure baseline noise with output off/on, then test safe noncontact coupling between existing insulated signal cables without electrical connection between them. Shielded cables may prevent useful coupling. Do not modify cables or drive exposed metal. If no suitable geometry exists, stop and record that limitation.
4. Start at 12 kHz, then sweep coherent frequencies within verified bandwidth. Keep amplitude low. Record no-motion baseline, repeated hand approaches/retreats and unrelated disturbances. Compare with output-off controls. Use repeated trials and quantify signal/noise and false positives.
5. Estimate motion from changes in coupling over time. Sign of derivative is not physical direction unless calibrated; no absolute distance, speed in m/s or 3D tracking without a validated model. Multiple independent channels could help but crosstalk must be characterized.
6. Investigate original BridgeCo firmware and clock controls separately, read-only first. No firmware writes or internal signal injection without recovery and electrical verification.

## Status (2026-11-30)
Implemented and tested on **simulated** data only: configurable lock-in (Hann weighting, delay and ppm compensation, multichannel), calibration, adaptive baseline, motion/presence/gesture/repetition, latency estimation, recorder CLI. No physical result exists. Run: `fwi_record record --scenario approach_retreat` (simulated) or, on hardware after reading docs/SAFETY.md, `--backend alsa --device hw:... --attest-safe`.

What is demonstrated (simulated): detection floor ~6 sigma; 0 false positives in ~15 h of simulated quiet/drift/off-carrier interference. What is NOT: any real coupling, absolute distance, speed, spatial direction, or 2D/3D tracking. Approach/Retreat require taught sign. Slow environmental coupling swings of a few percent are indistinguishable from presence. Multichannel "weights" are relative response only; their spatial meaning is hypothetical.

## Software (original notes, partly superseded)
LockIn uses coherent I/Q accumulation over a block; choose integer carrier cycles per block for rejection of the image term. Motion estimates amplitude change per second. Demo uses synthetic amplitude modulation and interference, not actual hand measurements. Phase calibration, latency alignment, noise thresholds, filtering, frequency sweeps and live duplex backend are future work.

Other research directions: optical S/PDIF/ADAT communication, physical feedback, low-frequency spectrum analysis and clock experiments. An audio interface is not a general-purpose SDR without a suitable RF front end.
