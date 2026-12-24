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

# OTA Update Service

The [paired SD candidate exporter](../highboy/RELEASE.md#paired-sd-package) places
both verified applications at their existing OTA input paths and retains linked
memory/compiler evidence. It prepares files only; it performs no update or eFuse
operation and does not restore bootloaders/assets or an erased device.

Handles independent P4/C5 application updates. The integrated High Boy profile
uses its existing A/B app slots; neither app update restores bootloaders, assets
or an erased device. See the [deployment contract](../highboy/README.md#flash-and-storage-boundary).

## How It Works

The P4 and C5 update through **two separate flows**:

- **P4 self-OTA** - the P4 flashes its own inactive OTA slot from an image on the
  SD card, then reboots and self-validates (this document's main subject).
- **C5 app OTA** - a separate flow (`c5_flasher`) reads
  `/sdcard/c5/TentacleOS_C5.bin` and pushes it to the C5 over the SPI bridge; the
  C5 writes its own inactive slot and reboots. See [C5 App OTA](#c5-app-ota-over-the-spi-bridge).

> **Note:** embedding the C5 firmware inside the P4 binary now applies **only** to
> the ROM-download recovery path (used to reflash a bricked/blank C5 over UART/ROM);
> the normal C5 app update is the separate SPI-bridge flow above, not a single
> combined `.bin`.

### Update Flow (P4 self-OTA)

1. Place firmware at `/sdcard/update/tentacleos.bin`
2. Trigger `ota_start_update()` from UI or console
3. P4 validates the file and writes it to the inactive OTA partition
4. P4 reboots into new firmware
5. After `kernel_init`, `ota_post_boot_check()` confirms the image using **local**
   health: the assets LittleFS is mounted and the LVGL renderer is advancing
6. If healthy, the update is confirmed (`esp_ota_mark_app_valid_cancel_rollback`)
   and `firmware.json` is synced to the running version
7. If the local check fails, the image is left unconfirmed and the bootloader
   rolls back to the previous good image on the next reboot

> **Watchdog:** the write loop (`fread` from LittleFS + `esp_ota_write`, both
> cache-disabling) yields with `vTaskDelay(1)` per chunk so the idle task keeps
> feeding the Task Watchdog. This is required because `CONFIG_ESP_TASK_WDT_PANIC=y`
> is enabled: without the yield, writing a multi-MB image would starve the idle
> task and reboot the device mid-write. The C5 UART flash loop in `c5_flasher`
> yields the same way.

### Rollback

The system uses two app partitions (`ota_0` / `ota_1`). After OTA, the new
firmware must call `esp_ota_mark_app_valid_cancel_rollback()` to confirm.
Confirmation is gated on **local, mandatory** criteria only (assets partition
mounted + LVGL renderer alive), **never** on an optional peripheral.

> Previously confirmation was gated on `bridge_manager_init()` (the C5 bridge),
> which is disabled on purpose - so every update stayed in `PENDING_VERIFY` and
> the device rolled back forever. The C5 sync is no longer part of validation. A
> C5 version sync, if reintroduced, must be an optional step that only logs a
> warning and never blocks confirmation.

Scenarios:
- **P4 crashes before confirmation** - automatic rollback to previous firmware
- **New image cannot mount assets or the renderer is frozen** - local check
  fails, P4 does not confirm, bootloader rolls back
- **Healthy new image** - confirmed within a few seconds of boot

### C5 App OTA (over the SPI bridge)

The normal C5 firmware update is independent of the P4 self-OTA above. It is
driven from the P4 by `c5_flasher` (`components/Service/c5_flasher/c5_flasher.c`):

1. The image is read from `/sdcard/c5/TentacleOS_C5.bin` (not embedded in the P4
   binary).
2. The P4 sends `SPI_ID_SYSTEM_OTA_BEGIN` (size + transport) over the SPI bridge.
   The C5 erases its inactive OTA slot asynchronously and reports `READY` via
   `SPI_ID_SYSTEM_OTA_STATUS`.
3. The P4 streams the image as `SPI_ID_SYSTEM_OTA_DATA` chunks; the C5 writes each
   sequentially and acks. `bytes_written` (from the STATUS poll) is the resync
   point if a chunk ack is lost.
4. When the last chunk lands, the C5 finalizes, sets the boot slot to `DONE`, and
   reboots into the new firmware. The P4 marks the bridge link down so the link
   monitor re-probes and reconnects the new C5.

> On the HighBoy V2 the transport is **SPI** (`SPI_OTA_TRANSPORT_SPI`); the UART
> transport path in `c5_flasher` is kept for a future board that routes a real
> P4->C5 UART and does not work on V2.

**C5-side rollback (validated by P4 bridge health).** On the C5, after a fresh OTA
image boots, `ota_post_boot_check()`
(`firmware_c5/components/Service/ota/include/ota_service.h`) sees the running
partition is pending verification and **waits for the P4 to reach it over the
bridge** before marking the app valid; if the P4 does not establish the link
within the validation window, the C5 does not confirm and the bootloader rolls
back to the previous C5 image. It must be called after the C5's `kernel_init` so
the bridge slave is already listening. This is the inverse of the P4 side, whose
confirmation depends only on **local** health (see below) and never on the C5.

### Partition Table

The canonical `firmware_p4/partitions.csv` uses 6 MiB slots on 16 MiB flash;
`firmware_c5/partitions.csv` uses 3 MiB slots on 8 MiB flash. Network manifests
bind both complete partition-table binaries by SHA-256. A different map is
rejected by ordinary app-only updates. Explicit [migration revision 2](../ota_migration/README.md)
can change application-slot boundaries and relocate NVS/assets and other data
using verified offline snapshots after the initial recovery bootstrap.
An installed rollback-enabled bootloader is a prerequisite. Migration additionally
requires the matching recovery hook on both chips, external input power, battery
voltage >= 3.70 V and a verified full-flash backup on microSD.

### Versioning

The build-time version string is `common/metadata/version_info.txt` (a single
line, e.g. `1.4.0`). `firmware_p4/components/Service/CMakeLists.txt` reads it and
configures `common/metadata/ota_version.h.in` into a generated `ota_version.h`
that defines `FIRMWARE_VERSION`, which `ota_service.c` compiles in and returns
from `ota_get_current_version()`. (The header is generated at build time from
`version_info.txt`; there is no checked-in `ota_version.h`.)

`assets/config/OTA/firmware.json` is **only the runtime/synced copy**, not the
source of truth: `firmware_p4/CMakeLists.txt` stamps the same `version_info.txt`
value into the assets image at build time, and at boot `ota_sync_version_to_assets()`
(called from `ota_post_boot_check()`) rewrites `firmware.json` to the running
`FIRMWARE_VERSION` if they differ.

The C5 reports its own version over the SPI bridge via `SPI_ID_SYSTEM_VERSION`
(SYSTEM subcommand `0x04`).

## API

```c
bool ota_update_available(void);
esp_err_t ota_start_update(ota_progress_cb_t progress_cb);
esp_err_t ota_post_boot_check(void);
const char* ota_get_current_version(void);
ota_state_t ota_get_state(void);
```

### Progress Callback

```c
void on_progress(int percent, const char *message) {
    // 0-5%: Validating
    // 5-90%: Writing to flash
    // 90-95%: Finalizing
    // 95%: Rebooting
}

ota_start_update(on_progress);
```

### Post Boot Check

Must be called from `main.c` **after** `kernel_init()`, so the assets partition
and LVGL are up for the local health check (it briefly waits on the render beat):

```c
kernel_init();
ota_post_boot_check();
```

## Persistent update history

P4 appends diagnostic events to `/sdcard/update/ota-history.jsonl` when the
microSD is mounted. At 64 KiB the file rotates to
`ota-history.previous.jsonl`, replacing the previous rotation. Each event is
flushed, synchronized and closed; this is bounded history, not a flash journal
or a replacement for the independent recovery mechanism.

Network updates record step completion, errors (including the failing stage),
cancellation, image finalization, boot-partition selection, C5 confirmation and
migration staging. Every successful system startup records the actual P4
running/selected addresses, OTA state and running ELF SHA-256. Pending images
record `boot_confirmed` only after local health checks, SDK confirmation and
migration confirmation succeed. Retained invalid/aborted slot states and restored
layout states are reported as observations: they can refer to an earlier attempt.
A completed download or verified write alone does **not** mean a confirmed boot.

`tools/flash.sh` uses the P4 console's `ota-log` command before and after cable
updates (P4 or C5, application-only or full). Host events include the expected
ELF SHA and update mode. `host_write_verified` records the host's successful
write/verification/reset workflow, separately from firmware boot validation.
C5 host success also requires the existing link-health check; network C5
confirmation additionally verifies its expected ELF hash and VALID state.

The history is best effort: it cannot be written while P4 is in ROM, before SD
mount, with USB Storage owning the card, or if the card fails. A flash failure
that leaves P4 unable to boot therefore remains in the **PC flash log**, and an
unmatched start/staged event is inconclusive rather than success. Older firmware
without `ota-log` is supported with an explicit host warning. `--check` and
`--validate-build` do not send audit commands. No passwords or server URLs are
recorded. `time` depends on the device clock; `uptime_ms` is monotonic per boot.

Host validation: `python3 tools/ota/test_audit.py` exercises production JSON
writing, escaping, running SHA, retained rollback state, rotation and SD failure
recovery, plus cable console routing. Hardware power-cut persistence and real
rollback still require device validation.

## sdkconfig

Required:
```
CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y
```

## Dependencies

- `app_update` (esp_ota_ops)
- `storage_assets` (firmware.json + local health: assets mounted)
- `ui_liveness` (local health: LVGL render beat)
- `sd_card_init` (SD mount status)
- `cJSON` (JSON parsing)


## Update screen and network download

**Settings → System & Firmware → Update OTA** uses the selected theme and shared card,
progress and scrolling components. LEFT selects Wi-Fi, USB Ethernet or the
existing microSD/P4-only update. RIGHT edits the server host or IPv4 address, with an optional port,
for example `10.110.232.192:8080` or `ota.highboy.com.br` (no path).
Private/loopback/link-local IPv4 addresses, single-label hosts and `.local` names
use HTTP automatically; public addresses and domains use HTTPS. An explicit
`http://` or `https://` origin remains accepted when an override is needed.
There is no automatic HTTPS-to-HTTP downgrade after a connection failure. The address is saved
to NVS after starting a check. UP/DOWN scroll longer content in landscape.

The screen separates the stage heading, installed/server versions, connection details
and progress. A fixed highlighted action remains visible in portrait and landscape;
the body scrolls independently. Idle/result screens hide the progress bar.
Release versions use numeric `major.minor.patch` ordering (so 1.10.0 is newer than
1.9.0). Equal releases show “You're up to date”; an older server release shows
“You're ahead”. Neither state permits downloading or downgrading; the action checks
again. Invalid/unsupported version strings fail validation instead of guessing an
order. This is a release-version comparison, not a comparison of development builds
sharing the same version number.

OK checks `latest.json`, OK on a newer compatible release downloads both images, then
OK opens the installation confirmation. A second OK installs C5 followed by P4.
Before installation, both staged images are verified again. Their promotion to
the installer paths is reported as a separate step. Existing installer `.bin`
files are replaced explicitly on FatFS (which rejects rename-over-existing).
A staging failure aborts before either flash write and requires a fresh download;
an already promoted file is never treated as a complete ready pair. Read/size,
crypto, digest mismatch and staging failures have distinct diagnostics.

BACK cancels a check/download and remains on the screen until cleanup finishes;
BACK again exits. Flashing cannot be cancelled. The local microSD choice retains
P4-only installation from `/sdcard/update/tentacleos.bin` with confirmation.
Progress is actual downloaded/verified/written bytes; unknown-length operations
(connection, erase, boot validation) show Working instead of invented progress.

The `ota_online` service owns the worker, a wake lease and copied state. UI timers
only read synchronized snapshots. Workers never retain LVGL pointers. Screen
close requests cancellation; deletion is an idempotent fallback. The worker
uses internal stack because the existing OTA writers disable caches. Bulk file,
manifest and verification buffers explicitly require PSRAM without internal fallback.

For Wi-Fi, connect to a network before opening the updater. For Ethernet, turn
Wi-Fi off and select USB Ethernet: the service temporarily owns the existing
Ethernet sharing pipeline, including USB power checks and C5 DHCP. It displays
when to unplug the computer and connect the adapter. It closes its owned
Ethernet session after each network step; downloading and installing do not
require a background Ethernet screen to remain open. Disconnect/network/power
errors fail the step without selecting a partially downloaded image.

C5 `ota_http` opens one bounded HTTP(S) stream using the default netif (STA or
Ethernet). It has a 4 KiB PSRAM window, a checked internal worker stack, five-second
HTTP I/O timeout and 30-second consumer inactivity expiry. Additive SPI system
operations 0x12–0x15 carry a random transfer token, byte offsets, total length,
errors and 224-byte chunks. Re-reading the same offset does not consume data;
advancing acknowledges the prior bytes. The bridge task never blocks on HTTP.
Downloads prevent C5 sleep and allocate no full firmware-sized buffer. Redirects,
missing/oversized Content-Length, HTTP errors and truncated streams are rejected.
HTTPS uses the IDF certificate bundle; the device clock must be correct for TLS.

The release check does not require microSD. Download/install require the card
mounted by the active `storage_vfs` backend (`vfs_sdcard_is_mounted`); migration
backup capacity comes from `vfs_get_free_space("/sdcard", ...)`. OTA never consults
the independent legacy `sd_card` mount flag. An unavailable card produces an
explicit insert-card/exit-USB-Storage message before any download or flash write.
The local installer uses the same active mount check.

The P4 stages files at `/sdcard/update/online-p4.part` and `online-c5.part`, checks
write/flush/fsync/close, then re-reads them for SHA-256 and chip/ELF identity. Both
must pass before installation is offered. A maximum 8 KiB JSON manifest, depth
limit, unique keys, same-origin paths, image/slot bounds, protocol/transport and
installed partition-table hashes are checked. Both files are checked again
before publishing the existing installer paths. Cancellation or hash failure
cannot make a partial file installable. Interrupted downloads restart from zero;
this initial implementation does not resume a transfer after a device reboot.

After C5 update, the P4 waits for its bridge, expected ELF identity and VALID OTA
state before starting P4 OTA. The old P4 remains selected if C5 verification fails.
The pair is **not an atomic transaction**: power loss between chips can leave a
mixed pair. Releases must preserve protocol v2/transport 1 compatibility with
the running partner; breaking paired protocol upgrades need a separate migration.
P4 confirmation retains local assets/render health; C5 confirmation requires
bridge health. Ordinary app-only updates do not repair bootloaders, assets or blank devices.
The guarded PC updater additionally compares the assets compatibility contract
embedded in the old and new application images and refuses to select a candidate
when the source assets revision changed. SD/network app OTA packages still carry
only an application image, so they must be used only with a matching assets
revision; use the guarded full deployment when assets changed.
Explicit network application/data migration uses the separate
[recovery bootstrap and power/backup gates](../ota_migration/README.md); data
shrinking and recovery-anchor moves remain unsupported.

The existing local writer serializes updates and holds wake power during
preflight/write/finalization. Failed abort retains its handle and wake lease for
retry; confirmation errors never report success. The network flow uses these
writers, rather than implementing a second flash mechanism.

### Local development server

Build both chips first, then run:

```sh
/usr/bin/python3 tools/ota/serve.py --port 8080
```

On systems without `/usr/bin/python3`, use the installed `python3`. The exporter
checks image chip IDs, ELF hashes and both slot sizes. It creates an isolated
temporary directory and serves only copied images/metadata, never the checkout.
Use `--root PATH --prepare-only` to export without serving. Existing version
directories are not overwritten. The directory layout is:

```text
latest.json
1.5.0/manifest.json
1.5.0/p4/firmware.bin
1.5.0/c5/firmware.bin
```

The version comes from the existing metadata; this tool does not change it or
claim a production release. `latest.json` supplies `version` and `manifest_url`.
The versioned manifest has `schema_version: 1`, `app_only: true`,
`development_only: true`, `protocol_version: 2`, `spi_transport_revision: 1`, and
`targets.p4`/`targets.c5`. Each target supplies `url`, `size`, lowercase hex
`sha256`, `elf_sha256` and `partition_table_sha256`.

Plain HTTP is an explicitly labeled local development mode and requires the
manifest's development flag. SHA-256 detects corruption against the fetched
manifest, **not authenticity if an attacker replaces both**. HTTPS authenticates
the configured server using its certificate; signed release manifests/key rotation
are not implemented here. Do not treat the development exporter as a signed
production publishing pipeline.

The first installation of this feature requires updating **both P4 and C5** with
the existing PC/SD tools; older C5 firmware lacks the HTTP bridge operations.
Subsequent compatible application releases can use the network updater.

### Validation

`python3 tools/ota/test_ota.py` checks the production local P4 writer and C5 boot
confirmation with flash/OS fixtures. `test_online.py` exercises production JSON,
URL, download and file-verification functions with ASan/UBSan, including response
loss, cancellation, malformed responses, corruption and allocation failure.
`test_http.py` runs the C5 worker/dispatcher with mocked HTTP/tasks, covering offset
replay, redirects, failures, inactivity and cleanup. `test_update_ui.py <native-LVGL-build>`
checks the actual screen in both orientations/themes, progress, confirmation and
teardown. Host tests do not establish physical WPA3 interoperability, Ethernet
power stability, network throughput or successful on-device paired rollback.

## V2.03 C5 recovery exclusion

P4 OTA acquires the bridge maintenance guard before validation/flash operations
and retains it through successful restart. Failed updates release it after cleanup;
uncertain cleanup also latches automatic C5 reset off until P4 restarts. An active
physical recovery rejects OTA startup before flash writes. See the
[supervisor contract](../bridge_manager/README.md).


### Simulated release for local testing

Run `python3 -u tools/ota/serve.py --port 8080 --test-version 1.6.0`
to advertise a development-only 1.6.0 release using the current canonical build
artifacts. This changes the feed version and URL directory only; it does not edit
project metadata, binaries or their hashes. After installing, the firmware still
reports its compiled version, so the simulated release can be offered again.
Omit the flag for the real project release version.
