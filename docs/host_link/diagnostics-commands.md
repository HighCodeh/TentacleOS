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

# Companion diagnostics

All operations are authenticated, P4-local SYSTEM (`0x00`) commands with an
empty request. They allocate no worker or persistent buffer. Responses use
little-endian integers and the caller's bounded output buffer.

| Op | Response |
| --- | --- |
| `0x61` | 48 bytes: version u8 = 1; flags u8; reserved u16 = 0; eleven u32 values |
| `0x62` | Stage count u8; repeated required u8, error i32, name length u8, UTF-8 name |
| `0x63` | Flags u8, reset reason u8, PC/CAUSE/TVAL/RA/SP u32, task length u8, reason length u8, task and reason UTF-8 |

Metrics flags are C5 alive (bit 0), boot-loop protection (1), required boot stages
passed (2). The eleven values are uptime seconds, internal free/largest/minimum,
PSRAM free/largest/minimum, DMA-capable free, total boots, abnormal resets, and
consecutive abnormal boots. Memory capability pools overlap: DMA is not extra RAM.
Metrics are observations, not an atomic snapshot across all heaps.

Boot records are limited to `BOOT_REPORT_MAX_STAGES` (24), each name to 63 bytes.
Errors retain their signed ESP error value. Crash flags are abnormal end (bit 0)
and retained coredump (1); task is at most 16 bytes and reset description 63 bytes.
Missing captured crash information returns BUSY. No operation erases a coredump.

The Dev page refreshes metrics through the shared five-second polling loop, so
it cannot race another browser command. Boot and crash data refresh on entry or
explicit Refresh. All device strings are inserted as text rather than HTML.
The browser parser rejects truncated records, invalid flags and trailing data.

Validation: browser tests cover metrics, nonzero typed-array offsets, signed
boot errors, full-width addresses, malformed and truncated responses. `python3 tools/host_link/test_diagnostics.py` also compiles the production
adapter with ASan/UBSan, testing every undersized response, maximum boot-map
length, malformed requests and missing crash metadata. On-device
comparisons with the native diagnostics screen remain unverified.

## Cached battery state (`0x0065`)

No request payload. Response: version u8 (1), flags u8, SoC u8 (255 unknown),
reserved u8 (0), battery voltage u16 mV, signed battery current i16 mA, selected
charge limit u16 mA, effective charge target u16 mA, sample age u32 milliseconds
(UINT32_MAX unknown), status length u8 and up to 63 UTF-8 status bytes. Multi-byte
values are little-endian. Flags: valid=1, current-valid=2, voltage-valid=4,
estimated-SoC=8, charge-requested=16. Invalid measurements must be displayed as
unavailable, not zero. This copies the battery service snapshot under its lock;
it does not perform new I2C reads, change charging settings or infer cell
temperature. Selected/effective limits are not measured current.
