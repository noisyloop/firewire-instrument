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

The prototype generates a four-second modulated drone in `first_sound.wav` without needing an interface. Live audio, granular synthesis, MIDI and embedded firmware are planned, not implemented. Hardware research is preliminary and is not a wiring guide.
