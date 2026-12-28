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

# RTL-SDR spectrum app

`tools/app_sdk/rtlsdr/RTLSDR.hb` implements **RTL2832U + Fitipower FC0013** through
`api->usb_host`. It does not call the native `api->sdr` service. Identification,
baseband initialization, tuner PLL/calibration, gain, IQ acquisition, FFT and the
waterfall all live inside the app. This build deliberately rejects other tuners.

USB identity is read automatically from each enumerated device descriptor. The app
skips and closes devices outside the supported `0BDA:2832` / `0BDA:2838` identities,
including a hub enumerated before the dongle, and waits for a compatible device.
It does not send RTL vendor requests to arbitrary USB devices. No user-entered
VID/PID is required. The display reports the current descriptor, interface, tuner
or IQ stage; `0x0107` means a timeout, not an identity mismatch. This discovery
change is covered by host mocks, including a non-SDR device before the dongle.
The user confirmed reception on Highboy after the session-contention fix;
physical hub discovery has not been separately validated.

A timeout returned directly by `usb_host->snapshot` means the session/gate was
busy, not that a device transfer failed. The app retries cooperatively until a
snapshot is available or BACK is pressed, without stopping the session or cutting
VBUS because of lock contention. This does not force the rail on before attachment
or after a power guard/terminal USB failure; those remain firmware-owned. Error
stage retrieval likewise tolerates contention and retains a visible fallback.

## Native receiver configuration

The built-in Quartermaster Radio page uses `sdr_spectrum_start_config`, not the
FC0013 `.hb` application. Its copied configuration selects center frequency,
1.024/2 MS/s sampling, an optional R820T2-only requirement and a worker IQ
callback. The default `sdr_spectrum_start` API retains the existing fixed
433.920 MHz FFT behavior. Callback sessions use an 8 KiB read buffer and
256 KiB PSRAM pull ring; callbacks run on the receiver worker, never USB's
completion task. IQ loss counters are supplied for decoder resynchronization.
The caller keeps callback context alive until checked stop returns ESP_OK.

The native worker now uses a checked PSRAM stack. Guarded boost precedes routing
and enumeration, with 350 ms cooperative power settling and attachment checks.
Failure/stop retains ownership until driver, routing, role, power and no-sleep
cleanup finish. The driver profile is checked before R820T2-only streaming;
unknown/different tuners fail explicitly. Bias-T remains off. These changes are
covered by expanded native lifecycle host mocks; they have not been tested on a
Highboy. See [Quartermaster receiver scope](../quartermaster/README.md#radio--lora--rtl-sdr).

## Spectrum layout

The app uses the current display dimensions: the graph fills the available width
in both 240×320 portrait and 320×240 landscape. A compact frequency header and
LIVE/HOLD indicator sit above the spectrum; frequency ticks separate the spectrum
from the scrolling waterfall. UP/DOWN changes the relative dBFS floor, OK pauses
only the display, and BACK stops USB. UI chrome and trace follow the selected theme;
the fixed heat palette encodes signal intensity. Error stages use a two-line area
and hide the graph so messages are not obscured. Graph buffers remain bounded,
allocated through the app memory API, and are released after USB cleanup.

The P4 UI ABI `metrics` previously reported a fixed portrait size. Firmware now
reads the active LVGL display resolution under its UI lock. Retained image creation
also validates against that resolution, rather than a fixed 240-pixel width. Install this P4 fix
once for landscape dimensions; C5 firmware is unaffected. The ABI layout/version
is unchanged. Host tests exercise both orientations and image-allocation cleanup.
The user confirmed the updated app works on Highboy after the image-bound fix;
this is functional confirmation, not a sustained-throughput benchmark.

## Install and controls

Requires the already-published **ABI 1.27**, with generic USB host and UI. Build
only the app with `tools/app_sdk/rtlsdr/build.sh` (ESP RISC-V toolchain on PATH,
`SYSTEM_PYTHON` with PyNaCl), then copy `RTLSDR.hb` to `/sdcard/apps/RTLSDR.hb`.
No P4 or C5 rebuild/flash is needed on firmware already providing that ABI.
Capabilities are `0x220` (UI and USB host). The native SDR service still exists
for older apps; it is not part of this app's execution path.

The app tunes **433.920 MHz**, samples **1.024 MS/s** and selects **19.7 dB manual
gain**. It explicitly leaves GPIO0/Bias-T OFF. It uses a 1400 mA output limit,
subject to the firmware's existing battery/USB attachment and power protections.
This limit is not a measurement of adapter consumption.

- Open the app, disconnect the Mac when prompted, then attach the SDR.
- Spectrum above waterfall covers nominally 433.408–434.432 MHz.
- OK pauses the display while USB reception continues.
- UP/DOWN adjusts the display floor in 5 dB steps.
- BACK cancels initialization or stops streaming and releases the USB session.
- Failures display their stage and code; unsupported tuner identification fails
  immediately instead of waiting for a native SDR profile timeout.

The app checks VID/PID (`0BDA:2832` or `0BDA:2838`), interface 0/alternate 0 and
bulk IN endpoint `0x81`, then probes the FC0013 chip ID `0xA3`. The first device
in the session is used. Unknown devices are not configured with tuner writes.

## Memory and lifecycle

The firmware owns USB transfers and copies submitted requests; no application
callback is installed in the USB driver. Control initialization waits cooperatively
for each completion and checks BACK between requests. A failed request latches
the error and stops subsequent register writes. Session stop owns cancellation,
including EP0; app buffers are not USB DMA buffers.

Four 16 KiB bulk requests are pipelined and collected in submission order. Short
reads preserve I/Q byte pairing across completions. The latest 512 complex samples
feed a DC-removed Hann-windowed FFT with 256 display bins. Levels are approximate,
relative **dBFS**, not RF dBm. Rendering occurs every 25 completed bulk blocks;
this is a visualization, not a lossless IQ recorder or calibrated analyzer.

App scratch, FFT workspace, IQ staging and image history use the app memory arena
(PSRAM). The image is created after samples arrive and freed on exit. No app-owned
worker tasks are created. Host/RTOS and UI allocations remain governed by the
firmware ABI. UI chrome follows the theme; intensity uses black/blue/cyan/green/
yellow/red. Portrait and landscape use the available UI bounds.

## Source and licensing

FC0013 code under `tools/app_sdk/rtlsdr/protocol` is a scoped local adaptation of
[librtlsdr v2.0.3](https://github.com/steve-m/librtlsdr/tree/v2.0.3),
archive SHA-256 `851b87a62e548470c287c26669b83abb665d83bccb8d8492d07a697c7b9c4e37`.
It retains Hans-Frieder Vogt, Fitipower and Steve Markgraf notices and its
**GPL-2.0-or-later** license. Baseband register sequencing in `rtl_device.c` is
adapted from librtlsdr by Steve Markgraf and Dimitri Stolnikov. First-party code
retains the project's GPL-3.0-or-later notice.

The exception is needed because a freestanding `.hb` cannot link libusb, stdio or
an ESP-IDF component. Local changes remove the PLL failure's stdio call and use a
32-bit VCO calculation bounded to 20 MHz–1 GHz tuning (VCO below 3.8 GHz), avoiding
unsupported precompiled libgcc relocations. The app itself fixes RF at 433.920 MHz.
The small `rtlsdr_i2c.h` adapter is first-party; I2C calls are adapted to checked,
cancellation-aware generic USB requests. To update,
review upstream driver changes and license, rerun host tests and the Mac adapter
test before hardware deployment. Do not substitute R820T2 register sequences.

## Validation

`bash tools/app_sdk/rtlsdr/test.command` exercises every control failure position,
unsupported tuner, complete mocked app initialization/streaming, split I/Q reads,
malformed descriptors, control timeout and BACK during initialization/streaming.
FFT tests check positive/negative tones, DC rejection and amplitude normalization.
`tools/sdr_spectrum/test.command` also checks rendering and empty entry/exit.

Hardware test on macOS, 2026-12-01: the user's dongle reports `Generic RTL2832U`
(`0BDA:2832`) with **FC0013**, despite V3/R820T2 enclosure markings. librtlsdr's
30-second counter test at 1.024 MS/s reported zero minimum samples per million
lost. The new app's **same `rtl_device.c` and FC0013 source**, compiled for Mac and
connected through libusb, initialized successfully with 160 control transfers and
received 4 MiB of varying IQ samples in about 2.1 seconds at 433.920 MHz.

This confirms the protocol initialization on that dongle. It does not prove the
Highboy's power/USB transport under load, reception of a known RF source, or the
cause of the previous Highboy resets. Those remain physical validation items.
