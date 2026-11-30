# First sound

Requires CMake 3.16+ and a C++17 compiler. From repository root:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
cd build
./first_sound
```

On multi-config Windows builds use the appropriate configuration directory for the executable and pass -C Debug to ctest. The program renders four seconds of a quiet, modulated drone into first_sound.wav. Play it with any WAV player. This prototype does not open audio devices, implement granular synthesis, or access FireWire hardware. Start monitoring at low volume.
