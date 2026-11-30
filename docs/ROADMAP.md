# FireWire Instrument

Repurpose an M-Audio FireWire 410 or 1814 as a standalone experimental instrument. Model and board revision remain unconfirmed.

## Milestones
1. Portable offline DSP and WAV rendering; no hardware needed.
2. Desktop live audio and MIDI using an existing interface.
3. Stock FireWire baseline under Linux; document enumeration and audio tests.
4. Identify PCB components, converter interfaces, clocks, power rails and control buses. Preserve firmware and avoid writes.
5. Evaluate reversible controller isolation and external DSP connection. Do not drive a bus until its voltage, ownership and timing are verified.
6. Select embedded target and implement granular capture, modulation, feedback limiting and physical controls.

## References
- https://github.com/torvalds/linux/blob/master/sound/firewire/bebob/bebob_maudio.c
- https://github.com/alsa-project/snd-firewire-ctl-services
- https://github.com/electro-smith/DaisySP

The kernel driver is a host implementation, not replacement device firmware. Keep upstream licensing separate. No firmware redistribution or hardware compatibility claims yet.

## Status update (2026-11-30)
Done (software, simulated validation): DSP library, lock-in, sensing pipeline, Linux ALSA backend, recorder/characterisation CLI, read-only discovery, exports with provenance. Next: physical baseline (docs/EXPERIMENT_LOG.md "Pending"), then firmware identification (docs/FIRMWARE_RESEARCH.md). Not started: optical experiments, EM/VLF analysis, instrument-mode mapping of sensor data, GUI/oscilloscope.
