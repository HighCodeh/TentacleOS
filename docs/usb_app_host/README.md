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

# Generic USB Host for native apps

ABI **1.26** adds `api->usb_host`. Applications include `tos_api.h`, which includes
`tos_usb_host.h`; distribute both headers with an app SDK. There are no IDF types,
USB handles or firmware function imports in this contract. A new USB class/vendor
driver can live entirely in a `.hb`, alongside its processing and UI. The
[specific SDR API](../sdr_spectrum/README.md) remains available independently.

A one-time P4 firmware update installs this interface. Later apps targeting this
ABI only need compiling/signing and copying to SD. No C5 firmware update is needed
for generic USB. Apps execute on P4; this does not upload executable code to C5.

## Permission and session

Request `TOS_CAP_USB_HOST` (`0x200`, `usb-host` in approval screens). UI adds `0x20`.
Every function checks the grant and current app context. `start(config, &session)`
returns immediately with a nonzero owner-scoped session. Poll `snapshot` until
`READY` or `ERROR`. `WAITING` means the host is running but no device has enumerated.
`UNPLUG` asks the user to disconnect the Mac/device-mode USB connection before the
Highboy takes the host role. BACK must always call `stop`, poll until it completes,
and remain cooperative with `should_stop`.

`config.current_ma=0` selects 500 mA. Requests from 500 to 1500 mA use the board's
supported boost steps, rounded down by the charger driver; this is a current
limit, not a promise that a peripheral can draw that amount in every battery
condition. Boost is always battery/attachment guarded. `configuration=0` uses the
normal enumeration selection. For another configuration, supply its USB
`bConfigurationValue` and exact `filter_vid`/`filter_pid` before starting. This
selection affects only matching devices. Reserved fields must be zero.

See [session ownership and power](../usb_app_session/README.md).

## Operations and tickets

`submit(session, &request, out_data, size, &ticket)` copies all caller data before
returning. A ticket represents a queued command or transfer. `collect` returns
`ESP_ERR_TIMEOUT` while it is pending, `ESP_ERR_NOT_FOUND` for an invalid/consumed
ticket, or `ESP_OK` after copying the result. **Check `result.error` too**: collection
success does not mean USB success. A completed ticket is consumed only when the
supplied output buffer fits. An undersized buffer returns `ESP_ERR_INVALID_SIZE`,
preserving the ticket and returning result metadata for retry.

| Operation | Request | Result / behavior |
|---|---|---|
| `OPEN` | USB bus `address` from snapshot | `result.device`: session-scoped opaque device ID |
| `CLOSE` | `device` | Rejects in-flight transfers, releases interfaces and closes device |
| `DEVICE_DESCRIPTOR` | `device` | Raw USB device descriptor bytes |
| `CONFIG_DESCRIPTOR` | `device` | Raw active configuration, interfaces, alternate settings and endpoints |
| `CLAIM` | `device`, `interface_number`, `alternate_setting` | Reserves interface/endpoints in the host stack |
| `RELEASE` | `device`, `interface_number` | Requires no in-flight transfers for the device |
| `TRANSFER` | Fields below | Control, bulk, interrupt or isochronous completion |
| `CLEAR_ENDPOINT` | `device`, nonzero `endpoint` | Clears the host-side halt after transfers drain |

Wait for dependent operations to complete before submitting the next one. Parallel
tickets are intended for independent/pipelined transfers, not for relying on command
ordering across reused queue slots. A disappeared device remains an opened handle
until CLOSE or session teardown; reenumeration requires OPEN and a new device ID.

After CLAIM with a non-default alternate setting, send the standard `SET_INTERFACE`
control request for that same claimed setting, as required by the device. To switch
settings, drain transfers, RELEASE, CLAIM the new setting, then SET_INTERFACE.
The raw request is checked against claimed state. Direct `SET_ADDRESS` and
`SET_CONFIGURATION` requests are rejected because they would desynchronize host
ownership; use enumeration configuration selection instead. To recover a device
endpoint stall, issue the USB device `CLEAR_FEATURE(ENDPOINT_HALT)` request as
appropriate, then CLEAR_ENDPOINT for the host side. Merely clearing host state
does not send the device request.

## Transfers

- `transfer_type`: CONTROL, BULK, INTERRUPT or ISOCHRONOUS.
- `endpoint`: full address including IN bit; CONTROL always uses endpoint zero.
- `length`: data bytes, excluding the 8-byte control setup packet.
- `setup[8]`: USB little-endian setup packet for CONTROL, including matching wLength.
  Standard GET_DESCRIPTOR (including string/language descriptors), class requests
  and vendor requests are supported.
- OUT requires `data_length == length`; IN requires no outbound data (`size=0`).
- `timeout_ms`: zero selects 1000 ms, maximum 30000 ms. The worker enforces deadlines
  because this IDF version does not implement `usb_transfer_t.timeout_ms`.
- `flags`: zero normally; `TOS_USB_ZERO_PACKET` only for BULK OUT requiring a ZLP.
- ISO uses `iso_packets` and `iso_lengths[]`, whose sum must equal `length`. IN packet
  lengths must be multiples of endpoint MPS. Results contain per-packet actual
  lengths/status. Returned data preserves requested packet offsets, including gaps;
  provide a buffer of the original requested length, not the sum of actual lengths.

Non-ISO IN storage is rounded to endpoint MPS internally. If a device sends more
than the requested length, the result reports OVERFLOW/INVALID_SIZE instead of
silently reporting truncated data as success. Use packet-aligned reads for streams.
Short packets are reported with their actual lengths. Do not assume every successful
read filled the requested buffer.

Cancellation halts/flushes the endpoint, so other in-flight transfers on that
endpoint can also complete as canceled. Drain their results and clear/recover the
endpoint before reusing it. **EP0 cancellation or timeout aborts the entire session**:
IDF reserves EP0 and exposes no client-side cancel for it. The root port is disabled,
completion events are drained, and buffers are retained until the host releases them.
No pending DMA buffer is freed merely because an app timeout elapsed.

## Bounds, memory and implementation

Snapshot advertises the implementation limits: four opened devices, eight queued/
in-flight/uncollected jobs, 16 KiB of data per job and eight isochronous packets per
job. Interface numbers cover 0–255; endpoint numbers/directions follow USB 2.0.
Hardware USB channel/FIFO limits still apply: opening eight endpoints/periodic
streams may fail before reaching the ticket limit. Hub support is limited to the
host stack configuration shipped in the firmware. A USB transport API does not
supply every USB class driver automatically.

Job/state/copy buffers explicitly use PSRAM. SDK-owned URBs/transfer storage follow
P4 USB-DWC's PSRAM DMA policy. No application callback is installed in the USB stack.
The native backend is in `Drivers/usb_app_host`; `Service/usb_app_session` serializes
its event processing and API operations. See [tests](../../tools/usb_app_host/).
Host tests cover descriptor parsing, short/oversized buffers, MPS padding, outbound
copy lifetime, bulk/ISO transfers, cancellation/deadlines, EP0 abort and teardown.
They do not replace physical enumeration and sustained transfer validation.

## Example app

`tools/app_sdk/usb_probe/app.c` opens a device and displays VID/PID through this API.
Build only the app with `tools/app_sdk/usb_probe/build.sh` (ESP-IDF toolchain on PATH,
`SYSTEM_PYTHON` with PyNaCl). Copy `USBProbe.hb` to `/sdcard/apps/USBProbe.hb`.
Its capability mask is `0x220`, ABI requirement 1.26. Close other USB functions,
open it, disconnect the Mac when prompted and attach a USB device. BACK releases
USB. The example uses the first enumerated address; other apps can use the entire
snapshot and all supported device slots.

ABI 1.27 appends `usb_host->diagnostics(session, buffer, capacity)` to read the
retained failure stage as bounded NUL-terminated text. Existing ABI 1.26 layouts
and calls are unchanged. USBProbe now requires 1.27 and displays this stage above
the error code; charge/boost guard failures remain enforced. The firmware logs
battery validity, ADC, voltage, boost and thermal status for power-check failures.
