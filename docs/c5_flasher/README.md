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

# C5 Flasher — V2.03

The P4 updates the running C5 through SPI OTA. `c5_flasher_update()` accepts
only `SPI_OTA_TRANSPORT_SPI`; other transports return `ESP_ERR_NOT_SUPPORTED`
before opening the image or sending commands. Images may be streamed from
`/sdcard/c5/TentacleOS_C5.bin` or supplied in memory. Existing SPI OTA framing,
status, progress and inactive-slot handling remain unchanged.

SD-image updates hold a `vfs_sdcard_try_acquire()` lease through file close,
preventing eject/remount while the image is being streamed. Both seeks and the
positive 32-bit size are checked before OTA BEGIN. Progress is reset after
maintenance admission, including failed preflight. The read buffer is one
240-byte SPI payload, allocated explicitly in PSRAM with no internal fallback;
caller-provided images need no read buffer or SD lease. Every failure releases
the file, buffer and lease. This protects mount lifetime, not concurrent writes
to the same filename: callers must retain exclusive update ownership.
`python3 tools/host_link/test_c5_update_storage.py` executes the production update
function with fake SPI/filesystem and ASan/UBSan, covering denied leases, open,
seek/size/allocation failures, short reads and successful SD/memory transfers.
It does not establish flash or card behavior on hardware.


`c5_flasher_init()` needs no UART setup. `c5_flasher_release_uart()` is a
compatibility no-op. The two chips connect to separate CP2105 channels;
there is no direct P4-C5 UART. `c5_flasher_rom_flash()` returns
`ESP_ERR_NOT_SUPPORTED`; `c5_passthrough_run()` logs the missing connection
and returns without stopping the console or reconfiguring UART pins.

## Asynchronous local-update executor

`c5_update_start()` admits one service-owned SD update and returns a generation;
`c5_update_get()` provides a synchronized state/result snapshot retained after
task exit. Duplicate starts are rejected while starting, streaming or releasing
resources. Checked task creation uses an internal 8 KiB stack and the service
priority/radio core from `sys_prio.h`; the underlying SD payload stays in PSRAM.
The worker acquires the no-sleep lease before initializing or updating C5.
A failed lease release is retried without re-running the update, with one warning
and a visible RELEASING state. No screen pointer or LVGL callback is retained.
COMPLETE means the C5 receiver accepted the image and requested reboot, not that
the new application has passed boot validation.

The native Update C5 menu and Companion action 8 use this executor. The browser
confirms the source and connection loss, arms a one-shot request, then closes
Companion; only successful session cleanup permits the P4 screen handoff.
The screen checks all required widgets and its polling timer before starting
an update. It polls the retained service snapshot rather than accepting worker
callbacks. BACK and programmatic navigation release the screen timer; they do
not abort flash. Reentry displays the current operation or last result.
The screen distinguishes preparation, transfer, image verification and lease
release, and reports errors by name/code. A 100% transfer is not boot validation.
The native action requires confirmation; the browser-confirmed handoff does
not ask twice. No automatic update retry is performed.

`tools/host_link/test_c5_update_service.py` runs production service code under
ASan/UBSan with fake tasks/power/updater, covering admission, task and power
failures, retained results and cleanup retries. The session supervisor fixture
covers action 8 cleanup, expiration, cancellation and one-shot delivery; 30
browser status/restart tests pass including the SD update confirmation.
`tools/host_link/test_c5_update_ui.py` exercises the production input/close
handlers under ASan/UBSan: confirmation, Back cancellation, worker survival
across close/reentry, stale deletion events and failed start. `tools/host_link/test_c5_update_ui_alloc.py` injects each screen/widget/event/timer
creation failure into the production builder with a fake object tree at 240x320
and 320x240. It checks cleanup, delayed return and retry without starting the
updater. Event registration, header and footer are checked as well as content.
This is not an LVGL renderer or real heap test; layout and physical acceptance
remain outstanding. Progress counters use C11 atomics
for cross-task reads; displayed percentage is bounded, not a boot-success flag.

## Console download modes

- `c5 boot` or `c5 boot spi`: request ROM download over SPI; requires a running C5 application.
- `c5 boot physical` (also `c5 download physical`): assert C5 GPIO28 through
  P4 GPIO1/T14, wait 10 ms, then pulse C5 EN through P4 GPIO0/T13 for 20 ms.
  This works with a blank C5 and sends no SPI command to it. Transistor controls
  are inverted: high on the P4 asserts the corresponding C5 signal low.

Physical download first obtains the bridge recovery exclusion, drains in-flight
transactions and callbacks, and invalidates the session. It then suspends SPI and
latches automatic recovery off. OTA/maintenance conflicts, non-idle CS and drain
failures reject the operation before GPIO changes. The existing recovery gate
requires at least ten seconds after P4 startup or maintenance completion and
rejects shutdown or an already disabled recovery state.

BOOT stays asserted during external programming. Use the C5 CP2105 port to flash,
then power-cycle the whole board to release BOOT and resume SPI. GPIO errors are
reported, with reset/boot release attempted; the bridge stays suspended even on
failure until P4 restart. ESP_OK confirms the GPIO sequence, not a ROM handshake;
the external programmer must confirm connection to the C5.

The strap/reset procedure follows Espressif's
[boot mode selection](https://docs.espressif.com/projects/esptool/en/latest/esp32c5/advanced-topics/boot-mode-selection.html).
Physical timing and first-flash acceptance still require testing on V2.03 hardware.
App-only update guards remain documented in [High Boy](../highboy/README.md).

## Automatic-reset exclusion on V2.03

SPI OTA and explicit reboot hold the bridge maintenance guard. Preflight errors
release it; definitive OTA DONE/ERROR also releases it with a boot grace period.
An uncertain OTA outcome disables automatic physical recovery until P4 restarts.
ROM-download requests do the same even if the acknowledgement times out, so the
supervisor cannot reset a deliberately selected loader during CP2105 programming.
See [bridge manager](../bridge_manager/README.md) for the complete exclusion contract.
