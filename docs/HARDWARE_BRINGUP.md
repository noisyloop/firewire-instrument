# Hardware bring-up
The simulated backend represents analog line channel counts only; it does not emulate FireWire packets or AKM registers. No board wiring has been verified.

## Stage A: baseline
Identify exact model and board revision. If native operation is available, record Linux enumeration, audio channel mapping, sample rate and loopback results. Keep original firmware intact.

## Stage B: passive investigation
Identify ADC/DAC part numbers, power rails, logic levels, clock ownership, reset/mute and configuration buses. Record measured BICK, LRCK and MCLK. Use appropriate high-impedance probes and avoid phantom-power circuits. Do not connect competing clock/data drivers.

## Stage C: replacement
Select MCU/FPGA/SBC after determining actual lane counts and timing. First verify an independent stereo DAC test, then plan reversible isolation of original drivers and a muted low-level output test. Capture and multichannel follow. No cuts or writes before recovery plan.

## Software contract
The DSP consumes normalized float samples and produces up to eight output channels. A future backend handles DMA, format conversion, sample clocks and channel mapping. Current demo uses synthetic input and offline stereo WAV. Granular memory is fixed-size and has eight voices; the current ring-buffer implementation intentionally permits reading across the write head, so discontinuities are possible. No real-time performance or embedded memory budget has been verified.
