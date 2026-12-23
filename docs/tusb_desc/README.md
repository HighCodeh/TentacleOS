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

# TinyUSB Descriptors (runtime USB profiles)

The atomic `busb_hid_is_exposed()` query lets the Companion route owner reject
mux changes while HID is exposed, alongside MSC, voice and USB Host ownership.
This query observes descriptor ownership; it does not acquire a USB session.

The native USB connection defaults to CDC-ACM only. Explicit BadUSB sessions
advertise keyboard/mouse HID + CDC; USB Storage advertises CDC + MSC without
HID. The product string remains Highboy in each profile. Advertising a keyboard,
not the product string, can trigger macOS Keyboard Setup Assistant.

## Overview

- **Location:** `components/Drivers/tusb_desc/`
- **Header:** `include/tusb_desc.h`
- **Dependencies:** `tinyusb`, `esp_tinyusb`, `driver/gpio`
- **USB Port:** High Speed (ESP32-P4)

## USB Descriptors

### Device Descriptor

| Field | Value |
|-------|-------|
| USB Version | 2.0 (`bcdUSB` `0x0200`) |
| Vendor ID | `0xCAFE` |
| Product ID | `0x4004` (CDC), `0x4001` (HID), `0x4002` (optional voice), `0x4005` (Storage), `0x4006` (Authenticator) |
| Device Class | Miscellaneous / Common / IAD (`TUSB_CLASS_MISC`) - required so the host groups the CDC interfaces |
| Configurations | 1 |

### Configuration Descriptor

The configuration is selected by link speed and active profile. CDC alone uses
interfaces 0/1; storage uses CDC 0/1 and MSC 2. HID sessions retain HID 0 and
CDC 1/2. There are two interfaces for CDC and three for HID or storage.
Max power remains 100 mA with remote wakeup.

The CDC bulk (data) endpoint size is speed-dependent: USB requires exactly 512
bytes at High Speed and 64 at Full Speed. The P4 USB is High Speed, but two
descriptor variants are built per mode (HS/FS) and the matching one is served so
`tu_edpt_validate` accepts the config. A wrong size fails `SET_CONFIGURATION`,
which would also take the HID keyboard down.

### Interfaces and Endpoints

| Interface | Number | Endpoint(s) |
|-----------|--------|-------------|
| HID (keyboard + mouse) | 0 | IN `0x81` |
| CDC-ACM comm | 1 | notification IN `0x82` |
| CDC-ACM data | 2 | OUT `0x03`, IN `0x83` |
| MSC (storage profile, CDC moves to 0/1) | 2 | OUT `0x04`, IN `0x84` |

### HID Report Descriptor

Single HID interface with two reports using Report IDs:

| Report ID | Type | Usage |
|-----------|------|-------|
| 1 | Keyboard | Generic Desktop Keyboard |
| 2 | Mouse | Generic Desktop Mouse (buttons + XY + wheel) |

### String Descriptors

| Index | Value |
|-------|-------|
| 0 | Language ID (English US) |
| 1 | Manufacturer: "Highboy" |
| 2 | Product: "Highboy" |
| 3 | Serial: factory MAC, twelve hexadecimal digits |
| 4 | CDC interface: "Highboy Companion" |
| 5 | MSC interface: "Highboy Storage" (only present when MSC is compiled in) |

## API Reference

### `busb_init`
```c
esp_err_t busb_init(void);
```
Initializes the TinyUSB driver with the defined descriptors.
1. Installs the GPIO ISR service (required for ESP32-P4 High Speed USB).
2. Configures device, configuration, and HID report descriptors.
3. Installs the TinyUSB driver on the High Speed port.

Must be called before any HID report transmission. It does **not** touch the
USB-C data mux (see below) - installing the driver and routing the connector are
separate steps. The HID (BadUSB) and CDC (companion) sides share one TinyUSB
install: whichever calls first brings the composite up, later calls are no-ops.

### `busb_set_msc_exposed`
```c
void busb_set_msc_exposed(bool exposed);
```
Advertises (or hides) the mass-storage interface on the composite at runtime.

MSC and HID are off by default, so plain native-USB bring-ups enumerate as CDC only.
`tud_descriptor_configuration_cb` reads `s_msc_exposed` at request time and serves
the 3-interface (MSC) config variant only while the flag is set. Behavior:

- If TinyUSB is not up yet, the call just latches the flag so the first
  enumeration advertises the right layout.
- If it is already up, the device detaches (`tud_disconnect`), waits
  `BUSB_REENUM_DELAY_MS` (100 ms) so the host notices, swaps the advertised
  config, and re-attaches (`tud_connect`) so the host re-reads the descriptor.

**Rationale:** an MSC LUN that is advertised but not backed by an initialized
storage handle crashes the TinyUSB task on the host's first SCSI command. MSC is
therefore exposed only while the SD is actually handed to the host (mass-storage
mode) and hidden again on exit. Only compiled in when `CFG_TUD_MSC` is set; a
no-op otherwise.

## V2.03 USB routing

Descriptors and the native High Speed PHY remain unchanged. GPIO24/25 belong
to the separate J15 debug connector; they are not the muxed native data pair.
J12 routes through U13 (TPG3USB221YP): P4 GPIO19 low selects CP2105, high selects
native P4. C5 GPIO4 owns active-low `/OE`. Boot preloads GPIO19 low and C5 GPIO4
low, preserving CP2105 access without an operational SPI link. P4 also preloads
charger OTG GPIO33 low.

The CP2105 ECI channel carries P4 UART0 (TX38/RX37); SCI carries C5 UART.
Identify channels from USB interface metadata or boot logs, not a fixed OS port
name or discovery order. This does not reinstate a direct P4-to-C5 UART flasher.

`usb_mux_bind_controls()` injects the board interface once before
`usb_mux_init()`. The mux worker and blocking worker API serialize the full
sequence: prepare TinyUSB, confirm `/OE` disabled, wait 100 ms for detach, check
session continuity, select GPIO19, then confirm `/OE` enabled in the same epoch.
Only then does `usb_mux_is_native()` report true; enumeration still requires a
host/cable. That getter also checks current remote validity and epoch.

- `usb_mux_request_native(bool)` is the UI-safe asynchronous API. ESP_OK means
  accepted. `usb_mux_result()` reports NOT_FINISHED, completion or error.
- `usb_mux_set_native(bool)` is the blocking worker API, used by MSC and USB
  voice/session workers. It returns an error if another transition owns the mux.
- Connection settings and mouse screens enqueue changes. The toggle follows
  confirmation, and HID reports require a confirmed native route plus mount.
- Failed/ambiguous switching selects CP2105 and schedules `/OE` restoration.
  The worker retries recovery, including after a late disconnect ACK. A UI
  request for CP2105 is retained even when a transition is busy.
- On C5 restart/loss, the worker returns GPIO19 to CP2105. The C5 boot/lease safe
  state also enables `/OE`; reconnection does not restore native automatically.

Confirmation is bounded to 1200 ms per remote level assignment. The worker
checks recovery every 100 ms when not busy. Failed physical GPIO writes cannot
be guaranteed recovered by software; they remain errors and are retried.
Recovery boot keeps the boot-selected CP2105 route and does not start native USB.

## Device-to-host transition

`busb_host_claim()` drains native USB device callbacks, clears the device VBUS
validity overrides **while its controller clock is still enabled**, then
uninstalls TinyUSB and assigns Host ownership. In the pinned SDK,
`tinyusb_driver_uninstall()` calls `usb_del_phy()`, which gates that clock.
Reading `USB_DWC_HS.gotgctl_reg` afterwards caused a reproduced P4 load-access
fault at `0x50000000` when starting Wardrive after USB Storage. Fresh-boot tests
without a previous native-device session did not exercise this path.

`HB_SANITIZERS=undefined python3 tools/highboy/tests/test_usb_roles.py` checks
100 device/host cycles, rejects controller access with its clock off, and covers
active-session exclusions, callback-drain timeout and failed teardown. Default
sanitizers are ASan plus UBSan where the host runtime supports both.

## Type-C role and power

U2 HUSB320-BA000 has ADDR strapped low through R26 (910 kΩ), selecting the
**seven-bit address `0x21`**. Datasheet Table 11 places R/W in bit 0: `0x42` and
`0x43` are the on-wire write/read address bytes, not ESP-IDF device addresses.
Passing `0x42` to the seven-bit SDK API sends `0x84` and targets the wrong device.
The owner's repeated bus scans confirmed `0x21`. With the corrected app installed,
the reported 2026-11-22 boot passed identity and sink configuration readback and
reported a valid attached source advertising 3 A. Other source/cable scenarios
remain subject to the hardware checks below.

PORT is floating (DRP default), EN_N is grounded, and INT/ID are not routed to
firmware inputs. The `Drivers/husb320` initializer checks DEVICE_TYPE,
sets PORTROLE to sink-only with Try/accessory modes disabled, enables CONTROL1,
and reads both settings back. It runs after I²C initialization even in recovery.
No automatic source/OTG or VBUS discharge command is issued. Charger current
policy remains outside this driver. `husb320_read_source()` reads the advertised
CC current only after checking sink role, enable, attachment, VBUS, orientation,
TYPE and consistent STATUS reads (tables 29–30). The device handle and mutex
live until reboot; retries reuse them. Boot and the USB power worker serialize
initialization. Invalid or incomplete samples never report a high-current source.
Host attachment polling re-reads the complete role/status/type/status sample once
after `ESP_ERR_TIMEOUT`, releasing its mutex and yielding one tick between
attempts. The same two-attempt budget also covers a STATUS change confined to
VBUSOK/VSAFE0V while both samples remain attached, PORTROLE is source, and TYPE
reports the local source state. These independent voltage flags can transition
while the host's boost rises; the final sample must still match in every bit.
No mixed sample is accepted by masking away those flags. It rechecks host
ownership after acquiring the mutex. Role loss, NACK, attachment/orientation
changes, other inconsistent samples, or a second failed sample remain failures;
a consistently observed detach returns detached. No register writes or previously successful sample are replayed
to manufacture a valid result. Ethernet sharing samples attachment every 50 ms
instead of once per packet-loop iteration; a due check must succeed before more
packets are forwarded. Per-lock/per-transfer timeouts remain 15 ms.
A failed initialization preserves its actual error for later reads; failed samples
include the last accessed register, rather than replacing every error with
`ESP_ERR_INVALID_STATE`. The register identifies the last transaction, not an
electrical diagnosis or proof of a damaged chip.

`husb320_host_diagnostic_get()` retains the most recent failed or retried host
poll, with sequence, time since boot, attempt count, and first/final results.
Each sample includes the exact role/status/type/status bytes, validity mask and
failing register. I2C failures (including `ESP_ERR_INVALID_RESPONSE` from a NACK)
are distinguished from a role or STATUS mismatch. Normal successful polling and
role cleanup preserve this record; its explicit timestamp can belong to an
earlier session. `uhf status` exposes it as `USB_CC` lines, and the UHF error detail
uses the final reason and raw validity data. This instrumentation does not prove
which branch caused the earlier uninstrumented UHF attachment failure.
See [automatic USB input policy](../power_manager/README.md#usb-input-budget-on-v203)
for polling, fallback, charging limits and test scope.

Register definitions and enable behavior follow the manufacturer's
[HUSB320 datasheet, tables 21 and 23](https://en.hynetek.com/uploadfiles/site/219/news/cd136f46-0b6d-43db-81da-3750dd522663.pdf).
Initialization failures are recorded in the boot report; USB attachment is not
claimed working in that case. A role change may cause a brief detach at startup.
Before firmware runs, the hardware strap still determines the role: guaranteed
sink-only operation in ROM/power-off requires a hardware PORT strap change, not
an application patch. Validate both cable orientations, cold boot, recovery,
P4/C5 resets, J15, UART/native enumeration and shutdown with/without VBUS on V2.03.

`tools/board_control/test_consumers.py` exercises the production mux and HUSB320
code with fault injection, including GPIO failure, lost/late acknowledgement,
reboot during detach, readback mismatch and every I²C transaction failure. The
HUSB320 mock checks on-wire address bytes independently of the driver constant
and rejects the former `0x42` seven-bit configuration with NACK.
Host-read tests inject a timeout at each register, persistent timeouts, mutex
contention, detach and role loss during recovery, and non-timeout failures.

## TinyUSB Callbacks

The component implements the required TinyUSB callbacks to serve descriptors to the USB host:

| Callback | Purpose |
|----------|---------|
| `tud_descriptor_device_cb` | Returns the composite device descriptor |
| `tud_descriptor_configuration_cb` | Returns the configuration descriptor, selecting the variant by link speed (HS/FS) and whether MSC is currently exposed |
| `tud_descriptor_string_cb` | Returns string descriptors (manufacturer, product, serial, CDC, MSC) |
| `tud_hid_descriptor_report_cb` | Returns the HID report descriptor |
| `tud_hid_get_report_cb` | Handles GET_REPORT requests (stub) |
| `tud_hid_set_report_cb` | Handles SET_REPORT requests (stub) |

CDC-ACM callbacks are registered by `host_link_cdc.c`. MSC sector callbacks
are implemented directly in `storage_vfs/usb_msc.c`; the inquiry response here
uses Highboy branding. The esp_tinyusb storage wrapper is not instantiated.

## Highboy USB identity

Native P4 USB uses Highboy as manufacturer and product in HID/CDC, storage and
optional voice modes. MSC SCSI INQUIRY reports vendor `Highboy`, product
`Highboy Storage` and revision `1.0`, with fixed-width space padding. The native TinyUSB
`inquiry2` callback supplies this identity before the library's legacy inquiry
fallback. Managed sources are untouched; VID and serial stay stable, while
profile PIDs distinguish interface layouts.

The mounted volume label belongs to the card filesystem and is preserved. The
CP2105 UART bridge and ROM download interfaces have independent descriptors;
the P4 application cannot rename those through its native TinyUSB descriptors.
Reconnect native USB after updating so the host can enumerate the new strings.

## USB Storage descriptor review

USB dependencies now use compatible ranges (`esp_tinyusb ^2.4.0`,
`tinyusb ^0.21.0`); the Component Manager resolved 2.4.0 and 0.21.0~2 during
validation. `idf.py update-dependencies` refreshes an existing local lockfile.

Storage has PID `0x4005`, separate from CDC `0x4004`, HID/CDC `0x4001`,
optional voice `0x4002` and Authenticator `0x4006`, so host descriptor caches
do not mix the layouts. [Companion clients](../host_link/app-guide.md#11-usb-cdc-acm)
exclude Storage because its CDC port only carries logs. Manufacturer/product
remain Highboy. The serial is the factory MAC rendered as twelve hexadecimal
digits. A device qualifier is supplied explicitly, and Other Speed Configuration
uses the active interface layout with opposite-speed bulk packet sizes and
descriptor type 7. Full-speed bulk endpoints use 64 bytes; high-speed uses 512.

## Explicit HID sessions

`busb_set_hid_exposed(bool)` selects HID + CDC with a detach/reconnect when
TinyUSB is installed. Enabling HID is rejected during storage or voice mode.
Storage entry clears HID selection; storage exit returns to CDC only.
`bad_usb_init()` enables HID and acquires its resource. UI scripts, host scripts,
console commands and the mouse screen release it on completion/exit via
`bad_usb_deinit()`, which hides HID without uninstalling the shared TinyUSB driver.
The mouse screen currently uses the combined keyboard/mouse HID profile too.
The optional voice build retains its existing HID/CDC/audio layout.

CDC and storage use new PIDs so hosts do not reuse the old keyboard-containing
layouts. The descriptor test checks HID absence in both profiles, FS/HS endpoint
sizes, Other Speed descriptors and identity. Hardware validation requires a
reflash and reconnect, then entry/exit of storage and explicit HID sessions.

## Explicit Ethernet host ownership

The [Ethernet sharing service](../ethernet_share/README.md) exclusively claims the
native PHY before changing the mux. It bypasses TinyUSB device initialization for
that route. Device requests are rejected while host owns the PHY. Idle TinyUSB installations
are now fully uninstalled during host claim; previous use does not require reboot.
The role mutex covers installation, descriptor exposure, I/O leases and teardown.
CDC TX/watchdog and storage-log writes use nonblocking device leases, so they cannot
access FIFOs while the USB task/PHY is being removed. CDC transport cleanup runs
after the USB task is stopped, invalidates the session, waits for its watchdog to
exit, deinitializes ACM and resets its init state. Device use reinstalls on demand.
The MSC callback barrier is serialized with role changes and has a bounded timeout.
Active HID/MSC/audio exposure blocks host claim until its normal stop hook finishes.
Uninstall failures retain an isolated error state; only confirmed teardown releases
the PHY. The explicit HS device VBUS/session overrides are cleared for host use.

`tools/highboy/tests/test_usb_roles.py` tests production arbitration with SDK fakes:
100 role cycles, active consumers, I/O contention, callback timeout, cleanup retry
and partial-uninstall isolation. `tools/highboy/tests/test_usb_cdc_lifecycle.py` additionally exercises 100 CDC
init/cleanup cycles, callback registration and allocation-failure retries.
Descriptor and MSC host tests cover their respective contracts. These are not physical cable/enumeration or sustained-transfer tests. HUSB320 remains sink-only at
boot; only this session may disable it, select source/default Rp, read back and
re-enable detection. Failure retains host ownership until sink restoration.

## Authenticator profile

The explicit [Authentication](../authenticator/README.md) worker owns a FIDO
IN/OUT HID + CDC profile (`CAFE:4006`, reports 64 bytes, no report ID). It excludes
keyboard/mouse, MSC, voice and USB Host ownership. FS, HS and Other Speed arrays
include the extra OUT endpoint. The 8-report PSRAM ring copies callback payloads,
latches overflow and is detached under its critical section before wipe/free;
callbacks arriving after retirement cannot reuse it. Close is idempotent and a
failed role lock retains the profile/ring. USB Companion cannot start this profile
because re-enumeration would destroy its controlling connection; the shared
handler returns unsupported before touching hardware.

Opening an installed profile disconnects and drains admitted USB callbacks before
publishing its queue and recording the mount generation. The production
`tud_mount_cb()` forwards SET_CONFIGURATION completion to `busb_device_mounted()`
as well as notifying power management. Connection status requires a mount newer
than the profile's opening and the current TinyUSB mounted state. TinyUSB soft
disconnect does not clear its old configuration immediately; trusting that stale
flag made the next bus reset look like an unplug and closed a reopened vault.
Drain failure frees only the new queue and restores the previous profile.

`test_usb_descriptors.py` exercises actual descriptor/queue functions and power
callbacks, stale mounted state across repeated starts, a delayed old mount,
fresh configuration, suspend/resume/unmount and drain failure. It fails with the
previous connection predicate. The first physical macOS registration and both
login modes passed on 2026-12-20; the warm-reentry correction still needs flashing
and repetition on the device. See [hardware evidence](../authenticator/README.md#physical-validation-2026-12-20).
