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

# System command reference (host link)

Quartermaster control/status operations `0x8B`/`0x8C` are documented in
[quartermaster-commands.md](quartermaster-commands.md).

Byte-level contract for the **System category** (`category = 0x00`,
`SPI_CAT_SYSTEM`): housekeeping, device state, settings, file transfer, the data
pipe, and C5 firmware update. Companion to [`wifi-commands.md`](./wifi-commands.md)
and [`bluetooth-commands.md`](./bluetooth-commands.md); read
[`app-guide.md`](./app-guide.md) first.

All multi-byte integers are **little-endian**; wire structs are packed unless
noted. Every command is a `CMD` frame with `category = 0x00` and the `op` below;
every response is a `RESP` whose payload is `[status u8][data...]`.

System ops split three ways by where they run:
- **C5-relayed** - forwarded to the C5 coprocessor (ping, status, version, reboot,
  info, OTA, the data pipe).
- **P4-local** - handled on the P4, never relayed (file ops, device state,
  settings, console exec). These are documented in [`app-guide.md`](./app-guide.md)
  §9-§10; summarized here so the whole `0x00` id space is in one place.
- **Internal (not for the app)** - P4<->C5 management the companion app should not
  send (`LOG`, `STREAM`, `POWER_STATE`, `ENTER_DOWNLOAD`, `PROTO_VERSION`).

---

## 1. Housekeeping (C5-relayed)

| op | name | request | response |
|----|------|---------|----------|
| `0x01` | `SYSTEM_PING` | none | none (status OK = C5 alive) |
| `0x02` | `SYSTEM_STATUS` | none | `spi_system_status_t` (§4) |
| `0x03` | `SYSTEM_REBOOT` | none | none (reboots the **C5** coprocessor, not the P4) |
| `0x04` | `SYSTEM_VERSION` | none | C5 firmware version string (UTF-8, not NUL-padded) |
| `0x0C` | `SYSTEM_INFO` | none | `spi_sys_info_t` (§4) - C5 chip model/rev/MAC/free heap |
| `0x05` | `SYSTEM_DATA` | `[index u16]` | list row (see §2) |

`SYSTEM_VERSION` returns the C5 version; the P4 version comes in the device-state
frame (`0x46`). For a device-wide reboot, drive it via `CONSOLE_EXEC` (there is no
P4 reboot op in this category).

## 2. Data pipe (`SYSTEM_DATA`, `0x05`)

The generic list-result channel used by scans and other list-producing commands
across every category. Request `[index u16]`:

- `index = 0xFFFF` (`SPI_DATA_INDEX_COUNT`) -> `RESP` data `[count u16]`.
- `index = 0 .. count-1` -> `RESP` data = one fixed-size record; the record layout
  is defined by whichever command populated the pipe (see that command's doc).
- `index = 0xEEEE` (`SPI_DATA_INDEX_STATS`) -> command-specific stats blob.
- `index = 0xDDDD` (`SPI_DATA_INDEX_DEAUTH_COUNT`) -> deauth counter (u32).

The pipe holds the most recent list; read it before starting another
list-producing command.

---

## 3. Device state, settings, files, console (P4-local)

Fully specified in [`app-guide.md`](./app-guide.md) §9 (files) and §10 (device
state, settings, console exec). IDs, for the shared id space:

| op | name | summary |
|----|------|---------|
| `0x46` | `SYSTEM_DEVICE_STATE` | `[battery_pct u8][charging u8][app_connected u8][p4_len u8][p4_ver][c5_len u8][c5_ver]` |
| `0x47` | `SYSTEM_CONSOLE_EXEC` | run a raw console line; stdout returns as `LOG` frames (gated by the console-exec toggle) |
| `0x48` | `SYSTEM_GET_SETTINGS` | `[console_exec u8][log_over_ble u8]` |
| `0x49` | `SYSTEM_SET_SETTINGS` | write `[console_exec u8][log_over_ble u8]` |
| `0x40`-`0x45` | `FILE_LIST/STAT/READ/WRITE/DELETE/MKDIR` | file transfer over `/assets`, `/littlefs`, `/sdcard` |
| `0x4B` | `SYSTEM_CONFIG_GET` | read a settings section: req `[section u8]` -> the section struct (below) |
| `0x4C` | `SYSTEM_SET_THEME` | switch the active UI theme by name: req `name` (<= 31 bytes), queues live application; response ticket u32 |
| `0x4D` | `SYSTEM_CONFIG_SET` | write a settings section: req `[section u8][section struct]`, response ticket u32 |
| `0x66` | `SYSTEM_CONFIG_STATUS` | req ticket u32; response `[pending u8][result i32]` |

These are handled on the P4 and never relayed to the C5.

`SYSTEM_CONSOLE_EXEC` shares execution admission with the P4 UART REPL.
If another command is executing, it returns BUSY without executing or queuing
the submitted line; console LOG output explains the admission failure. There is
no automatic retry, because state-changing commands must not be replayed after
an ambiguous transport failure. SDK parse/lookup errors and command exit failures
retain their checked status; successful execution is distinct from complete
output capture. This behavior is shared by Web, BLE and USB transports.

`SYSTEM_DEVICE_STATE` uses the synchronized battery-service snapshot, without
reading the charger directly. `battery_pct` is 0–100, or 255 when unavailable,
stale or out of range. An invalid snapshot also clears `charging`; this is not
a confirmation that charging stopped. The WebUI renders the unknown percentage
as a dash.

Configuration reads acquire the same UI lock used by the application callback;
a lock timeout returns BUSY without copying a partial settings snapshot.
Configuration writes admit one pending job. A nonzero ticket acknowledges the
queued operation; poll `SYSTEM_CONFIG_STATUS` until `pending=0` and inspect the
native `esp_err_t` result. Zero or superseded tickets are rejected. A failed save
may leave the live setting changed, so it must not be presented as persisted.
The browser serializes/coalesces edits, polls completion without resubmitting,
and reports SD errors. A timeout means completion is unknown, not canceled.

### Settings sections (`CONFIG_GET` / `CONFIG_SET`)

`section` (payload byte 0, `spi_config_section_t`) selects one config block, each
mapping to a `tos_config` global and a packed struct. `CONFIG_GET` request is
`[section u8]` and returns the struct; `CONFIG_SET` request is `[section u8]`
then the struct. Writes require the exact section size and validate percentage,
rotation and boolean ranges before allocating a job. BUSY means the UI lock could
not be acquired; ERROR means allocation or scheduling failed, with job ownership
released in either case. OK acknowledges scheduling, not completion of the SD
write: application and persistence occur later in the UI callback. GET requires
exactly one request byte and valid response storage. The WebUI polls the returned
ticket before reporting that the setting was saved. Pending browser
changes are coalesced by section and wait for telemetry to release the connection;
only the latest unsent value is kept. Disconnect clears unsent writes. Display,
sound, Battery saver and LED brightness controls read their current section before enabling
editing; screen timeout includes the native zero/never value.

`python3 tools/host_link/test_config.py` exercises the production admission path
under ASan/UBSan, including invalid ranges, truncated/oversize requests, allocation
and UI queue failure, and ownership transfer to the callback.

| section | value | struct | fields |
|---------|-------|--------|--------|
| `DISPLAY` | `0` | `spi_cfg_display_t` | `[brightness u8][rotation u8][auto_lock_seconds u16][auto_dim u8]` |
| `SOUND` | `1` | `spi_cfg_sound_t` | `[volume u8][vibration u8]` |
| `CONNECTIVITY` | `2` | `spi_cfg_connectivity_t` | `[wifi_enabled u8][ble_enabled u8]` |
| `LED` | `3` | `spi_cfg_led_t` | `[brightness u8]` |
| `POWER` | `4` | `spi_cfg_power_t` | `[battery_saver u8]` |
| `LED_COLORS` | `5` | `spi_cfg_led_colors_t` | `[info u32][warning u32][error u32]` |
| `CHARGE_LIMIT` | `6` | Variable GET, u16 SET | GET: selected u16 then available u16 limits; SET: selected u16 |
| `UI_SOUND` | `7` | boolean byte | `[ui_sound_fx u8]` |
| `HAPTIC_INTENSITY` | `9` | percentage byte | `[vibration_intensity u8]`, 20–100 |

`CHARGE_LIMIT` GET enumerates the native battery service options after the selected
value; every value is little-endian mA. SET accepts exactly one offered value and
uses the same `battery_service_set_charge_limit()` as the native Power screen.
The existing configuration ticket reports the checked NVS commit result. It does
not bypass charger protections, change source detection or enable supervised lab
mode. The browser obtains options from firmware rather than defining a second
charge policy. Actual charging current can be lower than this ceiling.

`HAPTIC_INTENSITY` updates the native vibration intensity and applies it through
`haptic_set_feedback_intensity`, then saves the system configuration using the
checked settings ticket. It does not enable vibration or trigger a motor test.
The browser coalesces this section independently of volume/vibration enable;
save failures remain visible to the user.

`UI_SOUND` reads/writes the native `g_config_system.ui_sound_fx` preference,
shared with Sound → UI sounds on the device. The separate one-byte section
preserves the existing two-byte SOUND contract. Only 0/1 are accepted; the
asynchronous settings ticket reports checked system-config persistence failures.
The live preference may change even if persistence fails, like other settings.

`LED_COLORS` uses little-endian 32-bit fields containing RGB `0x00RRGGBB`;
nonzero high bytes are rejected. Colors update the native notification policy
without changing its brightness, and share the checked config-save ticket.
The WebUI reads the current colors before enabling its three color pickers.

`POWER` uses the native `tos_config_set_power_saving()` setter: a persistence
failure restores the previous preference and does not apply the new saver policy.
It does not force a sleep transition or override active Companion ownership.

`brightness`/`volume` are 0-100; `rotation` is `1` portrait / `2` landscape;
`auto_lock_seconds` `0` = never; the booleans are `0`/`1`. `SYSTEM_SET_THEME`
takes a theme name (a built-in like `default`/`cyber_blue`, or an SD theme under
`/sdcard/themes/<name>/`) and restyles the live screen. Only one theme request may be pending; another
returns BUSY. Custom `theme.conf`/`theme.json` files may include `border_selected`
for focused list/button borders; edit/upload through Files, then apply through
this same command. See [selection colors and legacy defaults](../ui/README.md).
Names cannot contain path separators or start with a dot. The
response confirms checked LVGL enqueue, not completed persistence. The UI
callback loads the theme, updates configuration only after successful loading,
checks save completion and then reports success/error in the device log and LED.
`SYSTEM_THEME_STATUS` (`0x64`) takes that nonzero ticket as u32 LE and
returns `[pending u8][result i32 LE]` (5 bytes). A superseded or zero ticket is
invalid. Result is meaningful after pending becomes zero; zero means both load
and persistence succeeded. The browser polls this status and reports save/load
errors explicitly. A timeout does not submit the theme a second time.

---

## 4. C5 firmware update (OTA, C5-relayed, advanced)

Push a new C5 `.bin` from the app. Flow: `OTA_BEGIN` (C5 erases), stream the image
with repeated `OTA_DATA` chunks, poll `OTA_STATUS`; the C5 validates and reboots
into the new image when `bytes_written` reaches `size`.

| op | name | request | response |
|----|------|---------|----------|
| `0x09` | `SYSTEM_OTA_BEGIN` | `spi_ota_begin_t` `[size u32][transport u8]` (transport `0` = SPI/OTA_DATA) | none |
| `0x0B` | `SYSTEM_OTA_DATA` | one firmware chunk (raw bytes, <= one frame) | none (written sequentially) |
| `0x0A` | `SYSTEM_OTA_STATUS` | none | `spi_ota_status_t` `[state u8][bytes_written u32]` |

`state` (`spi_ota_state_t`): `0` IDLE, `1` ERASING, `2` READY, `3` RECEIVING,
`4` DONE, `5` ERROR. Only `transport = 0` (SPI) is usable over the companion link;
`transport = 1` (UART) is a wired-recovery path.

---

## 5. Struct layouts

```c
// SYSTEM_STATUS response
typedef struct {
  uint8_t wifi_active;
  uint8_t wifi_connected;
  uint8_t bt_running;
  uint8_t bt_initialized;
} spi_system_status_t;                   // packed, 4 bytes

// SYSTEM_INFO response (C5 identity)
typedef struct {
  uint8_t chip_model;    // esp_chip_model_t
  uint16_t chip_revision;// major*100 + minor
  uint8_t mac[6];        // base MAC
  uint32_t free_heap;    // bytes
} spi_sys_info_t;                        // packed, 13 bytes

// SYSTEM_OTA_BEGIN request
typedef struct {
  uint32_t size;         // image size in bytes
  uint8_t transport;     // 0 = SPI (OTA_DATA chunks), 1 = UART
} spi_ota_begin_t;                       // packed, 5 bytes

// SYSTEM_OTA_STATUS response
typedef struct {
  uint8_t state;         // spi_ota_state_t
  uint32_t bytes_written;
} spi_ota_status_t;                      // packed, 5 bytes
```

---

## 6. Internal ops - do not send from the app

| op | name | why |
|----|------|-----|
| `0x06` | `SYSTEM_STREAM` | internal stream-batch envelope, not a command |
| `0x07` | `SYSTEM_LOG` | C5->P4 log stream; you receive these as `LOG` frames, you don't request them |
| `0x08` | `SYSTEM_ENTER_DOWNLOAD` | reboots the C5 into ROM serial-flash mode (wired recovery) |
| `0x0D` | `SYSTEM_PROTO_VERSION` | P4<->C5 SPI protocol version check (`SPI_PROTOCOL_VERSION`, currently `2`); the app uses the host-link `VER`, not this |
| `0x4A` | `SYSTEM_POWER_STATE` | P4->C5 power hint so the C5 can drop its radio when the P4 sleeps |
| `0x50`-`0x53` | `SYSTEM_CFG_HASH`/`BEGIN`/`CHUNK`/`COMMIT` | P4->C5 config cache: the P4 pushes its master config files to the C5, hash-gated (CRC32) so unchanged files are never re-sent |

Sending these from the companion app is unsupported and can reboot the
coprocessor or disrupt the link.

---

## 7. Implementation status

All ops here are handled today (C5 `spi_bridge.c` for the relayed ones; P4
host-link modules for the P4-local ones). Verify against `spi_protocol.h` and the
C5 `Service/spi_bridge/spi_bridge.c` if in doubt.
</content>

## PC Monitor (`0x4E`)

Authenticated P4-local snapshot update; 180-byte versioned payload and status-only response.
See [PC Monitor wire contract](../pc_monitor/README.md#wire-contract). Reserved in both SPI headers.

Clock configuration section `8` uses a u64 little-endian UTC epoch. GET returns eight bytes; checked SET accepts 2025–2099 and reports NVS failures through the settings ticket. See [system time](../sys_time/README.md#companion-clock-editor).


## Storage information

P4-local operation `0x74` takes no payload and returns a 58-byte snapshot:
version u8 (1), mounted u8 (0/1), capacity-query error i32, total bytes u64,
used bytes u64, NUL-terminated card name (24 bytes), filesystem (12 bytes).
Integers are little-endian. The non-blocking SD lifecycle lease spans the entire
query and is always released. Contention returns BUSY; it does not imply absent
or unhealthy media. An unmounted card has zero capacity fields. A mounted card
with a capacity-query failure reports that error and zeroes the capacity fields;
the browser displays unavailable rather than an empty card.

Configuration → Storage opens this read-only snapshot and provides a link to
Files. Refresh clears old data while pending; close waits for the command and
disconnect discards late presentation updates. This is not a health benchmark,
mount, eject or format operation; those native workflows remain pending.
Tests: `tools/host_link/test_storage_info.py` covers production wire bounds,
large capacity, bad geometry, errors and lease release using fake VFS calls.
Browser storage-info tests cover decoding, error presentation and disconnect.
Device/visual acceptance remains pending.


### Asynchronous microSD read/write test

Operations `0x75` start (empty request), `0x76` status and `0x77` stop
(ticket u32) share the native one-MiB benchmark. Start returns a nonzero u32
ticket; status/stop return 15 bytes: pending u8, progress u8 (0–100),
cancel-requested u8, result i32, read MB/s float32 and write MB/s float32.
Result and rates are published only after pending becomes zero. A cancel request
is not itself completion. Stale/zero explicit tickets and incorrect lengths are rejected.

Admission takes the SD lifecycle lease before starting a transient PSRAM-stack
worker on the radio core. Task creation failure releases it. Completion,
cancellation and I/O failure close the file, release the lease and retire the
operation. Companion teardown requests cancellation and waits through the common
operations-idle gate. Cancellation is checked between 64-KiB chunks; a blocked
disk operation must return before cancellation can complete. The test exclusively
creates its temporary file and never overwrites an existing benchmark file.
There is no fallback to internal RAM for the 64-KiB buffer or worker stack.

The browser exposes an explicit Start test button under Configuration → Storage.
It displays write/read progress and completed MB/s rates, keeps Start disabled
until cleanup is confirmed, and supports cancellation and retryable cleanup on
Close. A lost start reply is handled by empty-payload `0x77`: this cancels the
current authenticated session's test without needing the lost ticket. The normal
ticketed status/stop contract remains available. Empty STATUS is rejected.
Disconnect retires the device-side operation and suppresses late browser updates.

Host tests
`test_sd_benchmark.py` exercise the production I/O loops with temporary files,
including data corruption, cancellation and preexisting files.
`test_storage_test_worker.py` exercises production worker admission, task failure,
lease cleanup, status bounds and stale tickets with task/VFS fakes. Neither is a
physical-card throughput measurement.

## Charging request

Authenticated system operation `0x78` takes exactly one byte (`0` pause, `1`
enable) and echoes it only after `battery_service_request_charge()` accepts it.
This is the same volatile request as the native Power → Charging row; it does
not change the saved current limit or charger guards. Mutex timeout returns
BUSY and unavailable service returns ERROR, without a success payload. The
browser provides explicit Enable/Pause actions and refreshes the cached battery
snapshot (`0x65`) afterward. Acceptance is not proof that charging has started;
the native service status remains authoritative. Failed/unknown telemetry keeps
the controls disabled until a valid reading. Requests are not automatically
repeated after a failed or malformed acknowledgment.

The native adapter fixture validates exact payload/output bounds and propagates
service failures under ASan/UBSan. Browser tests verify request/acknowledgment
values and lack of automatic retry. No battery policy or current limits are
changed by this interface integration; physical charging validation is separate.

## Device identity

Authenticated SYSTEM `0x79` accepts an empty request and returns a 43-byte
snapshot: version `1` at byte 0, the P4 efuse MAC at bytes 1–6, uptime in seconds
as little-endian uint32 at byte 7, and a NUL-terminated 32-byte model field at
byte 11. A failed MAC query returns ERROR with no successful snapshot. The
read-only handler does not start peripherals, allocate buffers or persist data.

Settings → System & firmware → About Highboy presents these values alongside
processor and project credit. Firmware versions remain on the dashboard.
Refresh clears old fields before querying; closing waits for an outstanding
request, and disconnect suppresses its late result. It does not release the
browser operation lock until the outstanding request has settled.

`tools/host_link/test_identity.py` exercises the production adapter with host
fakes and ASan/UBSan (wire bounds, invalid requests, MAC failure). Browser tests
exercise strict parsing, safe text rendering, refresh failure and disconnect.
These tests do not establish physical-device or rendered-browser acceptance.

### Internal filesystem capacity

SYSTEM `0x74` retains the existing empty-request microSD snapshot. A one-byte
request containing `1` selects the P4 internal `assets` LittleFS filesystem.
Other payloads are rejected. The 21-byte response contains version `1` at byte 0,
ESP error as int32 LE at byte 1, total bytes as uint64 LE at byte 5 and used bytes
as uint64 LE at byte 13. On query error, capacities are zero and must not be
presented as a healthy empty filesystem. The UI labels the queried volume
explicitly: these figures exclude application slots, NVS and other partitions.

The read-only LittleFS query does not acquire the SD lease, so it remains usable
when the card is absent or busy. The empty-request SD operation still acquires
and releases its existing lease. Neither query modifies or mounts storage.
Storage → Internal flash presents capacity, used/free space and a usage bar,
with refreshed/error fields and the same pending-query retirement as SD info.
The native snapshot test covers selector validation and independence from the
SD lease; browser tests cover capacity parsing, failed refresh and disconnect.

### Eject microSD

Authenticated SYSTEM `0x7A` requires exactly one confirmation byte `1`. It calls
`vfs_sdcard_deinit()` in the serialized host worker and returns its result as a
four-byte little-endian ESP error. A zero result alone confirms ejection. The
existing VFS lifecycle exclusion and FatFS suspension reject a busy lease or
open files/directories; the adapter does not bypass these checks. An already
unmounted card returns the native invalid-state result. The command does not
format or erase files. Successful/failed requests emit the corresponding log
and configured LED notification. The physical header re-reads mount state when
it is recreated after Companion.

Storage → Eject microSD requires confirmation, waits for the response, and shows
native failure without claiming the card is safe to remove. It never retries
a mutation automatically. A lost response requires checking storage state;
closing/disconnection drains the pending command before releasing browser
navigation. Reinsert the card to trigger the normal mount workflow.

The storage adapter host test verifies exact admission, bounded result encoding
and success/error feedback using a fake native deinit. Browser tests cover
confirmation, native refusal, no replay and disconnect retirement. These tests
do not replace physical removal and concurrent-files testing on the device.

### Remount microSD

Authenticated SYSTEM `0x7B` requires exactly one confirmation byte `1` and returns
an int32 LE ESP error. Zero confirms the native `vfs_sdcard_remount()` completed.
The service holds one lifecycle lease across FatFS suspension, deinitialization
and initialization. Busy ownership or open files reject the operation before
unmounting. A teardown error prevents initialization; a mount error is returned
without a success acknowledgement. An unmounted card proceeds directly to
initialization under the same guard. No formatting is performed.

Storage → Remount microSD shares the confirmed-action dialog and request
retirement with Eject. It never retries a failed/ambiguous mutation automatically.
The production remount function is exercised by
`tools/host_link/test_storage_remount.py` with host fakes and ASan/UBSan, including
lease contention, suspend/deinit/init failures and release on every path.
The adapter and browser tests validate operation selection and result handling.
Physical card and transport timing validation remain separate.

### Format microSD

Authenticated SYSTEM `0x7C` START takes one byte: `0` automatic FAT32/exFAT,
`1` forced exFAT. It returns a nonzero uint32 LE ticket after worker admission.
`0x7D` STATUS takes that ticket; `0x7E` STOP takes the ticket or an empty request
for current-session cleanup when the START reply was lost. Stale tickets and
malformed requests are rejected. Status is seven bytes: pending, percent,
cancel-requested, then int32 LE ESP error at byte 3. A pending response carries
no final error; only a completed zero result with 100% indicates success.

The worker uses a checked 6144-byte PSRAM stack, with no internal RAM fallback,
and calls the existing `vfs_sdcard_format_with_progress()`. The native service
owns lifecycle exclusion, rejects open files, selects the filesystem, checks
remount and volume-label results, and releases ownership after cleanup. No
parallel format worker is admitted. Companion disconnect requests cancellation;
session retirement waits until the format worker is no longer active. STOP
requests cancellation between native formatting stages, not an immediate abort.
Cancellation (`ESP_ERR_NOT_FINISHED`, 0x10C) can leave the card unreadable and
must never be presented as preservation of the old contents.

The browser requires typing FORMAT before starting. It displays weighted native
progress, warns that all SD data is erased, and disables a new start until a
pending/ambiguous operation has been stopped. Lost START replies trigger no new
format request; the user can retry cleanup. Close/Escape waits for cleanup, while
disconnect suppresses late UI updates. Confirmation is cleared after completion.
No format is performed simply by opening the dialog.

Validation: `tools/host_link/test_storage_format_worker.py` runs the production
adapter with fake task scheduling and native formatting (ASan/UBSan); existing
`tools/highboy/tests/test_sd_format_lifecycle.py` checks native exclusion and
failure cleanup. Browser fixtures cover typed confirmation, exFAT selection,
completion, cancel-on-close, lost START/STOP replies and disconnect. Actual
formatting and runtime stack measurements on a device remain unverified.

## Supply status

SYSTEM `0x85` takes an empty request and returns a 22-byte cached snapshot.
No I2C transfer or ADC conversion is triggered by this command.

| Offset | Type | Meaning |
| --- | --- | --- |
| 0 | u8 | Version 1 |
| 1 | u8 | Flags: valid, ADC valid, external power good, OTG enabled, current DPM, voltage DPM, charger thermal regulation, HIZ (bits 0–7) |
| 2 | u8 | Native VBUS source code (0 unknown/none, 1 USB host, 2 adapter, 7 OTG) |
| 3 | u8 | Reserved zero |
| 4, 6 | u16 LE | Programmed and effective input current limits, mA |
| 8, 10 | u16 LE | VBUS and system voltage, mV; only valid with ADC flag |
| 12 | u16 LE | Input voltage regulation threshold, mV |
| 14, 16 | u16 LE | Configured boost current limit (mA) and voltage (mV), not measured output |
| 18 | u32 LE | Snapshot age in milliseconds, saturated; UINT32_MAX for unknown/future timestamp |

Invalid or stale snapshots zero bytes 1–17; clients must render unavailable rather
than interpreting cleared flags as measured states. Digital limits remain visible
when the snapshot is valid but ADC data is unavailable. The browser uses manual
refresh, clears previous rows on failure and drains pending work on close or
transport loss. Charger thermal regulation is not battery temperature sensing.

## Board I2C scan

SYSTEM `0x84` accepts two bytes: first address and count (1–4). The complete
requested range must lie within 0x08–0x77. Its fixed 19-byte response contains
version 1, echoed first address, echoed count, then four signed i32 LE native
probe results. Unused result slots are zero. A missing bus returns a transport
error before probing; individual probe failures remain in their result slots.
Each probe uses the native 20 ms timeout. Zero means ACK, `0x105` means not found,
and `0x107` means timeout. No device-side scan survives the command: cancellation
stops subsequent batches and drains the current one. Clients must check both
response identity and length before attributing results to addresses.

## Charger registers

SYSTEM `0x83` takes an empty request and returns exactly 27 bytes:

| Offset | Type | Meaning |
| --- | --- | --- |
| 0 | u8 | Wire version 1 |
| 1 | i32 LE | Native driver result (`ESP_OK` or the read error) |
| 5 | u8 | Register count: 21 on success, 0 on failure |
| 6 | 21 bytes | BQ25896 registers 0x00–0x14; zeroed on failure |

The adapter uses the existing locked bulk-read driver and never publishes partial
reads. A successful transport response does not imply a successful register read:
clients must check the embedded error and count. The request does not change
charge configuration or initiate ADC conversion. The fault register is the second,
live read performed by the native driver. The TS ratio denotes the board sensor
input, not cell temperature. Browser refresh is manual, clears previous values
before querying and discards responses received after disconnect. Closing waits
for the in-flight query to retire.

## Motion monitor

| operation | request | response |
| --- | --- | --- |
| `0x7F` start | empty | nonzero ticket u32 LE |
| `0x80` status | ticket u32 LE | 124-byte snapshot |
| `0x81` stop | ticket u32 LE or empty current-session cleanup | snapshot |
| `0x82` control | ticket u32 LE, action u8 (0 recenter, 1 calibrate) | snapshot |

Snapshot layout: pending, cancellation, sensor running, calibrated, zeroing and
cleanup booleans in bytes 0–5; bytes 6–7 reserved zero. Error i32 LE at 8;
samples/errors/gaps/calibration count u32 LE at 12/16/20/24; sample age_ms u32 LE
at 28 (`UINT32_MAX` before the first sample). IEEE754 float32 little-endian fields:
orientation matrix[9] at 32, angles[3] at 68, acceleration[3] at 80, gyro[3] at
92, bias[3] at 104, die temperature at 116 and sampling Hz at 120.

A control response confirms queueing, not completed calibration. Follow status
zeroing/calibrated/count. Sensor recovery errors may appear while pending remains
true. Stop must be polled until pending is false; cleanup timeouts retain the
supervisor and retirement barrier. Ten seconds without a valid request expires
the session lease. See [IMU service](../imu/README.md#companion-motion-monitor).

### Extended P4 diagnostics

SYSTEM `0x61` with an empty request retains its 48-byte v1 response. A one-byte
request `2` selects a 52-byte v2 response. Existing counters retain their offsets;
byte 0 becomes `2`, flag bit 3 of byte 1 indicates valid die temperature, and
signed int32 LE at byte 48 contains millidegrees Celsius. Unavailable/nonfinite
readings clear the validity flag and temperature field. This is not battery
cell temperature. Other request payloads are rejected. New WebUI requests v2
and requires matching P4 firmware; legacy clients can keep requesting v1.

The browser keeps at most 60 memory samples, resets on page reentry/uptime
rollback and labels DMA as overlapping internal heap. Battery uses cached
`0x65` with validity/age; late replies cannot repaint a replaced panel.
