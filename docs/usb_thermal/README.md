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

# USB thermal stream driver

This transport supports the physically inspected Litus LSM164X Type-C module's
CH340 bridge (`1a86:7523`, vendor interface 0). It uses the managed Espressif
`usb_host_ch34x_vcp` 2.2.0 and `usb_host_cdc_acm` 2.4.0 drivers. USB device class
and VID/PID identify a bridge, not a sensor; the [thermal service](../thermal/README.md)
requires valid image frames before declaring the camera live.

The bridge is opened at 460800 baud, eight data bits, no parity, one stop bit;
DTR and RTS stay deasserted, matching the successful macOS capture. No sensor
commands are transmitted. The host configuration supplies an explicit accepting
enumeration filter because the enabled SDK policy otherwise rejects enumeration;
the discovery callback opens only the supported bridge/interface.

One service worker owns start, poll, read and stop. Native callbacks enqueue
bounded blocks and never call application code. The CDC input buffer is 2048
bytes; received data is split into 512-byte blocks in a 32-entry PSRAM queue.
The internal queue control structures and atomics remain internal. Overflow or
disconnect increments the stream generation and clears pending data so the
parser cannot join fragments across a missing region. Consumers reset their
partial parser whenever generation changes.

`usb_thermal_stop()` closes the bridge, unregisters CDC, drains devices, stops
the host event worker, uninstalls the host, then frees queues. A failure retains
ownership and storage; the caller must retry before releasing the PHY. Both
partial-start failures and normal shutdown use this same teardown. The CDC 2.4.0
uninstall timeout path is special: it has already invalidated its handle. The
driver waits for zero USB clients instead of retrying that non-idempotent call,
then drains/uninstalls the host. A restart-required flag prevents new camera
sessions because the inaccessible SDK allocation cannot be reclaimed through
its public API. The driver
does not operate the Type-C controller, 5 V boost or mux: those belong to the
[service's guarded power lifecycle](../thermal/README.md#lifecycle-and-memory).

The [wire protocol](../thermal/wire_protocol.md) was inferred and checked against
captured bytes, including checksums. Host parser validation and compilation do
not prove High Boy power/enumeration/streaming behavior; that needs a device test.
