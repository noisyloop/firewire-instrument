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
