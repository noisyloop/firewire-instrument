# firewire-instrument
reverse engineering an m-audio interface into an instrument and more

## Goal
Repurpose a legacy M-Audio FireWire 410 or 1814 into a standalone programmable instrument, ideally bypassing FireWire while retaining the original audio circuitry. Exact hardware and feasibility remain unverified.

## Project resources
- [Hardware research](research.md)
- [Roadmap](docs/ROADMAP.md)
- [Build instructions](docs/BUILD.md)
- [Oscillator engine](engine/oscillator.hpp)

## First sound
Requires CMake 3.16+ and a C++17 compiler.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
cd build
./first_sound
```

The prototype generates a four-second modulated drone in `first_sound.wav` without needing an interface. Live audio, MIDI and embedded firmware are planned, not implemented. Hardware research is preliminary and is not a wiring guide.


## Granular prototype
The offline granular engine is now implemented (live audio and MIDI remain planned). Build as above, then run `./grain_demo` from the build directory to render an eight-second stereo WAV using synthetic captured input. See [hardware bring-up](docs/HARDWARE_BRINGUP.md) for the proposed converter bypass investigation. The simulated backend models analog channel counts only.

## Physical signal platform (primary direction)
Zero additional electronic components is the design goal. Prioritize active electric-field sensing, movement detection, optical experiments and original firmware research over generic synthesis. See [field sensing experiment](docs/FIELD_SENSING.md). Run `./field_demo > field.csv` from the build directory for synthetic lock-in and motion data; no physical sensing is implemented yet.


## Status (v0.2)
**Software complete for a first physical test; no physical hardware has been tested.** All sensing numbers in the docs are from simulation.

- DSP engine (`engine/`): reference/sweep/chirp generators, FFT + windows, filters, correlation/latency, stats/clipping, lock-in (Hann weighting, delay + ppm compensation, multichannel, phase unwrap).
- Sensing (`sensing/`): calibration, adaptive baseline, motion, presence (hysteresis/debounce/confidence), gestures, repetition frequency.
- Backends: Linux ALSA full-duplex (`platform/linux`), deterministic simulated backend (always labelled simulated).
- Tools: `fwi_record record|noise|latency|sweep|thd|crosstalk` (CSV/WAV/JSON with metadata), `fwi_discover` (read-only).

```sh
./build/fwi_record record --scenario approach_retreat --seconds 16 --out-dir out      # simulated
./build/fwi_discover                                                                  # read-only
./build/fwi_record latency --backend alsa --device hw:CARD --attest-safe              # real hardware, after docs/SAFETY.md
```
Docs: [safety](docs/SAFETY.md) - [architecture](docs/ARCHITECTURE.md) - [experiment log](docs/EXPERIMENT_LOG.md) - [firmware research](docs/FIRMWARE_RESEARCH.md) - [field sensing](docs/FIELD_SENSING.md) - [research](research.md).
Not yet implemented: optical/EM experiments, instrument-mode mapping of sensor data, oscilloscope/spectrogram GUI, firmware tooling.
