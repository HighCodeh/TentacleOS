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

# Bluetooth Service Component Documentation

This component manages the Bluetooth Low Energy (BLE) functionality of the device using the Apache NimBLE stack. It provides a high-level API for initialization, lifecycle management, scanning, advertising, connection handling, and address randomization.

## Overview

- **Location:** `components/Service/bluetooth/`
- **Main Header:** `include/bluetooth_service.h`
- **Stack:** Apache NimBLE (via `nimble_port`)
- **Dependencies:** `nvs_flash`, `storage_assets`, `cJSON`, `esp_random`

## Saved advertising preferences

Companion WebUI reads the C5's saved generic advertisement name and peer limit,
using the same service that persists native preferences. It does not start the radio
just to read settings. Save completion is distinct from applying the values to an
already initialized NimBLE stack: disable/enable BLE to use the new preferences.
The wire getter returns the compiled limits so the browser does not assume them.
See [the Companion contract](../host_link/bluetooth-commands.md#2-service--radio-control).

## Device-follow samples

The C5 retains a synchronized bounded RSSI snapshot for the selected address,
independently of an optional local callback. Stop, host reset, teardown and scan
completion invalidate it. The P4 can read it using the checked service getter;
see [the wire contract](../host_link/bluetooth-commands.md#3-scan--device-tracker).
UI polling and Companion ownership integration are still pending. No hardware
tracking acceptance is claimed by the host snapshot tests.

## Boot and user preference

The C5 INIT, START, STOP and DEINIT commands use the same ownership handoff:
active scans/sessions reject the transition, otherwise MeshCore, Companion and
Meshtastic GATT owners are stopped before the generic BLE lifecycle runs. This
also makes Radio Off release an exclusive GATT owner. Lifecycle failures log
the command and original ESP error on the C5 before the SPI status conversion;
a successful configuration-file write does not imply a successful radio start.


Bluetooth defaults to off. P4 starts the C5 generic host at boot only when an
explicit enabled preference has been saved. Opening the Bluetooth menu neither
starts the radio nor changes the boot preference. Individual applications may
acquire BLE on demand and release their ownership on exit.

Use **Settings → Connections → Bluetooth** to edit power, name, visibility and
maximum clients, then choose **Save & apply**. The quick panel no longer owns a
Bluetooth switch. The [connection settings service](../connection_settings/README.md)
applies changes in a worker, rejects overlap and saves after success. Failures
remain visible and retryable; a storage failure distinguishes applied from saved.
The generic advertiser supports 1–3 clients; HID remains single-peer with its
existing pairing. Names use the scan response (up to 29 bytes).

P4 `config/ble.conf` stores `enabled` and `enabled_by_user`. Older files without
`enabled_by_user: true` load as disabled because earlier menu navigation could
persist `enabled: true` without an explicit choice. Enable Bluetooth once in
settings to save the new preference. No asset reinstallation is needed; this is
a config-reader migration in the P4 application.

## API Functions

### Initialization & Lifecycle

The service lifecycle is split into initialization (resource allocation) and start (execution).

#### `bluetooth_service_init`
```c
esp_err_t bluetooth_service_init(void);
```
Allocates resources and prepares the BLE stack.
- Initializes NVS.
- Initializes the NimBLE port.
- Configures GAP callbacks and loads persistent device configuration.
- Does **not** start the background task.

#### `bluetooth_service_start`
```c
esp_err_t bluetooth_service_start(void);
```
Creates a checked, pinned NimBLE host task and waits up to 2 seconds for
synchronization. A prior fault or completed stop triggers cleanup and a fresh
initialization. Failed allocation, task creation or synchronization unwinds
resources; incomplete cleanup remains owned for the next attempt.

#### `bluetooth_service_stop`
```c
esp_err_t bluetooth_service_stop(void);
```
On C5, stops the host while retaining initialized resources. A subsequent start
rebuilds the stopped stack. On P4, STOP releases the remote stack through DEINIT.

C5 runs the SDK's blocking stop in an owned worker, waits up to 3 seconds for it
and up to 500 ms for host exit. Timeout returns an error while retaining the
worker, host and synchronization objects. Another attempt resumes pending
cleanup; it never frees a still-running stack. An unresponsive SDK/controller
can still prevent shutdown and requires diagnosis on hardware.

#### `bluetooth_service_deinit`
```c
esp_err_t bluetooth_service_deinit(void);
```
Shuts down the stack and frees resources only after host exit is confirmed.
Host teardown and controller disable/deinit are tracked separately so retrying
a partial failure cannot deinitialize the host twice. HID registration is reset
when its underlying host is released. Concurrent lifecycle operations, active
scans and owned application sessions reject competing transitions.

#### `Status Checks`
- `bluetooth_service_is_initialized()`: Returns `true` while owned host/controller
  resources remain, including cleanup pending after an error.
- `bluetooth_service_is_running()`: Returns `true` only after synchronization and
  while neither faulted nor stopping. A host reset invalidates readiness and
  wakes pending start/scan waits; the next initialization can recover it.

### Scanning

#### `bluetooth_service_scan`
```c
void bluetooth_service_scan(uint32_t duration_ms);
```
Performs a blocking discovery procedure for 1–30000 ms. Results are stored in an
internal cache. The wait is bounded by the requested duration plus 2 seconds.
Timeout cancels discovery, discards partial results and marks the service for
reinitialization. Scan completion restores advertising only if it was requested
before scanning.

#### `Scan Results`
- `bluetooth_service_get_scan_count()`: Returns the number of unique devices found.
- `bluetooth_service_get_scan_result(uint16_t index)`: Returns a pointer to a `bluetooth_service_scan_result_t` structure containing name, RSSI, and MAC address.

### Sniffer & Tracker

#### `bluetooth_service_start_sniffer`
```c
typedef void (*bluetooth_service_sniffer_cb_t)(
    const uint8_t *addr, uint8_t addr_type, int rssi, const uint8_t *data, uint16_t len);

esp_err_t bluetooth_service_start_sniffer(bluetooth_service_sniffer_cb_t cb);
```
While the embedded Companion holds its AP lease, BLE discovery, passive monitoring
and RSSI tracking use a 20 ms scan window in a 100 ms interval (32/160 in
NimBLE 0.625 ms units), leaving airtime for the controlling Wi-Fi connection.
Without that lease, the existing NimBLE default scan parameters are retained.
This reduces advertisement sampling duty during Web control; it does not alter
packet decoding, session IDs or heartbeat deadlines. The lease is queried
atomically and cannot block the radio worker. Host coverage is in
`tools/host_link/test_ble_web_coexistence.py`; RF coexistence still requires
validation on the paired device.

Starts a passive BLE sniffer (raw advertisement capture). `cb` is invoked for each received advertisement with the advertiser address, address type, RSSI, and the raw advertisement bytes.

#### `bluetooth_service_stop_sniffer`
```c
void bluetooth_service_stop_sniffer(void);
```
Stops the BLE sniffer. The passive-monitor session uses
`bluetooth_service_stop_sniffer_checked()` and `ble_sniffer_stop_checked()`:
a controller cancellation failure retains the callback, buffers and C5 session.
The session watchdog retries cleanup, and P4/Companion STOP reports busy until
confirmed; a failed stop cannot admit another session. Discovery timeout similarly
retains its scan/lifecycle guard while retrying controller cancellation every
100 ms, instead of announcing an idle radio while scanning continues.
Legacy void stop callers detach their callback and mark the service faulty on
cancellation error, so released caller buffers cannot receive new callbacks and
the next initialization requires controller recovery. Checked callbacks run
outside the session-manager mutex. Fault-injection tests cover cancel failure,
retry, successful final acknowledgement and rejected reentry in
`test_ble_web_coexistence.py`, `test_checked_session_stop.py`,
`test_session_ack.py` and `test_stream_session.py` under `tools/`.

On the integrated P4 build, the service proxies stream callbacks from the C5
through the SPI polling task. C5 receives advertisements through the NimBLE host
task; neither callback runs in an ISR. Both application sniffers use
`xTaskCreatePinnedToCoreWithCaps`: their stack and packet storage are in
PSRAM while the SDK task control block and queue control are internal.
Allocation, task creation and service-start failure unwind all acquired
resources. Stop detaches late packet producers before releasing queue storage
and uses the matching SDK task deletion API. The Exposure view permits reset
and empty-result queries before initialization, checks mutex allocation, and
leaves a failed start retryable. These are covered by
`tools/highboy/tests/test_ble_ui_lifecycle.py`, including the C5 path that formerly
passed a PSRAM TCB to `xTaskCreateStatic` and asserted on the device. Mocks do not establish RF capture
quality. UI BACK uses the router's close hook once for detection screens.

C5 enables the advertisement stream when binding a valid session and disables
it on stop, session loss or failed startup. A running NimBLE scan alone does not
enable the bridge stream; omitting this gate left the P4 frame count at zero.
The lifecycle test checks stream ownership through repeated session cleanup.

#### `bluetooth_service_start_tracker`
```c
typedef void (*bluetooth_service_tracker_cb_t)(int rssi);

esp_err_t bluetooth_service_start_tracker(const uint8_t *addr, bluetooth_service_tracker_cb_t cb);
```
Starts RSSI tracking for a specific BLE device (6-byte `addr`). `cb` is invoked with the RSSI of the tracked device on each update.

#### `bluetooth_service_stop_tracker`
```c
void bluetooth_service_stop_tracker(void);
```
Stops the RSSI tracker.

### Advertising Management

#### `bluetooth_service_start_advertising` / `stop_advertising`
Standard connectable advertising using the configured device name. Advertising restarts on disconnection only while advertising remains requested.

### Connection Management

#### `bluetooth_service_connect`
```c
esp_err_t bluetooth_service_connect(const uint8_t *addr,
                                    uint8_t addr_type,
                                    int (*cb)(struct ble_gap_event *event, void *arg));
```
Initiates a BLE connection to a remote device. `addr` is the 6-byte target address, `addr_type` its address type, and `cb` a GAP event callback that receives connection events for this link.

#### `bluetooth_service_disconnect_all`
```c
void bluetooth_service_disconnect_all(void);
```
Terminates all active GAP connections.

#### `bluetooth_service_get_connected_count`
```c
int bluetooth_service_get_connected_count(void);
```
Returns the number of currently connected peers (tracked internally).

### Address Management

#### `bluetooth_service_get_mac`
```c
void bluetooth_service_get_mac(uint8_t *mac);
```
Copies the 6-byte current identity address into the provided buffer.

#### `bluetooth_service_get_own_addr_type`
```c
uint8_t bluetooth_service_get_own_addr_type(void);
```
Returns the current address type (e.g., Public, Random Static) used by the stack.

#### `bluetooth_service_set_random_mac`
```c
esp_err_t bluetooth_service_set_random_mac(void);
```
Generates and sets a new **Random Static Address**. This stops active advertising and switches the address type to `BLE_OWN_ADDR_RANDOM`.

### Power Management

#### `bluetooth_service_set_max_power`
Sets TX power to `ESP_PWR_LVL_P9` (+9dBm) for advertising and connections.

### Configuration & Persistence

#### `bluetooth_service_save_announce_config`
```c
esp_err_t bluetooth_service_save_announce_config(const char *name, uint8_t max_conn);
```
Saves the main device announcement settings (Device Name) to `/assets/config/bluetooth/ble_announce.conf`.

#### `bluetooth_service_load_spam_list`
```c
esp_err_t bluetooth_service_load_spam_list(char ***list, size_t *count);
```
Loads a list of beacon names/payloads from `/assets/config/bluetooth/beacon_list.conf` used for specific application logic (e.g., spam functions).
- **Memory:** Allocates an array of strings. The caller **must** free this memory using `bluetooth_service_free_spam_list`.

#### `bluetooth_service_save_spam_list`
```c
esp_err_t bluetooth_service_save_spam_list(const char * const *list, size_t count);
```
Saves a list of strings to the beacon configuration file.

#### `bluetooth_service_free_spam_list`
```c
void bluetooth_service_free_spam_list(char **list, size_t count);
```
Helper function to safely free the memory allocated by `bluetooth_service_load_spam_list`.

## Internal Implementation Details

### C5 memory placement and exclusive GATT lifecycle

The scan-results cache is allocated explicitly in PSRAM on first generic host
initialization, before semaphores or the radio start. Failure returns NO_MEM;
there is no internal-RAM fallback. The bounded cache remains allocated for the
boot because result readers can outlive radio teardown. Host/controller task
stacks and synchronization objects remain internal. Ready logs report internal
free bytes, largest block and PSRAM separately.

Companion, MeshCore and Meshtastic check host task creation and unwind failed
GATT registration. Stop retains ownership on failure, waits for host-task exit,
and retries host and controller teardown separately. A successful host teardown
is never repeated after a controller failure. These paths are covered by the
BLE lifecycle host tests; hardware interoperability must still be retested.



Tracker and Skimmer allocate worker stacks in PSRAM with internal TCBs through
`xTaskCreatePinnedToCoreWithCaps`. Stop requests exit and waits up to three
seconds; only the caller deletes the completed worker and its storage. Timeout
retains the handle and prevents reentry. Sniffer startup failure takes the same
completion path. Result tables and mutexes remain bounded and boot-retained.
The standalone BLE Scanner uses an internal stack because it saves to flash;
results cannot be freed while its worker is still scanning/saving.

`python3 tools/bluetooth/test_dynamic_lifecycle.py` fault-injects task, mutex and
PSRAM failures and verifies stop timeout/retry/reentry using production functions
with host mocks. This does not replace hardware heap/stack measurements.

### Connection Tracking
The service maintains an internal array (`connection_handles`) of active peers. This is updated via `BLE_GAP_EVENT_CONNECT` and `BLE_GAP_EVENT_DISCONNECT` in the GAP event handler to allow mass disconnection and status reporting without relying on private NimBLE headers.

### Event Handling
- `BLE_GAP_EVENT_DISC`: Parsed advertisement data to populate the scan results cache.
- `BLE_GAP_EVENT_DISC_COMPLETE`: Signals the completion of the scan via a semaphore.
- `BLE_GAP_EVENT_CONNECT/DISCONNECT`: Logs events and manages the connection tracking list.

### Configuration Files
- `assets/config/bluetooth/ble_announce.conf`: Device name and connection limits.
- `assets/config/bluetooth/beacon_list.conf`: Payload list for BLE spam functions.

## Integrated HID and radio ownership

C5 HID supports keyboard and mouse input reports with separate report IDs and
report-reference descriptors. HID services must be registered before starting
the NimBLE host; repeated registration in the same lifecycle is idempotent.
The implementation advertises Report Protocol rather than providing Boot
Protocol. Service ownership must be released before another BLE application,
including Muse pairing or host-link BLE, takes over the stack.

P4 scanning workers remain pinned to `SYS_CORE_RADIO` using `sys_prio.h`.
HID interoperability, pairing and switching between owners require device tests.

The native mouse UI calls `ble_hid_send_mouse()` on P4. The bridge sends the
buttons, signed X/Y deltas and wheel to `SPI_ID_BT_HID_SEND_MOUSE`; C5 dispatches
them to the NimBLE HID mouse report. The companion screen starts host-link BLE
on demand and marks the session linked only after
`host_link_sec_is_authenticated()` succeeds. Its [v2 pairing](../host_link/pairing.md) uses ephemeral X25519, transcript-bound
PSK proofs and a physical code-confirmation flow before authentication.

The [remote GATT explorer](../gatt/README.md) now scans real targets, discovers
remote services/characteristics and reads permitted attributes through C5.
Its P4 UI uses a background worker and bounded snapshots. C5 performs operations
on its NimBLE queue, rejects competing radio operations while owned, expires the
connection lease and releases NPL resources before port deinitialization.
The previous static reference catalog and C5 JSON-only result path are replaced.
Device interoperability and the physical integration matrix remain unverified.

## BLE advertising device catalogs

The existing BLE advertising generators use the [device catalog](DEVICE_CATALOG.md)
for Fast Pair, Samsung Watch/Buds and Apple Proximity Pair. The catalog documents
upstream attribution, packet compatibility and the offline regression command.

## Screen shutdown on High Boy

Sniffer, tracker, skimmer, exposure, device tracking, spam, flood and keyboard
screens register their stop functions with the UI manager. Stop now runs on
normal navigation, shutdown and application handover, rather than relying only
on BACK or a later timer tick. The affected passive/session screens remove their
timers, stop their operation and request BLE deinitialization; a failed shutdown
is logged. Keyboard shutdown also removes both UI timers.

The standalone scanner releases a stack it initialized after copying the scan
results, including startup failure. A stack already initialized by another user
is retained. C5 refuses generic STOP/DEINIT during an active session or async
scan, preventing late cleanup from tearing down an operation that now owns BLE.
HID DEINIT stops advertising/connections and releases the generic stack/service
table when idle. The P4 cached running indicator is cleared after successful
deinitialization. Radio settings remain an explicit persistent control.

The advertiser waits for its startup worker to finish before teardown; it no
longer launches an independent stop task that can race the next screen. Mouse
cleanup removes both timers and releases HID, except when moving between its
pairing and control screens, which intentionally share the connection. C5
clears advertising intent and old scan callbacks during deinit. Routine BLE
startup/result-list diagnostics are DEBUG to preserve P4 flash space.

## Lifecycle regression validation

- `python3 tools/bluetooth/test_lifecycle.py` compiles production C5 lifecycle
  functions with threaded host/controller fakes and ASan/UBSan. It covers allocation,
  task creation, synchronization, reset, stop timeout, phased teardown retry,
  scan timeout and repeated init/start/stop/deinit.
- `python3 tools/bluetooth/test_settings.py` checks boot preference migration and
  SPI lifecycle timeouts without lengthening status polling.
- [Connection settings validation](../connection_settings/README.md#validation-and-deployment)
  covers apply/save failures, overlap, settings UI and C5 configuration rollback.
- `python3 tools/bluetooth/test_screen_cleanup.py` covers timer/operation cleanup
  and repeated screen stops.
- `python3 tools/highboy/tests/test_ble_ui_lifecycle.py` covers application worker
  allocation and advertisement-stream ownership.

These are host regressions, not device qualification. Build and update both C5
and P4 for the paired lifecycle change. Validate cold boot off, explicit on/off
across reboot, repeated entry/exit, HID/GATT handover and recovery after a real
controller or SPI error on hardware.

## Companion advertisement monitor

The WebUI opens the existing C5 BLE sniffer (`BT/0x61`) through the P4 owned
Host Link stream adapter. START returns a session ID; the browser sends periodic
session heartbeats and queues STOP after pending commands. Closing or losing the
transport drains outstanding work; the existing P4/C5 watchdogs retire abandoned
sessions. Failed STOP remains retryable. This observes advertisements, not BLE
connection traffic, with the native 31-byte payload limit.

The browser retains the latest 128 records and renders at one-second intervals.
It shows address, address type, signed RSSI and hexadecimal advertisement bytes.
Counts describe received transport records, not every over-the-air packet; native
queues can drop frames. The parser rejects malformed lengths and address types.
Host/browser fixtures cover bounds, pending START, lost acknowledgement, retryable
STOP and disconnect without offline requests. Physical radio and visual acceptance
remain pending.

### Exposure beacon view

The Companion exposure view filters that owned advertisement stream for service
UUID `0xFD6F`, in Service Data or complete/incomplete 16-bit service UUID lists,
matching the native `exposure_notification.c` parsing criteria. Classification
happens in the browser using the actual C5 advertisement bytes; it does not start
a second scanner or allocate a second C5 device list. Up to 100 addresses are
retained, refreshed on a match and expired after more than 60 seconds without a
received match while the view polls. Repeated addresses update their RSSI.
The view reports matching frames, retained addresses and capacity drops. A match
is a protocol signature, not a medical diagnosis or proof of exposure. The shared
monitor cancellation/heartbeat lifecycle applies. Parser, deduplication, TTL and
capacity checks have host tests; physical beacon acceptance remains pending.

### Detector start contract

Tracker/skimmer detector starts return `bool`, unlike the ESP error-returning
sniffer. The C5 dispatcher admits a detector session only after `true`; `false`
returns an error without opening a session. If session creation fails after start,
the existing rollback stops that detector. `tools/bluetooth/test_detector_dispatch.py`
executes both production dispatcher cases and the session helper with sanitizer
checks for service failure, detector failure, success and rollback. This does not
validate the detector heuristics or complete their WebUI integration.

### Synchronized detector snapshots

`tracker_detector_snapshot` and `skimmer_detector_snapshot` copy the result list
while holding the detector's list mutex. Callers supply bounded storage; no
scanner-owned array pointer escapes. An insufficient capacity returns
`ESP_ERR_INVALID_SIZE` and the required count without a partial copy. A lock
timeout returns zero count/inactive outputs and `ESP_ERR_TIMEOUT`, so callers must
check the error instead of interpreting it as an empty successful scan. Before
initialization, the snapshot is empty and inactive. These accessors are a basis
for the explicit result transport; their addition alone does not expose a WebUI
detector. `tools/bluetooth/test_detector_snapshot.py` executes the production
functions under sanitizers with lock failure, capacity, copy-isolation and empty
cases. It does not emulate the radio or prove task scheduling on hardware.

### Companion detector results

Bluetooth command `0x7c` reads one tracker (kind 0) or suspicious-module (kind 1)
record using a six-byte request: kind, little-endian session ID, index. The
10-byte reply header contains version 1, kind, active flag, count, index, valid
flag and session ID. A valid reply is 97 bytes, adding address/type, signed RSSI,
age in milliseconds, tracker type, 32-byte name, 32-byte reason and ten sample
bytes. Session identity and detector operation are checked around the synchronized
snapshot. The temporary native record array uses checked PSRAM allocation and is
freed on every exit. New detector starts reset the result count under the mutex.

The Companion views show up to 50 records and label matches as heuristics.
They serialize start/read/stop, reject stale replies, retain the last successful
refresh on errors and stop on close or session expiry. A traversal is a sequence
of consistent records, not an atomic full-list snapshot. Validate the native wire
with `python3 tools/bluetooth/test_detector_wire.py`; browser parsing and
cancellation are covered by `tests/ble_detector.test.mjs` in Companion Web.
These host tests do not establish RF detection accuracy or hardware acceptance.
