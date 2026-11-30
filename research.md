# Hardware research: M-Audio FireWire 410 / 1814

Status: preliminary source-based research; actual unit and PCB revision unknown. No verified schematic, board-level pinout or firmware dump. Do not treat this as a wiring guide.

## Candidate components

| Model | Component | Role | Evidence |
|---|---|---|---|
| 410 | AK5380VT x1 | Stereo ADC | Contemporary manufacturer interview [1], corroborated by [2] |
| 410 | AK4355VF x1 | Six-channel DAC | [1], [2] |
| 410 | AK4381VT x2 | Stereo DAC | [1], [2]; exact headphone/output assignment unknown |
| 410 | BridgeCo BeBoB controller | FireWire audio transport | Linux device table [3]; exact silicon unverified |
| 1814 | BridgeCo DM1000 | Embedded interface processor | Linux driver commit [4] |
| 1814 | AK5385A | ADC for inputs 1–2 | Secondary report [5]; verify PCB |
| 1814 | AK5381 | ADC for inputs 3–8 | Secondary report [5]; verify PCB |
| 1814 | AK4358 | Multichannel DAC | Secondary report [5]; verify PCB and channel routing |

Both have mic preamps, headphone circuitry, MIDI and digital audio. Exact op amps, PHY, flash, RAM, oscillator, regulators, panel controller and test pads remain unidentified. The 410 has two analog inputs and eight line outputs; the 1814 has eight line inputs and four line outputs plus ADAT capability. Headphone paths must be mapped separately [6,7].

## Digital audio interfaces

AK5380 supports 24-bit I2S or MSB-justified serial output [8]. AK5385A supports these formats and selectable clock master/slave operation [9]. AK5381 supports comparable formats and master/slave modes [10]. AK4358 supports parallel serial data lanes and TDM modes [11]; this is a chip capability, not proof that the 1814 uses TDM. AK4355 is a six-channel DAC [12]. Obtain complete AK4355 and AK4381 datasheets before drawing a wiring plan.

At 48 kHz, example stereo 32-bit slots imply LRCK=48 kHz, BICK=3.072 MHz and MCLK=12.288 MHz at 256fs. These are example configurations, not measured board clocks. AK5380 requires continuous clocks in normal operation and power-down when clocks are absent [8]. Other chips have their own reset and clock sequencing requirements.

Map MCLK, BICK/SCLK, LRCK, ADC SDTO, DAC SDTI, format straps, reset/power-down, mute, control bus and ground. Verify actual voltage thresholds; do not assume all signals are 3.3 V. Identify clock ownership and bus drivers before attempting injection.

## Firmware and host protocol

Linux BeBoB recognizes the 410 under vendor BridgeCo with model IDs 0x00010046 (has a 410 spec) and 0x00010058 (NULL spec; role not stated in source); the 1814 appears as M-Audio bootloader 0x00010070 and runtime 0x00010071 [3, 14]. (Earlier text called 0x00010058 an "alternate ID"; its role is unconfirmed.) The 1814 firmware is customized and includes write-only parameters [4]. The Linux driver is host-side software, not executable device firmware. Investigate boot behavior, firmware provenance, ROM/flash part numbers and read-only captures before any modification. ASFireWire reports successful 1814 streaming and cold boot at 48 kHz [13]; this is maintainer-reported, not verified on our unit.

## Bypass architecture

Retain analog input conditioning -> ADC -> new DSP -> DAC -> original output stages. Preserve power, clocking and mute/reset if feasible. An alternative is optical digital audio (1814 ADAT; 410 S/PDIF) if standalone routing can be established. This avoids board surgery, but standalone operation has not been verified.

First target: stereo 48 kHz output from our C++ engine through the original DAC, then stereo capture, then multichannel. Choose MCU/FPGA/SBC only after counting data lanes, clock domains and control requirements. Front-panel encoders may be reusable; analog gain pots are not automatically digital controls.

## Inspection and validation checklist

- [ ] Record model, PCB revision, chip markings and connector labels.
- [ ] Verify original power supply rating/polarity; manuals specify 12 V DC 1 A. Disconnect power and FireWire before opening.
- [ ] Identify converter pinouts from full datasheets and trace candidate nets with power off.
- [ ] Identify flash technology, supply voltage and bus; plan read-only backup with verified isolation. Never assume SPI or use an unverified programmer.
- [ ] Establish native operation on Linux if possible; capture enumeration, sample rates, channel mapping and baseline loopback.
- [ ] With appropriately rated high-impedance probes, observe clock/data/control and reset during normal operation. Avoid phantom-power circuitry and shorting adjacent pins.
- [ ] Determine reversible isolation (e.g. verified series links or buffer enable); never attach a second active driver to an existing driven net.
- [ ] Prototype DSP separately; use muted outputs and low amplitude test signals when connecting.
- [ ] Record measured values and evidence in a revision-specific net map; no destructive cuts or firmware writes without recovery plan.

## Claim register (added 2026-11-30)

| Claim | Device | Rev | Status | Source | To verify |
|---|---|---|---|---|---|
| Model/vendor IDs above | 410, 1814 | any | confirmed (source) | kernel bebob.c [14] | observe on unit with `fwi_discover` |
| Firmware >= 5058 lives in device flash, loaded by bootloader on a host cue | 410/1814 | fw >= 5058 | confirmed (source) | bebob_maudio.c [14] | read firmware version on unit |
| 1814 special firmware freezes on unknown commands; mixer = direct writes 0xffc700700000.. | 1814 | any | confirmed (source) | bebob_maudio.c [14] | n/a (do not test) |
| Converter part numbers (AK5380/AK4355/AK4381; AK5385A/AK5381/AK4358) | see table | unknown | reported | [1,2,5] | PCB inspection |
| BridgeCo SoC includes an ARM core | DM1000? | unknown | reported, family-level, secondary | press summary [15] | markings + datasheet |
| 48 kHz clock ratios (3.072 MHz BICK, 12.288 MHz MCLK) | any | unknown | theoretical | arithmetic | scope the board |
| Usable analog bandwidth above 20 kHz | any | unknown | unknown | none | `sweep --control` measurement |
| Capacitive hand sensing works through stock I/O | any | unknown | untested (simulated algorithms only) | docs/EXPERIMENT_LOG.md | physical experiment |

See docs/FIRMWARE_RESEARCH.md for the detailed driver findings and docs/EXPERIMENT_LOG.md for experiments (all current numbers are simulated).

## Sources

1. Contemporary M-Audio representative interview (Russian): https://3dnews.ru/editorial/m-audio-2004/
2. Contemporary Japanese review: https://av.watch.impress.co.jp/docs/20040119/dal129.htm
3. Linux device table: https://android.git.googlesource.com/kernel/common/+/9669b2499ea377764f8320dd562dd6cd4ea80a5d/sound/firewire/bebob/bebob.c
4. Linux special firmware commit: https://git.zx2c4.com/linux-rng/commit/sound/firewire/Kconfig?id=3149ac489ff8dea0c305c7f97ac2a1b4ad54f5be
5. Gearspace community component inventory (secondary): https://gearspace.com/threads/audio-interfaces-and-their-ad-da-chips-listed.542009/
6. 410 manual: https://cf3.zzounds.com/media/FireWire410_Manual-2fe82d6239f757d881df731f389347c6.pdf
7. 1814 manual: https://www.manualslib.com/manual/454484/M-Audio-Firewire-1814.html
8. AK5380 datasheet: https://media.digikey.com/pdf/Data%20Sheets/AKM%20Semiconductor%20Inc.%20PDFs/AK5380.pdf
9. AK5385A datasheet: https://media.digikey.com/pdf/Data%20Sheets/AKM%20Semiconductor%20Inc.%20PDFs/AK5385A.pdf
10. AK5381 datasheet: https://www.alldatasheet.com/datasheet-pdf/pdf/206775/AKM/AK5381.html
11. AK4358 datasheet: https://dtsheet.com/doc/1246379/ak4358-english-datasheet
12. AK4355 datasheet excerpt: https://www.datasheetq.com/pdf-html/AKM/5page/AK4355.html
13. ASFireWire: https://github.com/mrmidi/ASFireWire/blob/main/README.md

14. Linux BeBoB driver (read in full for the facts above): https://github.com/torvalds/linux/blob/master/sound/firewire/bebob/bebob.c and https://github.com/torvalds/linux/blob/master/sound/firewire/bebob/bebob_maudio.c ; unit modalias: https://github.com/torvalds/linux/blob/master/drivers/firewire/core-device.c
15. BridgeCo media-processor press coverage (secondary, DM1100/DM1500 family): https://phys.org/news/2005-01-bridgeco-debuts-media-processors.html

Upstream code to investigate: https://github.com/torvalds/linux/tree/master/sound/firewire/bebob and https://github.com/alsa-project/snd-firewire-ctl-services . Keep third-party licensing and firmware provenance separate.

## Physical sensing research
See [field sensing and motion](docs/FIELD_SENSING.md) for frequency limits, coherent detection, zero-component constraints, experimental controls and safety. Actual radiated emissions and hand sensitivity are unknown. Audio Nyquist limits are not measured analog bandwidth. Prioritize native hardware characterization and original firmware investigation before replacing the controller.
