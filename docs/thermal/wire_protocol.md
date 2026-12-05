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

# LSM164X observed USB serial stream

This document records the actual device capture used by the first ThermalView
implementation. It is not a manufacturer protocol specification. The seller's
`利特斯LSM164X-USB 公头使用手册.pdf` was not available locally or located in the
public searches on 2026-12-03. The advertised product is Litus LSM164X-TYPE-C.

## Transport evidence

The Mac enumerated the connected camera as VID `1A86`, PID `7523`, USB Serial
(CH340 family). A passive read at **460800 baud, 8 data bits, no parity, 1 stop bit**
produced repeated valid frames without application commands. No sensor settings
were written. Device-descriptor identity alone is not enough to distinguish this
camera from other CH340 devices; the valid thermal stream provides that check.

The initial capture contained five complete frames plus a partial sixth. A longer
independent capture contained 260 complete frames. Every complete frame in both
captures passed the checksum and trailer below. The sensor's sampling mode,
maximum refresh rate and configuration-command protocol remain undocumented.

## Observed frame

All offsets are zero-based. Total frame size is **1547 bytes**.

| Offset | Bytes | Interpretation supported by capture |
| --- | --- | --- |
| 0 | 2 | Header `5A 5A` |
| 2 | 1 | Observed frame type `33` |
| 3 | 2 | Big-endian payload length `06 02` = 1538 |
| 5 | 1536 | 768 big-endian 16-bit pixel words |
| 1541 | 2 | Big-endian sensor-temperature-like word |
| 1543 | 2 | Big-endian sum of bytes 0 through 1542, modulo 65536 |
| 1545 | 2 | Trailer `A5 A5` |

The parser preserves unsigned raw words. The presentation interprets these as
centidegrees Celsius; that scale is consistent with the observed room scene but
has not been verified against a reference thermometer or manufacturer manual.
Negative-temperature encoding is not established by these positive-temperature
captures. The final sensor word must not be presented as a verified measurement
of room air temperature.

The first initial frame has first pixel `08 4D` = 2125, last pixel `08 67` = 2151,
sensor word `0F 5A` = 3930, and checksum `F0 E4`. Reading from offset 4 with
little-endian words can give deceptively plausible positive values while shifting
the entire image by one pixel. Payload starts at **offset 5, big-endian**.

The 768 samples are displayed as a 32 by 24 matrix, consistent with the module
family. Exact physical orientation, field of view, optical distortion and
emissivity settings remain subject to a controlled scene check and vendor data.
Interpolation changes display pixels; it does not increase native resolution.

## Parser and validation

The caller allocates `thermal_parser_t` in PSRAM and owns its lifetime. The parser
has no allocator, hardware, LVGL or logging dependency; the service reports errors
and lifecycle feedback. `thermal_parser_init()` registers the callback and
clears counters. `thermal_parser_reset()` discards a partial packet while keeping
the callback and counters. `thermal_parser_feed()` accepts arbitrary USB chunk
sizes. A callback receives a borrowed frame valid only during that callback.
Calls to the same parser must be serialized; callbacks must not re-enter it.

Length, type, checksum and trailer must all match before a frame is emitted.
Corruption triggers bounded resynchronization, retaining possible subsequent
headers. Matching bytes inside a valid payload do not restart the frame.

Run from the repository root:

```sh
python3 tools/highboy/tests/test_thermal_parser.py
```

The host test builds the production parser with UBSan and checks the five-frame
real fixture, one-byte fragmentation, USB-sized chunks, checksum corruption,
trailer corruption, invalid length, inserted/deleted bytes, embedded header bytes,
overlapping synchronization bytes, reset and 1000 noise/recovery iterations.
This verifies framing and memory bounds; it does not validate High Boy USB Host,
temperature accuracy or physical sensor orientation.

On the development Mac, the first ASan attempt hung inside the system ASan/dyld
initializer before `main`; that process was terminated. UBSan execution completed.
Do not report ASan as passed.

Two additional host suites compile the production USB driver and thermal API
wrapper against simulated hardware dependencies:

```sh
python3 tools/highboy/tests/test_thermal_usb_lifecycle.py
python3 tools/highboy/tests/test_thermal_api.py
```

The lifecycle suite checks normal and repeated teardown, close failure retaining
buffers, host-device drain timeout, and the CDC SDK teardown timeout that removes
its global before returning `ESP_ERR_NOT_FINISHED`. The thermal driver must not
call CDC uninstall again in that state; it retains callback storage until the USB
client count reaches zero and quarantines restart until a device reboot.

The API suite uses the real ABI header and checks app capabilities, task ownership,
snapshot-copy bounds, asynchronous cancellation, dimensions, and the complete
32-by-24 CSV payload. Injected directory/open/stream/write/sync/close errors must
remove any newly created partial file, return an error and leave the returned
path empty. Tests use a temporary host file, never the real `/sdcard` path.

Both suites passed with UBSan on the development Mac. They validate software
branches with simulated dependencies, not electrical power delivery, USB task
scheduling on ESP32-P4 or physical camera behavior.

## Evidence provenance

- Initial capture: `camera-passive-460800.bin`, 7767 bytes,
  SHA-256 `2e271a2c079a5bf07dead0469bfb87b14beda119bcef235b97aecb49160f24a0`.
- Longer capture: `camera-hand-460800.bin`, 402220 bytes,
  SHA-256 `4c76d3a6f2d42f7752ea828c5d31f2eb8da9e313f22adb5ca7a603d79b747316`.
  The filename alone does not establish a hand target was actually presented.
- The portable test fixture stores the first five complete initial frames under
  `tools/highboy/tests/fixtures/lsm164x_460800_frames.bin`.

No transmission commands, frame-rate changes, calibration writes or emissivity
commands have been inferred or sent by the implementation.
