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

# USB UHF HID transport

`Drivers/usb_uhf` owns the native ESP-IDF USB host for the inspected NATION RFID
A7 reader. The connected unit enumerated as `03eb:2421`, ArteryTek Keyboard in
FS Mode. VID/PID alone does not identify a UHF reader: other products reuse it.
The [UHF service](../uhf/README.md) additionally requires a CRC-valid reader
identity beginning with `NA7` before transmitting inventory commands.

The transport discovers interfaces/endpoints from the active configuration and
compares the inspected HID report descriptors byte for byte. Vendor interface 0
has a 34-byte descriptor, usage page `FF00`, usage 1, 64-byte input/output reports,
and interrupt IN/OUT endpoints. Keyboard interface 1 has a 63-byte descriptor,
protocol 1, and eight-byte reports; the inspected device uses subclass 0. The
keyboard is optional for acquisition. A mismatched keyboard report descriptor
disables that input without accepting an unqualified vendor interface.

The inspected A7's cached configuration declares 82 bytes, although its descriptor
chain ends at byte 66 and the remaining 16 bytes are zero. The driver accepts this
specific firmware quirk only after checking VID/PID `03eb:2421` and matching all
82 captured bytes exactly. Its local descriptor walk then ends at byte 66; the
SDK's cached buffer and `wTotalLength` remain unchanged. Other configurations use
the original length checks, and HID report/endpoint qualification still applies.
The captured mapping is vendor interrupt IN `82` / OUT `01` and keyboard IN `81`.
This addresses the reproduced `config-check` rejection after successful
enumeration; it does not change power limits or establish physical tag reading.

Only standard GET_DESCRIPTOR requests are used during qualification. These
requests keep `wLength` equal to the exact inspected descriptor size;
the EP0 IN receive capacity is rounded to the device's runtime maximum packet
size, plus the eight-byte setup packet. Full-speed EP0 packet sizes 8, 16, 32 and
64 are accepted, with explicit buffer bounds and exact returned-length checks.
This follows the managed USB host's own GET_CONFIG_DESCRIPTOR implementation.
The previous unrounded receive capacity violated the SDK's IN-transfer contract;
correcting it does not establish a cause for the observed boost faults.

Vendor commands use the verified interrupt OUT endpoint, 64-byte payloads, and zero
padding after the NRP frame. There is no report-ID byte on the USB wire and no
SET_REPORT fallback. The output transport is native-only; `.hb` applications do
not receive arbitrary USB commands, endpoints, callbacks or handles.

A native worker owns USB client event processing, report copying and lifecycle.
The host event daemon runs on the radio core. Four transfers per input interface
retain USB-allocated DMA buffers. Their callbacks copy reports in completion
order into a 64-report PSRAM ring and immediately rearm input. No HID reports
enter the global keyboard/input manager. App memory is never retained.

Overflow discards the queued batch and advances a generation; `dropped` counts
overflow incidents, not individual reports. Disconnect also resets the queue and
advances the generation. The service resets partial decoders at each generation
boundary. A failed transfer stops acquisition with a visible error.

Native status distinguishes enumeration-filter callbacks (`descriptors_seen`),
rejections, fully enumerated `NEW_DEV` callbacks (`new_devices`), and devices
opened by the client (`devices_seen`). The last filter VID/PID and EP0 packet size
are retained alongside the open stage, interface and stage time in milliseconds
since boot; interface 255 means no interface applies. Stage names cover device
open, device/configuration/report descriptors, configuration checks, interface
claims, input submission and ready. Grouped filter/stage updates and status reads
share a short critical section. Cleanup preserves the last stage/error until the
next start/open attempt. Zero HID reports alone do not prove enumeration failed.
These are native diagnostics, also printed by `uhf status`; the `.hb` ABI is
unchanged.

`usb_uhf_stop()` first quiesces the root port, then halts/flushes endpoints and
drains pending callbacks before releasing interfaces, closing the device and
deregistering the client. It hands final library-event draining and uninstall to
the still-running host daemon. Client/device counts alone do not include queued
NO_CLIENTS/ALL_FREE or processing flags; the daemon drains them and retries
uninstall errors before declaring completion. After handoff the caller makes no
host-library lifecycle calls and frees buffers only after successful completion.
If daemon creation failed, the caller uses the same bounded drain helper on each
stop attempt. A pending EP0 request is cancelled through root-port shutdown.
Any incomplete teardown retains ownership and buffers for retry. The service
disables external 5 V before host teardown and restores mux and Type-C role only
after the driver releases ownership. This closes a source-proven shutdown race;
it is not established as the cause of the earlier physical UHF failures.

Validation: `python3 tools/highboy/tests/test_uhf_usb.py` compiles the production
transport with host mocks and UBSan. It checks subclass-0 keyboard qualification,
optional keyboard rejection, exact report descriptors, 64-byte output padding,
34/63-byte descriptor requests at all four EP0 packet sizes, exact setup lengths,
rounded receive capacities, invalid sizes/bounds, retained open-stage failures,
the captured 82-byte A7 configuration and unchanged valid 66-byte configurations,
wrong-identity rejection, mutated prefix/padding/total lengths, buffer immutability,
malformed descriptor-chain bounds, actual-fixture interface opening,
callback order, completion-before-disconnect recovery, bounded overflow, queued
library events, daemon-owned uninstall retries, partial-startup cleanup and
retained ownership on incomplete/error teardown. This does not establish High
Boy electrical or USB behavior.
