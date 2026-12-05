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

# ScreenView

Mac window mirroring to the High Boy over the authenticated Companion BLE relay.
The signed SD app requires runtime ABI **1.30** and the `UI | HOSTLINK` capabilities
(`0x60`). It displays one selected Mac window with pause, zoom and pan. It does
not create a macOS virtual extended desktop or carry audio. Physical BLE transfers
of synthetic frames and one real Mac-window frame have reached the app's display
acknowledgement. Sustained real-window sharing remains pending; no frame rate is claimed.

## Install and start

Use macOS 14 or newer, Bluetooth enabled, and Xcode Command Line Tools providing
`xcrun swiftc`. From the repository root, prepare a Python environment:

```sh
python3 -m venv .venv-screenview
. .venv-screenview/bin/activate
python -m pip install -r tools/host_link/screen_view_requirements.txt
python tools/host_link/screen_view.py --build-helper
```

The helper is built from [screen_capture.swift](../../tools/host_link/screen_capture.swift)
and cached under `~/Library/Caches/HighBoyScreenView/`. Source changes trigger a
rebuild. Allow Screen Recording for the launching terminal/helper in **System
Settings → Privacy & Security**, and Bluetooth access if macOS requests it. Reopen
the launching application after changing permissions if capture remains blocked.
The standalone helper initializes AppKit on the main actor before using
ScreenCaptureKit. Window listing alone does not initialize its display-server
connection: without that bootstrap, constructing `SCContentFilter` aborted with
`CGS_REQUIRE_INIT` on the test Mac. Blocking command reads remain off the main actor.
See Apple's [NSApplication initialization](https://developer.apple.com/documentation/appkit/nsapplication).

1. Install the trusted, signed `ScreenView.hb` in `/sdcard/apps/ScreenView.hb` using
   the [application installation workflow](../app_sdk/README.md#7-install-run-manage).
   For a local build, load the pinned RISC-V toolchain and run
   `bash tools/app_sdk/screenview/build.sh` from the repository root. This app cannot
   run on ABI 1.29 or earlier because its callback teardown needs the 1.30 guarantee.
2. Approve ScreenView's UI and Host Link capabilities once through the device's
   Apps launcher or the existing authenticated Companion approval workflow. If
   this starts the app, exit with BACK before the next step.
3. Open **Bluetooth → Companion** on the High Boy. This starts the BLE service;
   opening ScreenView alone does not start advertising. Close other Companion
   clients and leave BLE scan, MeshCore and Meshtastic BLE modes stopped while
   using this connection.
4. Start the Mac sender and select a window from its interactive list:

   ```sh
   python tools/host_link/screen_view.py
   ```

The sender authenticates, checks `APP_LIST` for the installed app and its existing
grants, then sends `APP_START` if needed. The authenticated Companion connection
continues while ScreenView owns the display. The sender never sends `APP_GRANT`
or silently changes app permissions.

Use the same 32-byte PSK as the paired High Boy. The sender accepts a file containing
64 hexadecimal digits with `--psk-file /path/to/key`, or `HB_PSK`. Without those it
checks the repository's existing `.highboy-pc-monitor.psk`, then prompts without
echoing the key in an interactive terminal. Do not paste the key into a command
argument or publish it with recordings. Authentication and replay protection use
the existing [Host Link security protocol](../host_link/protocol.md); they are not
a separate ScreenView payload-encryption layer.

To list windows without connecting, use `--list-windows`. For scripted use, pass
the exact numeric window ID with `--window ID`. If multiple High Boys advertise,
select the exact BLE name or address with `--device NAME_OR_ADDRESS`. A window
closing or losing capture permission stops the sender; it does not switch to a
different window or capture the whole desktop.

`--quality normal` sends 160×96 pixels, scaled to the viewer; `--quality high`
sends 320×192 and can take longer. `--interval` is a delay after a completed
transfer or keepalive, not an FPS setting. `--frames 1` is useful for acceptance:
the sender exits only after a frame's display acknowledgement, not merely its
COMMIT. An unchanged window does not produce additional commits, so a larger
frame limit can keep waiting until the image changes.

Press Ctrl-C on the Mac to stop capture and close BLE. BACK closes the app's menu
first if it is open; BACK from the viewer exits the app. After
a disconnect, reopen Bluetooth → Companion and rerun the sender; it establishes
fresh authentication and starts with a keyframe. The last received image may stay
visible as STALE or PAUSED / WAIT until the app exits.

## Version 1 wire contract

App-owned Host Link category `0x7D`, operations 0..4, available only while
ScreenView.hb runs. Existing PSK/MAC/replay protection applies. One request at a
time; every request starts with a nonzero u32 token, and every successful response
echoes it. All multibyte values are little-endian. No frame writes to the SD card.

Pixels are RGB332 (RRRGGGBB). Source sizes are exactly 160x96 or 320x192.
The app rotates the complete 320x240 logical canvas to the physical 240x320 panel.
The image occupies logical (0,24,320,192), with a compact header and footer.

| Op | Request after token | Purpose |
| --- | --- | --- |
| 0 INFO | empty | Status and latest local controls; acts as keepalive |
| 1 BEGIN | frame_id:u32, base_id:u32, width:u16, height:u16 | Start latest frame; base=0 clears candidate (keyframe); otherwise must equal committed frame and dimensions |
| 2 TILE | frame_id:u32,x:u16,y:u16,w:u16,h:u16,codec:u8,reserved:3 zeros,data | Patch <=32x16 pixels; dimensions nonzero and contained in frame; codec0 raw or codec1 RLE |
| 3 COMMIT | frame_id:u32,crc32:u32 | Check CRC32/ISO-HDLC over entire candidate then atomically publish |
| 4 ABORT | frame_id:u32 | Discard matching uncommitted frame |

BEGIN IDs must be nonzero and differ from committed ID; a new BEGIN replaces any
unfinished candidate. Delta BEGIN copies committed pixels before patches.
Frames become visible only after a successful COMMIT. Invalid lengths, dimensions,
reserved bits, codec, base/id, RLE expansion or CRC are rejected; never publish partial pixels.

RLE is PackBits-like: control byte 0..127 means control+1 literal bytes;
128..255 means (control&127)+1 repeats of the following byte. A TILE must consume
all input and expand to exactly w*h pixels, without exceeding either bound.
The client picks raw if RLE is not smaller. Changed tiles only; keyframe on first
connection, dimension/control change or base mismatch. Skip identical frames.

All successful responses are exactly 28 bytes, struct `<IBBBBhhIIII>`:
request token:u32, version:u8=1, paused:u8, zoom_index:u8 (0,1,2 =>1x,2x,4x),
reserved:u8=0, pan_x:i16, pan_y:i16 (-1000..1000), committed_id:u32,
assembling_id:u32 (0=none), controls_revision:u32, rendered_id:u32.
Normal Host Link status codes apply; BUSY is retryable with a new authenticated
counter and fresh request token; never reuse an old authenticated wire frame.
Client must match response category, operation and token before accepting it.

`committed_id` acknowledges a complete, CRC-checked frame in memory. `rendered_id`
acknowledges the app loop's successful `canvas_blit`; the sender waits for that
separate acknowledgement before reporting a frame as displayed. It is not a
measurement of panel scanout or visual latency.

A local pause, zoom or pan change can invalidate a candidate between tiles.
When BUSY or INVALID arrives without a ScreenView acknowledgement, the sender
queries INFO. Changed controls discard the pending candidate and delta base;
resume uses a keyframe within the same authenticated session. An unchanged
control state does not turn a persistent error into success: retries are bounded.

## Controls and lifecycle

Landscape viewer follows the selected theme. BACK closes the menu or exits from
the viewer; OK opens a small menu (Pause/Resume, Zoom 1x/2x/4x, Fit/reset).
Arrows pan when zoomed and navigate the menu.
Controls use absolute zoom/pan and a revision counter, so dropped responses cannot
lose input actions. Paused frames remain visible and clearly marked PAUSED.
Loss of current authenticated stream/keepalive must visibly become WAIT/STALE;
never claim an old frame is live. Frame buffers and handler lifetime are bounded.
Callback receives/validates only; app loop owns display calls. Unregister and drain
callbacks before freeing the arena. All exit and partial-initialization paths release
canvas/handler ownership. Default source is 160x96; 320x192 is an explicit quality option.

Mac selects one window, asks for macOS screen recording permission, then captures
only that window with ScreenCaptureKit. No uploads or external server; pixels go
to the selected authenticated High Boy. At most one captured frame is pending.
Capture happens after transfer so slow Bluetooth does not accumulate old frames.

## Validation and remaining hardware acceptance

Host checks exercise the production codec and renderer, sender request matching,
CRC/keyframe/delta handling, pause and zoom during a transfer, grant checks,
display acknowledgement, and cleanup. The dispatcher tests exercise concurrent
callback/unregister and app ownership. UI lifetime tests inject preemption while
the app waits for the UI lock and verify that an old session cannot draw over a
replacement screen or clear its input handler. GATT regressions check the C5's
six-byte MAC API, initialization failure handling and console relay initialization
before BLE start. Run from the repository root:

```sh
python3 tools/app_sdk/screenview/test.py
python3 tools/host_link/test_screen_view.py
python3 tools/host_link/test_dispatch_lifetime.py
python3 tools/app_sdk/test_ui_lifetime.py
python3 tools/host_link/test_gatt_mac.py
SCREENVIEW_TEST_SWIFT=1 python3 tools/host_link/test_screen_view.py
```

The app tests additionally require Clang and Pillow. Swift synthetic tests require
macOS and the compiler; they do not capture a real window. Generated previews are
simulations of the production drawing code. See the app's
[validation record](../../tools/app_sdk/screenview/validation.json) for the signed
artifact and checks; none of these host results measures BLE throughput.

Physical checkpoint, 2026-12-03: runtime `a31babb0` was flashed and verified in
OTA1. ScreenView installation and readback passed over authenticated Companion
BLE. Six synthetic frames using the earlier app `eb3afa0a` reached their
`rendered_id` acknowledgement. Observed transfer times were:

| Source size | First full frame | Subsequent 16×16 update | Next 16×16 update |
| --- | ---: | ---: | ---: |
| 160×96 (normal) | 2.516 s | 0.539 s | 0.510 s |
| 320×192 (high) | 8.837 s | 0.479 s | 0.569 s |

These are six individual synthetic transfers in that session, not a sustained
video benchmark or a measured frame rate. A small delta costs much less than a
changing full window. The acknowledgement records a successful canvas call; it
does not independently verify the optical result on the panel.

The native LVGL `screenshot -r` command captures the canvas's underlying black
LVGL screen, not the pixels written directly to the LCD. It can also invalidate
that backing screen and briefly blank the visible canvas. Do not use its black
output as evidence that BLE frames failed or as a physical ScreenView capture.
The revised app adds bounded periodic repaint and exits on display-resource loss.

The revised `ScreenView.hb` (`170f3255`, 30,932 bytes) was copied to the SD card,
read back byte-for-byte, signature-verified and retested over BLE. Final P4 runtime
`cc344138` (4,528,480 bytes, ABI 1.30) was written and verified in OTA0, retaining
`a31babb0` in OTA1. Its console `hostlink ble on` initialized the worker and relay,
and C5 SPI ping passed after boot. Physical input injection confirmed pause,
resume, zoom 2x, pan right, fit, BACK exit and a fresh viewer restart over the
same authenticated BLE session. Host-side UI preemption and callback-lifetime
regressions passed; no physical panel screenshot is claimed.

The C5 MAC correction compiled as image `d184ecd0`, but download-mode entry
failed before any flash write. It was **not installed**: the working C5 remains
`58defd3f` (ELF `8830dd25`). Its MAC buffer overflow is a separate prepared fix;
resolving the C5 bootloader/update path is still required to deploy it.

After the user enabled Terminal's
Screen Recording permission, window enumeration and BLE authentication succeeded.
The first capture then aborted in `SCContentFilter` with `CGS_REQUIRE_INIT`.
The Mac helper now initializes AppKit before capture; it compiled and passed its
synthetic pixel check. A real-window retry in the authorized Terminal then passed:
one 160×96 frame was captured, committed and acknowledged by the app's display
path. This is separate from the earlier synthetic color tests and does not prove
sustained streaming or optical image quality. Record the selected window's optical
appearance and changing-content timings separately. Remaining checks include
sustained real-window sharing and disconnect/stale behavior under normal use.
