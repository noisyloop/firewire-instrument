# BridgeCo firmware / device-control research

Status legend: **CONFIRMED** (read in source, 2026-11-30, upstream `torvalds/linux` master), **REPORTED** (secondary), **INFERRED**, **UNKNOWN**.

## Confirmed from the Linux BeBoB driver
Sources: `sound/firewire/bebob/bebob.c`, `bebob_maudio.c`, `drivers/firewire/core-device.c`.

| Fact | Status |
|---|---|
| 410 enumerates as vendor BridgeCo 0x000007f5, model 0x00010046 (spec `maudio_fw410_spec`); 0x00010058 also listed (NULL spec) under the same 410 comment | CONFIRMED IDs; role of 0x00010058 UNKNOWN (bootloader is INFERRED) |
| 1814: bootloader 0x00010070 (vendor M-Audio 0x00000d6c), runtime 0x00010071 with `maudio_special_spec` | CONFIRMED |
| On power-up 410/Audiophile/1814/ProjectMix wait for firmware. Firmware >= 5058 (build date >= "20070401") is stored in device flash; the host sends a one-time "cue" (3 quadlets: 0x00000001, 0x01110000, 0x00000000, little-endian write block) to `BEBOB_ADDR_REG_REQ`; the device bus-resets and re-enumerates running firmware. Older firmware requires host upload (driver refuses: "Use firmware version 5058 or later") | CONFIRMED |
| Implication: the original firmware is **resident in flash**, loaded by an on-chip bootloader; the driver never uploads a blob | CONFIRMED (for >= 5058) |
| 1814/ProjectMix use "special firmware": it "will be freezed when receiving any commands which the firmware can't understand"; mixer via direct write transactions at 0xffc700700000..0xffc70070009c; clock/format via a vendor-dependent AV/C CONTROL frame (bytes 2..5 = `00 04 00 04` in the source, then clock source, input/output digital format S/PDIF vs ADAT, lock flag) | CONFIRMED |
| 1814 clock sources (enum): internal(with digital mute), external S/PDIF/ADAT, word clock, internal | CONFIRMED |
| Metering block read at offset 0x00600000 from the M-Audio address base; 410 meter block 76 bytes; labels: Analog In, Digital In, Analog Out x4, Digital Out, HP Out | CONFIRMED |
| 1814 digital stream channel tables: S/PDIF vs ADAT channel counts by sample-rate tier; MIDI 1 in/1 out (1814), 2/2 (others) | CONFIRMED |
| Unit sysfs `modalias` = `ieee1394:ven%08Xmo%08Xsp%08Xver%08X` | CONFIRMED (`core-device.c`) |

## Processor
- DM1000: no datasheet found. Press/secondary material for the *family* (DM1100/DM1500) reports an ARM core (one summary says "ARM 926EJ") plus a proprietary media processor, up to ~300 MIPS — **REPORTED, unverified for the DM1000, and not established for the 410's controller**. Architecture, ISA, boot ROM, memory map, flash part, JTAG/UART: **UNKNOWN**.
- Do not assume any of these; identification requires reading chip markings on the PCB.

## Implications for the zero-extra-component goal
1. The device is a normal 1394 audio unit; the *host* controls it through AV/C and (1814) vendor writes. The cheapest unconventional uses need **no firmware change**: use the converters as a full-duplex measurement system through ALSA (what the software now does).
2. Custom code on the BridgeCo SoC requires: firmware image format, loader path, toolchain, debug access — all UNKNOWN. Because the bootloader loads firmware from flash, a *host-uploadable* path may not exist for firmware >= 5058; modifying flash means an unverified in-circuit write. **Do not attempt** until: flash part identified, full read-only backup verified twice, recovery path demonstrated.
3. Raw AV/C/FCP experiments must be separate from streaming code, read-only first (e.g. unit info, plug info, sample-rate status), and never on 1814 special-firmware with unknown commands.

## Next research steps (read-only)
Identify PCB revision and markings (photographs); search BridgeCo SDK/EVB documentation archives; capture bus traffic of the stock driver (`firewire-ohci` + `firewire-request` / debug logging) for read-only commands; compare firmware update packages' public headers without redistributing them.
