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

# Stock-app validation and arrival acceptance

## Console/UART validation

The registered `quartermaster` console command and simulator terminal now share
the production parser/dispatcher. Seventeen native suites pass, including direct
calls through console registration, command bounds, redacted replies, allocation
failure, asynchronous admission, repeatable pause/resume and console ownership.
Drive, native UI, upload, receiver and node fixtures verify that foreign stops,
Companion disconnect/lease expiry and native view exit preserve console-owned work.
The embedded Companion accepts console owner 3 as read-only; owner 2 remains idle.
All 1,939 embedded Companion tests pass, including nineteen Quartermaster tests
and generated bundle verification.

All seven simulator scenarios passed: drive controls, GPS loss, home navigation,
uploads, receiver recovery, Biscuit and console. Their finalized sessions pass
independent checks for located/unlocated observations, alerts, radio records and
aircraft positions. The console scenario exercises continued
recording/alerts during navigation, invalid/overlong input, idempotent pause,
saved-log upload, receivers, Biscuit pairing and return to recording. Its upload
deliberately waits six seconds; subsequent stages wait for asynchronous completion
with a sixty-second overall deadline. These are
synthetic records and service receipts. No computer radio or live upload is used.

The console editor completion check is included in the focused CI workflow.
Use [CONSOLE.md](CONSOLE.md) for commands and simulator launch instructions.
Physical UART/USB serial, GPS, SD, RF and provider acceptance remain unverified;
the complete upstream test gate is not represented by these focused checks.

## Upstream sync

The current source incorporates official `dev` commit
`8e530dc99e48c88372d477961d87b8b71d7eb998`. On 2026-12-27 the Windows simulator
build, sixteen native suites, all 1,938 embedded Companion web tests (including
eighteen Quartermaster tests), paired SPI contracts, connected passive scans and
SDR lifecycle fixtures passed. Drive controls, GPS loss, home navigation,
simulated uploads, receiver recovery and Biscuit mode also passed in the
simulator. Their eight finalized sessions contained 260 located observations,
20 unlocated observations, 56 alerts, 147 radio records and 65 aircraft positions.
These are synthetic fixtures, not RF captures or live upload results.
The node command IDs are now `0x6B` / `0x6C`; both processors must be updated
together. The complete upstream test gate was not run. Use the current fork CI
run and its attached artifacts for paired firmware build evidence; the earlier
preview package is not a build of this sync.

## Earlier preview validation

Software checks were run on Windows on 2026-12-20 against the native app based
on official `dev` commit `f2848e37b1502b3c82f28ba5e9e6530bc37bea61`.
No Highboy was connected and neither processor was flashed. Host mocks and
successful compilation do not establish physical receiver, GPS or SD behavior.

| Check | Observed result |
| --- | --- |
| Stock P4 / C5 | Both ESP-IDF v6.1 applications compiled and linked in the normal firmware projects, including application, bootloader, partition table and assets |
| Native test suites | Sixteen passed, including the node codec and production P4/C5 node workers, production receiver worker, upload reply/logbook, production C5 HTTP worker, production P4 upload worker, recorder/storage/GPS, 1,945 alert-reference cases, legacy radio core, shared renderer, native service, native lifecycle wrapper, real Host Link handler, home navigation/credential UI and NVS preferences |
| Service lifecycle | Copied capture/GPS hints; BLE byte order and stale callbacks; pause/resume; Quiet; foreign radio ownership; allocation, SD, capture and write failures; disconnect/lease expiry; delayed BLE shutdown before resource release |
| Native UI | Portrait entry from either orientation and restoration; boot replay; eight-selection home navigation during recording; masked key edit/save/remove/cancel; theme changes; save/cancel; wait for cleanup; foreign owner; screen allocation failure; idempotent stop |
| Host Link | Real cJSON handler serialization, summary/alert/device paging, control mapping, invalid requests, bounded output, busy ownership and allocation failures |
| Companion adapter | Eighteen Node.js tests passed, including theme/node contracts and live theme switching, receiver validation/routing/ownership, saved-log controls, progress/cancel and live drive status during upload failures, validated replies/controls, save-on-close, read-only native-owner close, disconnect dismissal and failed-save visibility, credential validation/redacted responses, key-form save/remove/failure, home navigation without a stop command and live status when key storage fails |
| Static compiler evidence | Six build-evidence unit tests passed, including Windows compile-database paths; runtime heap/stack measurements remain pending |
| Simulator control exercise | All eight home selections while recording, alerts during navigation, key edit/remove/cancel, Start, Quiet, pause/resume, save confirmation/cancel, idle baud change and a second session passed |
| Independent file validation | Home exercise: 50 located rows and ten alerts. Control exercise across two sessions: 30 located rows and six alerts. GPS-loss session: 20 unlocated observations, zero located rows and four alerts. No stock-profile radio records or credential values were exported |
| Upload exercise | Three simulated provider receipts, rejected credentials, rate limit, network/reply errors and cancellation while observations and alerts continue; no provider requests are made |
| Connected passive scans | Actual scan function tested with STA/APSTA, failures, band mismatch and foreign AP ownership; connected paths do not stop/reconfigure the radio |
| Artwork | Original source hashes retained; 46 frames, 5,700 ms; converted GIF 247,234 bytes |
| Visual inspection | Home, Drive, Settings, Keys, masked key editor and long-evidence Alerts at 240 × 320; host layout checks verify label bounds. Source screenshots contain synthetic data |

The workflow builds the **stock** `firmware_p4` and `firmware_c5` targets and runs
the native/Companion tests and export checks. Consult the actual run for its
result; configuring a workflow does not establish that CI passed. Each prepared
package includes exact binary sizes/hashes and static memory/compiler evidence
in `manifest.json` and `firmware/*/build-evidence.json`.

Local build fixes retain exact dependency/hash guards and normal partition
layouts. LF SDK/component checkouts avoid Windows newline transformations;
response files avoid command-length limits, private interpreter include paths
are portable in those files, and the asset converter checks its pinned script
with Python SHA-256. No source or signature verification is disabled.
Upstream warnings remain visible in build logs; this is not a warning-free
claim or a measurement of device performance.

## Implemented versus outstanding

The native launcher entry, eight-selection home menu, wardrive app, stock service adapter,
Companion firmware commands, embedded browser controls and the console/UART
adapter are implemented.
The original boot animation requires the matching P4 assets installation.
Stock charging/power services are retained. Settings → Keys persists upload
credentials in NVS with masked replacement/removal. The simulator only models
set/unset flags; no real credentials are required for its tests.

Saved-log browsing and explicit uploads to WiGLE, WDGWars and Wardrift are
implemented in the native app, firmware services and embedded Companion adapter.
The simulator uses synthetic service receipts and no networking. All live-service
acceptance remains unverified because no real credentials or authorized real
records were supplied. Wardrift follows the existing Quartermaster endpoint and
receipt contract; an independently verified public server schema was unavailable.
The existing platform TLS time-validation limitation is documented in the app guide.

Separate online key validation, historical statistics, standalone Recon and
managing a fleet of external nodes from Highboy remain unimplemented. Highboy's
JCMK and Biscuit Wi-Fi satellite modes are implemented with the documented protocol limits. Presence of a home card is not
a complete Cardputer feature-parity claim.

Quartermaster's LoRa/RTL-SDR pages, receiver workers, shared-session logging,
Host Link pages/actions and embedded Companion controls are implemented. Sixteen
native suites and eighteen Quartermaster WebUI tests pass. The native SDR worker
also passes seventeen fault-injected lifecycle cases, including configured IQ
pull, tuner rejection, power settling, drops, automatic/manual gain requests,
gain failure and cleanup retry. GUI tests cover
receiver pages, status/error label bounds and aircraft paging. Service tests
verify radio-event GPS association, pause and storage-write failure.

The stock radio exercise passed with **70 geotagged Wi-Fi/BLE rows, 14 alerts
and at least 140 radio records** in one session. Simulated USB failure/retry kept
observations and alerts advancing. These fixtures do not prove generic
RTL2832U/R820T2 compatibility, LoRa interoperability, USB power stability or
sustained 2 MS/s throughput on Highboy. IQ/SD queue loss remains visible.

External Companion client source was not present in the checkout. Its dedicated
Quartermaster screen remains an implementation item. The embedded adapter uses
the common Web/BLE/USB interface, but physical transport sessions, radio
contention and disconnect timing still require a device. A source fixture is
not a parity claim for an untested external client.

## Aircraft positions and tuning validation

The portable decoder passes published even/odd CPR reference vectors in both
arrival orders, 10-second pair expiry, 15-second position expiry, timer rollover,
ICAO isolation, mixed altitude-family rejection, surface-frame invalidation,
longitude-zone boundary rejection, cache eviction, southern/date-line/polar
fixtures and CRC rejection. Tuning tests cover both bounds, four steps, preset
selection, remembered spectrum frequency, fixed ADS-B tuning and the gain cycle.
Native UI checks exercise the controls page and signed coordinate label bounds.
Shared Host Link and embedded adapter tests cover new actions, position fields,
invalid coordinates/ages and busy-owner rejection. Seventeen native SDR lifecycle
cases include accepted gain requests and error cleanup; these mocks do not
prove tuner register writes on a connected dongle.

Six full simulator scenarios produced eight finalized sessions with 315 located
Wi-Fi/BLE rows, 20 unlocated observations, 67 alerts, 294 radio records and 130
aircraft positions. The radio exercise includes controls, USB failure/retry and
continuing observations/alerts. Session timestamps and scheduler timing can
change exact packet counts. Aircraft and receiver coordinates are separate JSON
objects and the export validator checks their bounds independently.

## Arrival acceptance

1. Identify delivered board/silicon/flash and battery revisions. Obtain vendor
   recovery images and back up both processors, layout and active application.
2. Use the existing guarded stock deployment workflow after those checks. Match
   P4/C5 versions and install the P4 assets for the boot GIF. Confirm restoration.
3. Open Apps → Quartermaster, skip/replay boot, exercise all keys and pages,
   change stock themes, and enter/exit from both orientations. Repeat entry/exit
   around running, paused, saving and failed sessions; inspect for stale timers.
4. Verify GPIO12/UART3 on the delivered board, then connect GPS TX, 3.3 V and
   GND. Leave GPS RX/PPS unused. Test ATGM336H NMEA, each intended baud, outdoor
   fix, stale/invalid data, antenna loss and reconnection.
5. Compare known 2.4/5 GHz access points and BLE beacons with an independent
   receiver. Measure scan gaps, queue drops and location timing while moving.
   Exercise busy radios, C5 restart/loss, and simultaneous Wi-Fi/BLE reception.
6. Exercise watchlist and representative recorded advertisements. Confirm
   evidence, repeat policy, Quiet, pause, suppression, history and audible chime.
   Check speaker-busy behavior without losing the saved alert.
7. Verify normal save files against counters. Test full-card, write failure and
   interrupted-file recovery with disposable media. Confirm MSC/remount stays
   blocked until session cleanup releases SD ownership.
8. Test embedded Companion over Web, USB and BLE, including busy transport-owned
   radios, close while saving, reconnect, lease expiry, native/remote ownership
   and a drive continuing after a read-only remote view closes.
9. Run an extended supervised capture; measure heap/stack, thermal and power
   behavior, SD durability, alert volume and moving GPS accuracy. Record actual
   results before marking physical acceptance or upstream PR checkboxes complete.
10. Use synthetic credentials to test native key entry, masked replacement,
    cancellation, confirmed removal and persistence across reboot. Repeat through
    USB Companion while recording; confirm captures continue and no credentials
    appear in exports/status replies.
11. With real credentials and authorized real records, upload a completed CSV
    to each provider while a second drive records. Confirm bytes/receipt/error
    display, provider account receipt and later processing separately. Verify
    scan cadence, alerts, GPS timing and TLS heap/stack during 2.4/5 GHz scans.
    Test cancellation, network loss, peer restart, bad keys, rate limiting,
    missing/large files, full-card receipt failure, repeated entry/exit and both
    native/Companion ownership. Never upload synthetic fixtures to live services.

12. Test each LoRa preset with an authorized known receiver/source. Confirm
    single-owner conflicts with mesh/RNode apps, CRC rejection, histories,
    location association, pause, stopping and repeated entry/exit. Confirm no
    transmissions originate from Quartermaster.
13. Verify the actual dongle reports RTL2832U/R820T2, with the intended antenna.
    Exercise stock USB guards, waiting/unplug prompts, unsupported tuner,
    disconnect/replug, cancellation and retained cleanup. Compare a known
    spectrum source and ADS-B broadcasts against an independent receiver.
    Measure IQ losses and runtime heap/stack at 1.024 and 2 MS/s while Wi-Fi,
    BLE, GPS, SD, alerts and an upload operate. USB Companion is excluded while
    SDR owns the port; test native/BLE control and ownership/lease cleanup.

## Themes and node modes

See [themes and native nodes](THEMES-NODES.md) for the new Settings palettes,
native JCMK and Biscuit Ultra/Pro Wi-Fi node implementations, branded node menu,
shared transport contracts and acceptance checks. Biscuit follows the
Dragon-Detector plain-text manager protocol; encrypted sessions and BLE roles
are unsupported. Both manager models still require physical interoperability
testing. Node mode uses the C5 exclusively and cannot
run concurrently with the local drive or Wi-Fi upload. Theme changes and ordinary
menu navigation preserve running captures and alerts. No physical acceptance is
claimed for these additions.
