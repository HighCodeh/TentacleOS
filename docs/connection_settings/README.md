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

# Connection settings

P4 `Service/connection_settings` owns asynchronous changes to the C5 radios and
persistence of the user's preferences. Controls live at **Settings → Connections
→ Wi-Fi / Bluetooth**. Holding UP on Home or the main menu also opens quick Wi-Fi
and Bluetooth switches. This gesture does not open the panel in submenus or lists.
Select the radio with LEFT/RIGHT in the top row and press OK to toggle it. These
switches use the same asynchronous service and persist only after application;
names, passwords, visibility and client limits remain unchanged. Filled radio icons reflect the confirmed C5 runtime state, not saved boot
preferences. A question mark means the state is unknown; dimming also indicates
an in-flight request. A background query uses the existing `SYSTEM_STATUS`
response, validates its size and flags, and expires observations after three
seconds. Failed queries invalidate the observation immediately. UI getters never
perform SPI calls. Bluetooth is considered on while its host/controller remains
initialized, even when not ready for operations. Progress, apply failures and save failures appear as notifications.
BACK saves radio/AP/BLE edits automatically and waits for completion; failures leave the draft open for retry. Programmatic navigation can detach the panel while a queued request finishes.

## Deferred hotspot preferences

`connection_settings_store_wifi()` queues a persistence-only Wi-Fi request for
Companion editing. It shares the single-request gate with live Wi-Fi/BLE changes,
but does not call the C5, stop the AP, change channels or invalidate measured
radio state. The worker writes a caller-owned snapshot through the storage API;
only a successful write publishes the new master configuration. Failure retains
the previous preferences. Completion has `has_result=true`, `is_applied=false`
and the persistence error; acceptance alone is not a saved result.

The configuration is intended for the next restart/configuration sync, not a
live AP change while the browser uses that AP. The Companion editor uses the authenticated request/status contract documented
in [Wi-Fi commands](../host_link/wifi-commands.md#deferred-hotspot-preferences-0x770x79). Host fault-injection tests
cover overlap, unchanged radio calls/state, failed writes and later publication.

## Controls

| Menu | Settings |
| --- | --- |
| Wi-Fi | Radio on/off; network name (1–32 bytes); hotspot password (empty for open, otherwise 8–63 bytes); maximum 1–8 clients; gateway; country/region |
| Bluetooth | Radio on/off; device name (1–29 bytes); maximum 1–3 clients; Visible advertising on/off |

Names and AP/BLE settings remain drafts until **BACK** saves and exits. The Radio row shows
the confirmed C5 state; an unapplied change is explicitly shown in the status
row as `Off after saving` or `On after saving`. With no edits, application-driven radio changes
are reflected automatically. The quick switch toggles the confirmed runtime state
and refuses to guess when it is unknown. Saved boot preferences remain separate;
observing a runtime change does not overwrite configuration.

BACK applies and persists edited values automatically. A failed save stays on the screen; BACK retries. The
password editor masks its input; the list only shows a mask or Open network.
**Wi-Fi → Connect to network** opens AP discovery from the Wi-Fi tools menu. The Wi-Fi name/password/client limit refer to
the Highboy's own access point, not credentials for a selected external network.
Selecting a known secured network reuses its saved password, including after a
radio off/on cycle. New networks open the keyboard; failed connections offer
password editing. Credentials are retained on C5 only after a successful join
with an IP. See [saved-network connections](../wifi/README.md#connection--management).

The BLE limit applies to the generic connectable advertiser and is bounded by
the C5 NimBLE build limit. HID keeps its existing single-peer connection and
pairing behavior; it uses the configured device name. Dedicated application
profiles retain their own connection/security policies. No Bluetooth PIN option
or pairing-policy change is introduced. The 29-byte name fits in the legacy
scan-response packet including its AD header.

## Wi-Fi region

**Settings → Connections → Wi-Fi → Region** reads the actual C5 country. The
same screen exposes **Deauth type**; the selected value is persisted with the
Wi-Fi configuration and is used by every deauthentication entry point.
LEFT/RIGHT cycles the 45 ESP-IDF v6.1 entries; the footer shows the country name.
**OK** applies the selection; **BACK** first cancels an unapplied region draft.
This explicit apply is independent of the existing BACK-to-save AP settings.
A missing/stale C5 observation displays Unavailable and disables region edits.

The shared settings worker copies the requested country, confirms SDK readback,
and reports progress, success or error. Its cache expires after three seconds;
a generation check prevents an older query from replacing a pending/new result.
Closing the screen does not cancel a mutation already sent to C5. Reopen to read
the confirmed country; an uncertain result is never replayed automatically.

C5 uses the validated country-code API and persists the selection in SDK NVS
with automatic country adoption disabled. P4 SD settings/config sync do not
replace it. Startup preserves the installed country; no country is hardcoded.
The SDK country determines available channels, while operation-specific and
DFS restrictions remain in force. `01` means World safe, not all channels.

Changing region returns busy during an active scan/session, promiscuous capture,
channel hopping, temporary hotspot ownership or an associated station uplink.
An active radio must use a 20 MHz channel from 1–11 so a country change cannot
strand the existing AP on a disallowed channel. Stop the conflicting operation
or disable Wi-Fi first. SDK/readback failure attempts to restore the previous
country; an unconfirmed change reports failure and requires a fresh query.

The Companion Wi-Fi panel has the same region editor over embedded WebUI, BLE
and USB. It reads the catalog from C5 and displays confirmed channel availability.
Closing/disconnecting ignores late replies and drains pending work before the
interactive gate is released. UART provides `wifi region`, `wifi region list`
and `wifi region BR`. See the [wire contract](../host_link/wifi-commands.md#wi-fi-region-0x680x6a).

## Ownership and failures

The UI owns its draft, keyboard and LVGL refresh timer. Both screen IDs register
a close hook; DELETE is an idempotent fallback. BACK remains available during
application or failure. The Service owns the copied request and worker, so it
can complete after navigation without retaining or calling a screen object.

One request runs at a time. Request data and the worker stack use explicit PSRAM;
allocation/task failure releases ownership and reports failure. Snapshot updates
use an internal critical-section lock. SPI, radio lifecycle and filesystem work
run outside LVGL. Results have a revision so a screen can consume completion.

Wi-Fi settings validate and apply on C5 before persistence. The driver is stopped
when necessary, AP configuration/IP are applied, and radio state is restored to
the requested on/off value. Failure attempts to restore the previous AP/IP and
running state; rollback failures are logged. An active scan, application session
or promiscuous capture rejects a conflicting settings request.

Bluetooth applies deinit, checked config save, start if enabled, and advertising
if enabled and visible. Lifecycle failures remain retryable; resources retained
by a timed-out SDK stop are not freed prematurely. See the
[Bluetooth lifecycle](../bluetooth/README.md#initialization--lifecycle).

After an application command succeeds, P4 queries C5 again (bounded retries) and
requires the requested state before updating/saving configuration or reporting
success. BLE off requires both host/controller released, not just stopped
advertising. A mismatching or unavailable readback reports failure and preserves
the boot preference. The existing status poller also refreshes header icons.

P4 updates and saves the canonical config only after successful radio application.
A failed P4 SD save leaves the applied in-memory values intact and reports
**Applied; save failed**. Press BACK again to retry persistence. Radio/application
failures report failure without saving a new boot preference. Success/error
results pair an ESP log with the configured LED signal.

## Persistence and boot

P4 `config/wifi.conf` and `config/ble.conf` on SD hold user preferences. Wi-Fi
uses its existing AP/client config structure; BLE stores `name`, `max_conn`,
`advertising`, `enabled` and `enabled_by_user`. Legacy implicit BLE-on files load
as off until an explicit save. The Wi-Fi reader also accepts the flat factory
AP config; the BLE reader accepts its legacy `ssid` name field.

P4 boot applies the loaded Wi-Fi config and BLE announcement config to C5. BLE
only starts when explicitly enabled. Entering the BLE application menu does not
change that preference; applications can acquire BLE on demand. Existing Wi-Fi
application-menu auto-enable behavior remains unchanged.

Background config sync skips the two radio configs already applied by boot,
preventing factory assets from overwriting user settings. Explicit config-sync
pushes serialize the current P4 radio preferences. C5 config writes check write,
flush and close before replacing the previous file.

## Validation and deployment

`connection_settings_store_ble()` stores a validated master preset without
stopping, starting or querying the radio. Like deferred Wi-Fi storage, it shares
the service's pending-request exclusion and reports persistence through status.
The global preset changes only after checked snapshot persistence succeeds;
failed writes retain the prior name, visibility and radio preference. This is
the service path used by the Companion BLE preset adapter and browser form.
The browser polls a save ticket before reporting success; visibility is saved
separately from live advertising start/stop. The active radio is not restarted.
`tools/host_link/test_ble_preset.py` checks payload bounds, preserved enabled
state, failed persistence and rejection of stale operation tickets using the
production adapter with service doubles.

Host regressions (not hardware qualification):

- `tools/highboy/tests/test_wifi_region.py`: real SDK-facing service, SPI handler,
  P4 decoder and UART routing with explicit SDK/transport fakes; catalog bounds,
  busy states, malformed replies, partial failure/readback and rollback.
- `companion_web/tests/wifi_region*.test.mjs`: catalog/response decoding, single
  mutation, failed confirmation, close/disconnect and delayed completion.

- `python3 tools/bluetooth/test_connection_settings.py`: request allocation/task
  failures, overlap, radio errors, SD-save errors, on/off and visibility behavior.
- `python3 tools/bluetooth/test_connection_backend.py`: C5 live AP changes,
  full-length SSID, client/auth settings, rollback and interrupted file writes.
- `python3 tools/bluetooth/test_announce_settings.py`: generic BLE connection
  cap, packet-size budget, advertisement errors and configured HID name.
- `python3 tools/highboy/tests/test_connection_settings_ui.py <keyboard-test-dir>`:
  real LVGL menus in 240×320/320×240 and two themes, drafts, masking, failed apply,
  failed save/retry, background completion and screen re-entry. First run
  `test_keyboard_ui.py` with the same directory to build host LVGL.
- `python3 tools/highboy/tests/test_dropdown_ui.py <keyboard-test-dir>`:
  real LVGL quick switches, retained settings, pending/failure feedback, closing
  during application, modal input and layout in both orientations. Reopening
  recalculates panel spacing for the current orientation.

The region selector has passed the targeted service, UART, SPI, browser and
native LVGL fixtures; inspected renders cover both orientations and themes.
These tests use SDK/transport fakes. The complete firmware build/test gate and
physical region application/reboot validation remain pending for this change;
no new image has been flashed for the selector.

Initial deployment of connection settings requires both P4 and C5 applications.
Restoring the quick-panel controls only updates P4 when that C5 backend is already
installed. The region selector requires both updated applications and the rebuilt browser bundle embedded in the C5 application; no SD assets are required. Hardware validation
remains necessary for on/off across reboot,
real AP connections with the new password/client limit, BLE visibility and HID
pairing, and a failed/retried operation over the physical SPI bridge.

The deep-sleep screen only identifies a radio as the blocker when a fresh C5
observation confirms that it is on. Otherwise it reports the board-service
admission reason (unavailable board state, amplifier/haptic output, unsupported
sleep, bridge maintenance, request timeout or another C5 operation). An idle
request rejection alone is not evidence that Wi-Fi/Bluetooth is enabled.

This runtime-state correction uses the existing four-byte system-status contract;
only P4 needs updating on the paired firmware. Host tests include retained BLE
initialization, stale/truncated/failed responses, successful commands with a
mismatching readback, and runtime state differing from saved preferences.
