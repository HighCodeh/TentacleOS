<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

# RTL2832 USB receiver

The driver is in `Drivers/rtl_sdr`; DSP, power and worker lifecycle are in
[SDR service](../sdr/README.md). The signed SD application is
`tools/app_sdk/sdrview/SDRView.hb` (ABI 1.25).

## Hardware contract

USB VID 0bda with PID 2832 or 2838, interface 0 alt 0, high-speed bulk IN
endpoint 81 with 512-byte MPS. Other devices/endpoints are not assumed compatible.
Tuner identity is read over the RTL2832 I2C bridge. FC0013 and R820T/R820T2
are implemented. R828D / Blog V4, other tuners, direct sampling and bias tee
are not implemented. The FC0013 connected on 2026-11-30 was advertised as R820T2;
software detection, not the listing, selects its register sequences and gain table.

Software tuning bounds: FC0013 24–1100 MHz; R820T 24–1766 MHz. These bounds do
not certify sensitivity, calibration or continuous useful coverage at the edges.
Rates: 240 kS/s, 1.024 MS/s and 2.048 MS/s. USB I/Q is unsigned 8-bit interleaved
I then Q. The receiver cannot transmit. DVB-T/DAB decoding is not part of this app.

Eight 16 KiB DMA buffers use the SDK's configured PSRAM DMA allocator and cache
maintenance. The single service task owns USB client dispatch and frontend access;
the USB library daemon runs separately. Control operations have a bounded deadline.
On EP0 timeout the root port is powered off, and teardown retains storage until
all callbacks have returned. Bulk stop halts, flushes and drains before freeing.
Unplug, failed initialization and repeated starts follow the same cleanup path.

## Upstream adaptation

Origin: https://github.com/osmocom/rtl-sdr at `797f8143266d983c56d8f35d2d442527529dd8a5`.
The `upstream/` tuner files retain GPL-2.0-or-later notices and COPYING.
The only tuner source changes cast two uint32_t frequency values to `unsigned`
for their printf format on ESP RISC-V. `rtl_sdr_frontend.c` adapts the upstream
baseband register sequence, FIR and samplerate calculation with checked transfers.

This is a scoped local integration exception: upstream builds a desktop libusb
library and does not provide an ESP-IDF component or this USB Host transport.
The tuner implementation remains separate from our USB transport and service;
no generated managed dependency is modified. To update, fetch a pinned revision,
compare tuner files and register sequencing, retain licenses, reapply the two
format casts, rebuild both host probe and P4, and rerun real USB tests.

## Validation boundary

`tools/sdr/mac_probe.c` runs the exact frontend against libusb on a Mac.
`rtl_test` independently identified FC0013 and had zero reported losses during
an initial short asynchronous 2.048 MS/s run. The first synchronous port probe
showed zero counter discontinuities at 240 kS/s and 1.024 MS/s, and one at
2.048 MS/s. A subsequent run received 3,276,800 counter bytes at each of the
three rates with zero discontinuities. These short Mac tests do not prove
loss-free P4 streaming. The first P4 attempt stopped with ESP_ERR_INVALID_STATE
before tuner identification and received zero bytes. Startup now retains the
failing stage and handles transient Type-C settle/mux contention. The follow-up
P4 attempt reached the 5 V startup and failed there, before enumeration: its
post-failure charger sample was 3504 mV, ADC valid, no live fault, no VBUS and no
recovery latch. That sample is near the 3500 mV host guard, but was taken after
the failure and cannot by itself identify which boost-start check rejected it.
Charging was subsequently observed at 350 mA after stopping SDR and letting
the display sleep. USB I/Q streaming and RF reception on P4 remain unvalidated.
No RF output power or calibrated dBm claim is made.
