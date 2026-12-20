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

# BadUSB command reference (host link)

Byte-level contract for the **BadUSB category** (`category = 0x0C`,
`SPI_CAT_BADUSB`). P4-native (USB-HID in the TinyUSB composite), handled on the
P4, never relayed to the C5. Read [`app-guide.md`](./app-guide.md) first.
Responses are `[status u8]`.

Native navigation and the embedded WebUI group these controls under
**HID → BadUSB**. HID is a presentation category; it introduces no new wire
category or operation. Existing BLE/USB adapters continue using `0x0C` and the
same payloads. The WebUI retains its `usb` parent route and uses `badusb` for the
child; its parent return retires pending child-view responses. External Companion
clients must mirror this grouping in their own navigation; their UI is not
implemented by this repository's embedded WebUI.

| op | name | request | response |
|----|------|---------|----------|
| `0x10` | `BADUSB_RUN` | `[target u8]? path` (optional transport byte, then the Ducky script path) | none (`BUSY` if a run is already in progress) |
| `0x11` | `BADUSB_ABORT` | none | none |
| `0x12` | `BADUSB_STATUS` | none | `[running u8]` (`1` running, `0` idle) |
| `0x13` | `BADUSB_RUN_CONFIGURED` | `[target u8][layout u8]path` | none |

`BADUSB_RUN` spawns the run on its own task (core RADIO): it waits for the target
host to connect, then executes the Ducky script (US layout for the legacy `RUN`). A `path` starting
with `/assets/` runs a bundled script from flash; a `/sdcard/` path is read from the
SD card. Only one run at a time (`BUSY` otherwise); `BADUSB_ABORT` requests a
stop, `BADUSB_STATUS` polls whether a run is still active.

**Transport (optional leading byte):** the request may begin with a single
target byte — `0x00` = USB HID (TinyUSB composite), `0x01` = Bluetooth HID (HOGP
on the C5) — followed by the path. The byte is optional and backward-compatible:
real paths always start with `/` (`0x2F`), so a payload that begins with the raw
path (no target byte) is run over USB, exactly as before. Over Bluetooth the run
waits for a host to pair before typing.

`RUN_CONFIGURED` requires both option bytes: target 0=USB, 1=BLE; layout
0=US, 1=BR (ABNT2). The WebUI sends the selected layout with each run.
Options cannot change an active run. No new persistent preference is written.
Unknown layouts/transports, embedded NUL and oversized paths are rejected.
`tools/host_link/test_badusb_options.py` exercises admission, busy ownership and
task-creation failure with ASan/UBSan; it does not emit HID reports.

Source of truth: `spi_protocol.h`, P4 `Service/host_link/host_link_badusb.c`
(driving `bad_usb` + `ducky_parser`).

## Companion cancellation

Session teardown requests cancellation before releasing local UI control and waits
for the HID worker to deinitialize. A per-worker abort callback remains active
through parser startup, long DELAY commands and individual STRING characters.
Bluetooth HID is rejected while Bluetooth carries the Companion itself.
BADUSB_STATUS retains the initial busy byte and, when the response buffer permits,
adds `[last_error u32 LE][aborted u8]` (six bytes total). A successful RUN response
means the worker was started, not that a script finished successfully.

`python3 tools/host_link/test_ducky_cancel.py` tests the production parser/layout
code with mocked HID and time: pre-start cancellation, long delays, US/ABNT2
strings and callback cleanup. It does not send keystrokes to a physical host.

## Browser script review

The BadUSB page shares the device file picker for microSD and built-in scripts
(`/assets/storage/bad_usb_scripts`). Review reads at most the first 64 KiB and
displays text literally, with an explicit partial-preview notice for larger
files. Cancel waits for the pending file read to finish before leaving the
modal. Review performs no HID commands and does not edit the file. Run uses the
selected path and output transport after confirmation; a preview does not freeze
the file contents for later execution. Lua/JavaScript remain in Scripts.

## Interactive HID service

The native adapter also accepts `0x14 MOUSE_START` with one transport byte
(0 USB, 1 BLE), `0x15 MOUSE_INPUT` with `[action,x,y,reserved]`, and `0x16
MOUSE_STATUS` with no payload. Mouse status is one byte: 0 idle, 1 waiting/stopping,
2 ready, 3 a DuckyScript owns HID. Stop uses `0x11`; the six-byte `0x12` status
continues to expose errors and cancellation.

`0x17 KEY_INPUT` accepts exactly `[keycode,modifiers]` on the same interactive
session. Keycode is zero (modifier-only/release) or 0x04..0x73; modifiers are the
standard eight HID modifier bits. The worker sends a press-and-release via the
native HID HAL. Keyboard and mouse share one bounded pending report; competing
input returns BUSY instead of overwriting a key. No scripts are executed by this
operation. A successful enqueue is not an acknowledgement from the paired host.

Input action 1 moves signed x/y (-127..127); action 2 clicks the button mask in x
(bits 0..2); action 3 scrolls signed x. Reserved and unused y must be zero.
Clicks are press-and-release, never persistent button holds. One atomic pending
report is bounded without a dynamic queue; a second report returns BUSY instead
of replacing a click. Input is refused before connection and during teardown.
The worker stops after 60 seconds without input once connected, releases buttons
and uses the existing HID teardown. Companion session retirement requests stop.
The WebUI opens an exclusive mouse panel from BadUSB using the selected output.
Bluetooth also exposes mouse and keyboard with BLE selected. The keyboard has
US-layout letter/number/edit/navigation/symbol keys and explicit Ctrl, Shift,
Alt/Option and GUI/Command toggles. Its lifecycle is shared with the mouse dialog,
including focus-loss stop. It does not capture arbitrary browser keystrokes.
Controls stay disabled until HID is ready. Close, Escape, focus loss and hidden
tabs request stop and poll until teardown completes; a failed stop remains
visible and retryable. Disconnect retires the panel and relies on native session
cleanup. Physical USB/BLE validation remains pending.

The HID worker selects the native USB route after initialization, and restores
the previous route after HID deinitialization. An existing native route is kept;
BLE runs do not change the USB route. Routing/initialization failure does not
execute input. Cleanup retains ownership until the previous route is restored.

The admission/worker host fixture covers report bounds, one-slot ownership,
waiting/ready status, stop rejection, idle expiry and button release. HID callbacks
and clocks are mocked; no physical pointer is moved by these tests.
