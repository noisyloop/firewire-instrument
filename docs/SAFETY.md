# Safety and hardware preservation

`fwi_record` refuses real hardware (`--backend alsa`) unless you pass `--attest-safe`. That flag is *your statement*; the software cannot verify any of it.

Before every physical experiment:

1. **Phantom power OFF** (the 1814/410 front-panel or driver setting). Never use a mic input with phantom for sensing.
2. **Speakers and headphones disconnected** whenever a carrier above ~15 kHz or any sweep is used; start at amplitude <= 0.05 FS (default). The CLI refuses > 0.5 FS without `--allow-high-level` and > 20 kHz without `--ultrasonic-ok --verified-bandwidth-hz N`.
3. Line-level connections only. **Never connect the chassis** or any exposed metal to an output. **Never tie two outputs together.**
4. Do not inject signals into unidentified internal pins; do not bypass protection; do not touch clocks. No irreversible PCB changes.
5. Power off and unplug FireWire/mains before opening the case. Manual states 12 V DC 1 A (research.md, unverified on unit).
6. Prefer passive observation. If a required electrical condition cannot be verified, stop.

Software behaviours that back this up: outputs prefill with silence, fade in over 0.5 s (sweeps: 50 ms per step), and return to silence on exit and Ctrl-C. `fwi_discover` performs only reads.

**Firmware:** the 1814 special firmware reportedly freezes on commands it does not understand (kernel comment, bebob_maudio.c). Therefore no raw AV/C or register writes are implemented. Do not flash anything until the original firmware is backed up and a recovery path exists (docs/FIRMWARE_RESEARCH.md).
