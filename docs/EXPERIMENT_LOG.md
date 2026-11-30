# Experiment log

Rule: nothing here is a physical result unless marked MEASURED. As of this entry **no physical hardware has been available and no physical experiment has been run.**

## 2026-11-30 — software validation (SIMULATED)
All figures below come from the deterministic synthetic loop (`platform/synthetic.hpp`); invented parameters: loop gain 5e-3, drive 0.1, white noise 2e-5 rms, 50 Hz hum 5e-4, 96-sample latency. They validate algorithms only.

| Experiment | Result |
|---|---|
| False positives, 20 seeds x 300 s each: quiet / 0.5 %/min drift / 3 kHz interference bursts | 0 presence blocks, 0 motion blocks of ~596k per scenario |
| Detection floor, approach-hold-retreat, 10 seeds per depth | 10/10 at >= 9 sigma, 9/10 at 6 sigma, 0/10 at 4.5 sigma and below (on-threshold 6 sigma) |
| Slow environmental coupling variation 4 % @ 0.05 Hz | **Not rejected**: reported as presence (documented limitation; 0.5 % is ignored) |
| Near-carrier interference | Not tested; expected to look like motion (known gap) |
| Latency via chirp xcorr, 0..1000 samples | exact to < 0.15 sample |
| Clock drift 50 ppm / 100 s | untrimmed phase walks 37.7 rad; trim removes it; ppm recovered from phase slope within 0.2 ppm |
| fwi_record sweep with output-off control | control column exposes hum at 100 Hz (-72 dBFS) that would otherwise look like response |

### Unsuccessful / corrected during development
- First sigma estimate 3.9x too high (start-up transient) — fixed (D4).
- Rect-window trim test failed by 8e-5 rad (image term) — explained, Hann used (D3).
- Per-step 0.5 s fade made sweep gain read -55 dB instead of -46 dB — fixed, fade excluded from window.
- THD printed -52 dBc "harmonics" that were noise-floor bins — now reports "not detected" + noise-limited bound.
- ALSA `null` device labelled "measured" — fixed (D7).

## Pending physical experiments (in order)
1. `fwi_discover` on the unit; record IDs. 2. `noise` with output off. 3. `latency` with a loopback cable. 4. `sweep --control`, `thd`, `crosstalk`. 5. `record` at 12 kHz with output vs output-off, stationary then hand motion near an insulated cable pair. Success criterion: hand effect > 6 sigma above output-off control over repeated trials. Failure is a valid, documented outcome.
