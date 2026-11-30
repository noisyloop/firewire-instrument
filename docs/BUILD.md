# Build and test

Requires CMake 3.16+ and a C++17 compiler (GCC and Clang tested). Optional: `libasound2-dev` for the Linux ALSA backend.

```sh
cmake -S . -B build            # warnings are errors; -DFWI_WARNINGS_AS_ERRORS=OFF to relax
cmake --build build -j
ctest --test-dir build --output-on-failure
cmake -S . -B build-asan -DFWI_SANITIZE=ON -DCMAKE_BUILD_TYPE=Debug   # ASan + UBSan
```
Tools (in `build/`): `first_sound`, `grain_demo`, `field_demo` (original); `fwi_record`, `fwi_discover` (see README).
Tests: engine, granular, field (original); dsp, lockin, sensing, scenario, export; CLI smoke tests; `alsa_null_smoke` when ALSA is present.
Synthetic tests validate algorithms, not hardware.
