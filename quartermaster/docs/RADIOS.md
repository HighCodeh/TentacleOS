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

# Legacy standalone radio receiver contract

This document describes the earlier standalone experiment and radio simulator.
These Quartermaster-specific receiver pages are not connected to the new stock
launcher app. Use the stock TentacleOS LoRa/SDR apps separately; shared-session
radio logging and controls remain pending. The current native app contract is
[documented here](../../docs/quartermaster/README.md).

The radio service uses its own command interface and synchronized snapshots, with no UI/LVGL header dependency. Partial service initialization releases its queues, buffers and worker. Receivers run independently of the Drive screen. LoRa and SDR can be requested while wardriving; physical concurrency remains unverified. Logs are written only while a drive is recording and not paused.

## LoRa

The vendor SX1262 driver uses SPI3 MOSI22/MISO23/SCLK21, CS26, BUSY4 and DIO1=5. A checked shared mutex protects display flushes and SX1262 bus acquisition. A failed teardown remains reserved and retries before reuse.

| Preset | MHz | SF / bandwidth | Sync |
| --- | --- | --- | --- |
| Raw 915 | 915.000 | 7 / 125 kHz | 0x1424 |
| LoRaWAN US ch0 | 902.300 | 7 / 125 kHz | 0x3444 |
| LoRaWAN EU ch0 | 868.100 | 7 / 125 kHz | 0x3444 |
| Mesh US LongFast | 906.875 | 11 / 250 kHz | 0x24B4 |
| Mesh EU LongFast | 869.525 | 11 / 250 kHz | 0x24B4 |

All use CR4/5. These are fixed receive examples, not band sweeps. Only matching modulation/frequency is heard. LoRaWAN presets receive normal-IQ uplinks. Length/header checks reject malformed packets; MICs and encrypted payloads are not decoded. Meshtastic source/destination/packet IDs are unauthenticated headers. No transmission API is exposed.

Four recent packets are visible. `radios.jsonl` preserves up to 255 payload bytes, frequency, RSSI/SNR, protocol/header status and fresh receiver position. GPIO reset is absent from the reference map; a wedged chip may require power cycling.

## RTL2832U / R820T2

The P4 pins [esp-rtl-sdr](https://github.com/hardcoreerik/esp-rtl-sdr/tree/4b8499ad0c70a077587eb259a5bb02e704f8fe4f) at `4b8499ad0c70a077587eb259a5bb02e704f8fe4f`, with Espressif USB Host 1.6.0. The unmodified managed dependency identifies/tunes the dongle and handles transfers. Highboy uses four 4 KiB transfers, a 256 KiB IQ ring, and checked PSRAM DSP/read buffers. USB constraints may require internal DMA storage. An unrecognized tuner remains an error; no forced profile is applied.

The user's generic RTL2832U/R820T2 is the target, not a tested compatibility claim. Spectrum uses 1.024 MS/s, a 256-point Hann FFT, 64 grouped bins and peak offset/dBFS. The GUI steps 88-108 MHz. dBFS is digital amplitude, not calibrated dBm.

ADS-B uses 1090 MHz / 2 MS/s, a streaming preamble detector and strict 24-bit CRC. DF17 provides ICAO, callsign and Q-bit barometric altitude; 16 aircraft are retained. Arbitrarily split IQ input is supported; detected loss resets partial decoding. There is no bit-error correction, CPR position, velocity, MLAT/UAT, FM/NFM playback or simultaneous spectrum/ADS-B.

Decoded aircraft are journaled at most once per second per aircraft during a drive. Receiver GPS describes the Highboy, not the aircraft. Native timestamps are assigned at chunk consumption (SDR) or completed-packet drain (LoRa), so buffering adds uncertainty. Raw IQ is not written to SD. Queue and IQ losses are bounded/counted; hardware throughput and packet-loss behavior require measurement.

## USB route and power

Charging and charger OTG output stay disabled. Use an appropriate externally powered USB host adapter/hub for the dongle. Confirm the shipped revision and bottom-port route first. J15 GPIO24/25 is a separate debug path.

On V2.03, P4 GPIO19 selects CP2105/native USB; C5 GPIO4 is active-low enable. QMH1 version 2 adds acknowledged disable control. P4 requests disable, waits for actual C5 GPIO confirmation, selects the route, waits 100 ms, requests enable and waits for confirmation before SDR starts. Stop drains USB before restoring CP2105. Missing ACK/link/power removes readiness. Do not mix version-1 and version-2 images.

The USB host handle stays installed and idle for the application lifetime after successful installation, respecting upstream limits on repeated uninstall/reinstall. Failed drains retain ownership and report retrying. Bias tee is not enabled. No automatic flash or USB power sourcing is performed.

## Simulator and hardware acceptance

`--radio-demo` enables synthetic LoRa/spectrum. `--radio-exercise` records a drive and switches LoRa presets and spectrum/ADS-B modes; synthetic IQ goes through the same DSP as firmware. The simulator title identifies synthetic input and it does not use the computer's radios.

Test each subsystem alone on arrival, then wardriving/GPS/LoRa, then SDR and alert audio. Verify USB unplug during setup/streaming, repeated stop/start, SD removal/full, GPS loss, power faults and sustained reception. Measure C5 and IQ drops, free heaps, stack watermarks and saved-file integrity. Build/simulator evidence cannot establish RF or electrical acceptance.
