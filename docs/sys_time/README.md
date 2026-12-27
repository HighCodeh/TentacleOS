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

# System Time - P4

Central wall-clock owner for `firmware_p4`. The HighBoy V2 has no battery-backed RTC, so wall-clock time is volatile across power cycles: the P4's internal RTC timer runs while powered but resets on power-off. Time must be injected from an external source every power cycle (console, companion app over `host_link`, or SNTP via the C5) and is maintained by the internal timer until the next power loss. Epochs remain UTC; user-visible clocks use the saved display zone.

## Overview

- **Location:** `firmware_p4/components/Service/sys_time/`
- **Header:** `include/sys_time.h`
- **Sources:** `sys_time.c`, `time_sync.c`; C5 `Service/network_time/network_time.c`
- **Dependencies:** `esp_log`, `nvs`, `esp_err`, libc `<time.h>` / `<sys/time.h>`
- **Persistence:** NVS namespace `systime` (keys `last_epoch`, `last_src`)

## Build-date baseline

So nothing is ever dated to 1970, `sys_time_init` seeds the clock with a baseline instead of leaving it at epoch 0:

1. It derives an estimated epoch from the compiler `__DATE__` / `__TIME__` macros (`sys_time_build_epoch`). If parsing the macros fails, it falls back to `SYS_TIME_EPOCH_MIN`.
2. It reads the last-known time persisted in NVS (`sys_time_saved_epoch`).
3. The baseline uses the NVS value **only if** the saved epoch is `>= SYS_TIME_EPOCH_MIN`, otherwise it uses the build date. A saved value may precede the image's build date; neither is a fresh synchronization.
4. The initial timezone is `UTC0` until the preferences worker restores the saved display zone; `settimeofday` applies the baseline, and the state is left at `SYS_TIME_STATE_ESTIMATED` with source `SYS_TIME_SOURCE_NONE`.

The clock stays `ESTIMATED` (a floor, not a real time) until a real source calls `sys_time_set`, which promotes it to `SYS_TIME_STATE_SYNCED`.

## The `SYS_TIME_EPOCH_MIN` guard

`SYS_TIME_EPOCH_MIN` is `1735689600` (2025-01-01 00:00:00 UTC). It is used in two places:

- **Baseline selection:** a persisted NVS epoch below the guard is treated as garbage and ignored, keeping the build-date floor.
- **Rejecting bad sets:** `sys_time_set` returns `ESP_ERR_INVALID_ARG` for any `epoch < SYS_TIME_EPOCH_MIN`, so an implausibly early value can never sync the clock.

## API Reference

### States and sources

```c
typedef enum {
  SYS_TIME_STATE_ESTIMATED = 0, // baseline (build date or last-known NVS); a floor
  SYS_TIME_STATE_SYNCED,        // set from a real external source; time() trustworthy
} sys_time_state_t;

typedef enum {
  SYS_TIME_SOURCE_NONE = 0,
  SYS_TIME_SOURCE_MANUAL, // console `date` command
  SYS_TIME_SOURCE_HOST,   // companion app over host_link
  SYS_TIME_SOURCE_SNTP,   // NTP over WiFi (via the C5)
} sys_time_source_t;
```

### `sys_time_init`
```c
void sys_time_init(void);
```
Initializes the timezone to UTC until preferences load and seeds the clock from plausible NVS time or the build date, leaving state at `SYS_TIME_STATE_ESTIMATED`. Call once at boot.

### `sys_time_set`
```c
esp_err_t sys_time_set(time_t epoch, sys_time_source_t source);
```
Apply a wall-clock time from a real source. Sets the clock, marks it `SYNCED`, records `source`, and persists the value to NVS. Concurrent setters return `ESP_ERR_INVALID_STATE` instead of interleaving NVS state. Returns `ESP_ERR_INVALID_ARG` for an invalid source or if `epoch` is below `SYS_TIME_EPOCH_MIN`, `ESP_FAIL` if `settimeofday` fails, or the NVS error if persistence fails. The running clock may already have changed when persistence fails; callers must not report a successful save. Each NVS write and commit is checked and the handle is closed on failure.

### `sys_time_state`
```c
sys_time_state_t sys_time_state(void);
```
Current trust level of the clock.

### `sys_time_source`
```c
sys_time_source_t sys_time_source(void);
```
Source of the last successful sync.

### `sys_time_now`
```c
time_t sys_time_now(void);
```
Current wall-clock (UTC); at least the boot baseline.

### `sys_time_format`
```c
bool sys_time_format(char *out, size_t out_size, const char *fmt);
```
Format the current time with `strftime` (UTC fields) into `out`. Sets `out` to `""` on error. Returns `false` on a bad argument or if nothing was written.

## Tunables

| Symbol | Value | Meaning |
|--------|-------|---------|
| `SYS_TIME_EPOCH_MIN` | `1735689600` | Plausibility floor (2025-01-01 UTC): rejects early sets and stale NVS baselines. |
| `SYS_TIME_NVS_NS` | `"systime"` | NVS namespace for last-known time. |
| `SYS_TIME_NVS_KEY_EPOCH` | `"last_epoch"` | NVS key: last synced epoch (`u64`). |
| `SYS_TIME_NVS_KEY_SRC` | `"last_src"` | NVS key: last sync source (`u8`). |

## Companion clock editor

Configuration section 8 reads/writes an eight-byte little-endian Unix timestamp.
Writes accept 2025-01-01 through 2099-12-31 UTC and use the existing deferred
configuration ticket/status path on the internal UI task stack; the Host Link
worker does not write NVS from its PSRAM stack. The browser date field is
explicitly UTC, validates calendar dates without normalization, and can copy the
browser clock before the user applies it. Closing waits for a pending operation;
disconnect discards late presentation updates. This does not promise a
battery-backed RTC or change the boot estimate policy.

Host validation: `tools/host_link/test_clock_persistence.py` injects failures at NVS open, both writes and commit, and checks handle cleanup. `tools/host_link/test_config.py` verifies epoch bounds, exact wire size and deferred save status. Browser tests cover UTC conversion, date validation and late replies after disconnect. Physical clock, network and timing acceptance remains pending; native layouts are rendered and checked with real LVGL host fixtures.

## Automatic NTP and local display time

Region, time zone and automatic NTP are configured in **Settings → Date & time**,
including from the Companion Settings panel. Authentication links here and returns
to its originating screen; it does not own regional preferences. The native screen
shows a live local clock and synchronization state without reentry. Manual editing
remains explicitly **UTC**. Header and Home format local time via
`sys_time_format_local`; `sys_time_format`, CLI and capture timestamps remain UTC.
TOTP uses Unix UTC seconds; random key generation and HOTP do not depend on NTP.

`time_sync_start` runs on normal boot, after storage/configuration. The P4 worker
uses a 4096-byte internal stack, background priority and the radio core. It keeps
one bounded pending job and copied snapshots; no network work occurs inside LVGL.
The worker holds power only around bounded SPI/NVS work and retries failed release
without admitting another job. NTP uses an existing Wi-Fi connection and never
enables a disabled radio. C5 delegates SNTP to ESP-IDF's `esp_netif_sntp` and exposes
copied samples; disable, fresh sync, network loss and region changes reconcile the
same SDK instance without spawning another task. Old callbacks are ignored after
retirement. Startup errors remain visible and can recover.

Defaults are automatic NTP enabled, Worldwide pool and UTC. The NVS namespace
`systime`, key `preferences`, contains a version-1 45-byte record: version, enable,
region, reserved zero, then a zero-padded IANA zone name `[41]`. Changing the region
selects a regional `pool.ntp.org` pool independently of the display zone. The
catalog has seven server regions and 40 named zones, including Brazilian zones,
UTC and common zones on every continent. `common/metadata/time_catalog.h` is the
shared source; IDs are append-only. POSIX future rules were taken from the installed
public-domain tzdata `2026f-rearguard` TZif footers; numeric abbreviations are
normalized for libc compatibility. This is a bounded catalog, not all IANA zones
or a geolocation service. Update the catalog when civil-time rules change.

Unknown/corrupt preferences and NVS read failures disable editing; explicit Reload
retries without replacing saved data with defaults. Writes check commit and restore
the previous zone on failure. Stored zone names survive catalog ordering changes.
After reboot the clock is estimated until NTP, a manual setting or Companion sets
it; saving a last epoch is not a battery-backed RTC. Regional NTP is ordinary SNTP,
not authenticated NTS, and availability/accuracy depends on the network.

The P4 polls C5 every 30 seconds and applies fresh UTC samples at most every
15 minutes. Samples older than two hours, malformed replies and exchanges taking
more than two seconds are rejected. Explicit Sync now requests one fresh SDK start
and waits up to 60 seconds for a new sample; it does not repeat that mutation on
lost replies. Preferences and synchronization expose separate checked tickets,
network errors, sample age and worker stack telemetry. UI polling preserves
edited form values and never turns a failed save into success.

### Shared time protocol (`0x17`)

Both hand-maintained SPI headers reserve these commands. Integers are little
endian; all public operations use the normal authenticated Host Link transports.

| Op | Request | Result |
| --- | --- | --- |
| `01 STATUS` | empty | 68-byte snapshot |
| `02 SAVE` | `[version=1, enabled=0/1, region ID, zone ID]` | snapshot with admitted ticket |
| `03 SYNC` | empty | snapshot with fresh-sync ticket |
| `04 CATALOG` | `[kind: regions=0/zones=1, offset]` | `[1,kind,total,offset,count]`, up to 8 `[id,region,length,UTF-8 name]` entries |
| `05 RELOAD` | empty | snapshot with preferences reload ticket |
| `10 NTP_CONFIG` (internal C5) | `[1,enabled,region,fresh=0/1]` | 24-byte C5 state |
| `11 NTP_STATUS` (internal C5) | empty | 24-byte C5 state |

P4 snapshot offsets: version 0; flags 1 (ready=1, busy=2, automatic=4,
Wi-Fi=8, SDK active=16, synchronized=32); region 2; zone 3; ticket `u32` 4;
completed ticket 8; signed job error 12; signed network error 16; age seconds 20;
minimum free stack bytes 24; zero-padded local date/time `[40]` at 28. Success
requires matching completed ticket, busy=false and job error zero.

C5 state offsets: version 0, enabled 1, region 2, connected 3, SDK active 4,
has sample 5, reserved zero 6–7, UTC epoch `u64` 8, age seconds `u32` 16,
signed SDK error 20. It is internal SPI state, not an unauthenticated browser API.

`test_time_sync.py` executes both production workers/adapters with SDK/NVS/bridge
fixtures, including startup/save/cleanup failures and malformed replies.
`test_time_settings_ui.py` executes and renders the production screen in portrait,
landscape and multiple palettes, including live updates, region/zone selection,
UTC edits, touch/buttons, Back context and timer failure. The WebUI clock tests
cover ticketed persistence and disconnect retirement. Actual radio/NTP exchange,
civil-time transitions on-device, power behavior and runtime stack remain hardware
acceptance items.
