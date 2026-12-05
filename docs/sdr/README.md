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

# SDR service and SDRView

The reusable service owns USB role, power, acquisition, DSP and audio. Its
native worker retains every DMA/DSP buffer; the `.hb` receives copied snapshots.
It never calls into unloaded app code. The SDK binds the session to the caller
and stops it before the binding is reclaimed. The driver is documented in
[RTL-SDR](../rtl_sdr/README.md).

## Power and startup

Opening SDRView creates its canvas before starting the worker. While the Mac
is connected it displays `Unplug Mac; connect RTL-SDR`. It waits for external
VBUS to disappear, reserves the native USB host role, sets USB-C source mode,
waits for attachment and requests the existing 5 V / 500 mA profile. Existing
charger guards remain enabled. During reception it checks charger validity,
VBAT >= 3.5 V, boost fault and thermal regulation once per second. A failure
stops reception and retains a readable error. Back, display preemption, app kill
and unplug shut down audio and power, drain USB and restore routing/role before
releasing ownership. It is incompatible with simultaneous Ethernet/HID/MSC USB.

Cable removal is observed by two independent controllers. Source-role entry
allows up to two seconds for the Type-C VBUS indication to settle, retrying only
an invalid-state refusal before any role change. USB data routing allows one
second for contention with the mux monitor to clear. Permanent failures and
other error codes still stop startup; charger guards remain unchanged. Errors
retain the operation name in the snapshot and wrap on the app screen. A 5 V
startup failure also samples battery voltage, live fault, ADC validity, VBUS,
recovery flag and charger status for the next serial inspection.

## Signal processing

512-point complex FFT, Hann window and block DC removal. Two neighboring FFT
bins are peak-reduced into each of 256 displayed bins. Linear-power averaging
uses 0.65 previous + 0.35 current. FFT updates are limited to 20 Hz. Levels are
coherent-gain-normalized dBFS, not antenna-input dBm; central DC cancellation is
not useful for measuring a carrier exactly at center. Waterfall maps -90..-10
dBFS into a fixed palette, so levels remain comparable while gain is unchanged.
A clipping indicator uses near-full-scale I/Q samples, not inferred RF power.

WFM mono, NFM and AM use 240 kS/s and 24 kHz mono output. FM uses complex phase
difference; AM uses envelope detection and slow gain normalization. Narrow modes
apply four cascaded input low-pass sections. Audio uses an 81-tap low-pass before
10:1 decimation; WFM also applies approximately 50 us de-emphasis. Audio level is
an app multiplier on the device's global volume. Squelch uses the current FFT
peak in dBFS; it is not a calibrated receiver sensitivity setting. No stereo,
RDS, SSB, digital voice, DVB-T, DAB or protocol decoder is claimed.

## Snapshot states

| Value | Meaning |
| --- | --- |
| 0 | Idle, hardware released |
| 1 | Waiting for Mac / external USB power to be disconnected |
| 2 | Waiting for the USB receiver / enumeration |
| 3 | Detecting and initializing the tuner |
| 4 | Stream configured; byte count confirms actual data arrival |
| 5 | Stopping and draining ownership |
| 6 | Retained error, with code and detail |

The first four bulk buffers after a reconfiguration are counted but excluded
from the FFT/audio and byte-counter diagnostic to discard startup transients.
Read `received_bytes`, `bytes_per_second` and `blocks` together with the state;
state 4 alone is not proof that an RF signal has been decoded.

## Controls

Default landscape, buttons on the right. Physical directions are remapped to
screen directions. Left/right tunes by the selected step; OK opens settings;
Down holds the display only (reception and audio continue); Back exits. Settings
include frequency digit entry, step, span, demodulator, the detected tuner's
actual gain table, audio level, squelch, +/-200 ppm, portrait/landscape, USB
counter test and restart. In audio mode the span is fixed to 240 kHz.
USB diagnostic switches the RTL to its internal byte counter: this is NOT RF
reception, and the screen labels it explicitly. Configuration and history are
currently per session; no persistence or SD recording is implemented yet.

## Deployment and tests

Build P4 with `bash tools/build.sh p4`, then guarded app-only OTA flash. Build the
signed application with `bash tools/app_sdk/sdrview/build.sh` in the project RISC-V
toolchain and copy SDRView.hb to `/apps/` on SD. One P4 update installs ABI 1.25;
subsequent app-only UI changes can replace the `.hb` without reflashing.

Host DSP tests: `tools/sdr/test_dsp.c` checks a known complex tone's frequency
and -6 dBFS amplitude, constant-input DC rejection, and WFM/NFM/AM 1 kHz recovery.
UI tests render both orientations, settings and frequency editor, verify dirty
rectangle reconstruction and tuning bounds under undefined/bounds sanitizers.
Rendered test fixtures use synthetic input and are not hardware RF captures.
`python3 tools/sdr/test_startup.py` exercises the actual retry helpers with
transient/permanent failures, partial role entry and cancellation using mocks.

Native console: `sdr status`, `sdr stop`, `sdr start [Hz] [rate]`,
`sdr test [Hz] [rate]`. App console: `sdrview status`, `sdrview frame`.
Actual I/Q byte throughput and diagnostic discontinuities remain separate from
FFT frame counts. A real stream has no source sequence counter; an apparently
healthy throughput figure alone cannot prove absence of dropped I/Q samples.
