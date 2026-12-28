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

# Quartermaster — stock Highboy app

Quartermaster is a built-in app in the stock **Apps → Quartermaster** carousel.
It records passive Wi-Fi/BLE observations, associates UART GPS fixes, evaluates
Drive Alerts and saves sessions to microSD. It builds into the normal TentacleOS
P4 application and uses the stock C5 SPI v2 contract. The underlying branch is
official `HighCodeh/TentacleOS:dev` at `f2848e37b1502b3c82f28ba5e9e6530bc37bea61`.
This is a development candidate: no shipped Highboy has been tested or flashed.

## Open and control

The spyglass card plays the supplied 46-frame, 5,700 ms boot animation, then
opens an eight-selection home menu adapted to the 240 × 320 display:
**Wardrive, Recon, Logs, Radio, Hardware, Settings, Stats and Node**. The UI follows
the selected stock theme; the original artwork keeps its gold colors. Entry
temporarily selects portrait and exit restores the previous orientation.

The home grid uses evenly spaced icon cards, rounded eight-pixel corners and
one-pixel borders. The selected card uses the theme accent without changing its
size. Settings and Keys share aligned title/detail rows and the same border
treatment. The compact header and alert footer stay visible during navigation.

| Selection | Current behavior |
| --- | --- |
| Wardrive | Start, pause/resume and save; Left/Right cycles drive, devices and GPS views |
| Recon | Drive Alerts, received evidence and stable recent history; standalone Recon is not implemented |
| Logs | Browse completed GPS-located sessions; choose WiGLE, WDGWars or Wardrift; upload with progress, errors and cancellation |
| Radio | LoRa preset reception and RTL2832U/R820T2 spectrum or ADS-B; independent start/stop, histories and drive logging |
| Hardware | GPS fix, coordinates, quality and errors; the shared header shows receiver availability |
| Settings | Keys, GPS baud, alert sound/Quiet and upload availability |
| Stats | Live current/last-drive counters, drops and storage errors; no historical aggregation |
| Node | Explicitly reports that external-node management is not available |

| Control | Behavior |
| --- | --- |
| Arrows on Home | Select an icon card in the two-column, four-row menu |
| OK on Home | Open the selected destination |
| Back inside a destination | Return Home; recording and alerts continue |
| OK on Wardrive | Start, or open save confirmation |
| Up / Down on Wardrive | Pause/resume / toggle ten-minute Quiet |
| Left / Right on Wardrive | Cycle drive, recent devices and GPS views |
| Up / Down on Recon | Browse the eight most recent alerts; OK toggles Quiet |
| Up / Down then OK in Settings | Select and open an option; baud is locked during capture |
| Back on Home while recording | Confirm save and return to Apps after cleanup |
| Back on Home while idle | Return to Apps |
| Back while booting | Skip the animation |

The capture service continues while navigating within Quartermaster, including
Home and key entry. The header retains recording time and alert count; new alerts
appear in a global six-second banner. Quiet silences sound without hiding alerts.
Explicit pause pauses observations and alerts. Leaving Quartermaster itself still
saves/stops its owned drive; this is not background capture across other stock apps.

Save and exit waits for capture shutdown, pending records and checked file
completion. Forced screen teardown requests the same asynchronous cleanup;
resources stay reserved until the worker confirms release. Failure to stop BLE
keeps cleanup pending and retries, rather than freeing resources still in use.
An unsuccessful save remains visible for review before the user leaves. GPS
status switches off after capture stops; historical alert coordinates stay saved.
Opening a view of a Companion-owned drive does not transfer its ownership.

## Recording and alerts

The P4 service uses the existing `wardrive` worker for GPS/header ownership,
passive dual-band Wi-Fi scans, scan midpoint timestamps and historical fixes.
It receives copied records through a bounded queue; it does not replace the
stock radio bridge or take over radios held by another app. BLE advertisements
use a stock `spi_session` and are validated, copied and converted from NimBLE
address order before classification. BLE busy/unavailable remains visible while
Wi-Fi recording can continue. Survey scans remain passive. Explicit uploads transmit the selected saved CSV
through an existing stock station connection; Quartermaster does not join
discovered networks or inject packets.

The shared classifier retains the Quartermaster 1.5.9 AP/BLE reference,
`e294de051a24bdd1b1630ee45eab9400db7c3398`, including vendor-prefix rules,
watch/ignore patterns, repeat-sighting policy, suppression and evidence text.
See [alert policy](../../quartermaster/docs/ALERTS.md). Alerts describe received
evidence; advertised names and addresses do not authenticate a device or owner.
The stock app uses the stock audio service for a short notification chime.
Category-specific PCM from the legacy preview is not used by this integration.

Bulk session data, event queues and worker stack use checked PSRAM allocation.
SD ownership spans the drive and save so USB mass-storage or remount cannot
invalidate an active writer. Queue loss, storage errors and unavailable radios
are exposed in the UI. A full cache is reported; unique counts are bounded.
Quiet and pause do not stop navigation or GPS status updates.

## Radio → LoRa / RTL-SDR

The two receiver cards show Off, Starting/stopping, Receiving or Needs attention.
Up/Down selects a card; OK opens it. Back returns to Radio, then Home. Capture,
GPS and Drive Alerts keep running while navigating. Each receiver starts only on
an explicit request and can run without a drive; **start a drive to save radio
records**. Leaving Quartermaster cancels its native-owned receivers. A remote
view cannot stop native receivers, and the native view cannot adopt remote ones.
Ownership stays reserved while hardware cleanup retries.

**LoRa:** OK listens/stops, Up cycles presets while stopped, Down browses the
last four received packets. Presets are raw 915 MHz SF7; LoRaWAN US channel 0
902.3 MHz SF7; LoRaWAN EU channel 0 868.1 MHz SF7; Meshtastic US LongFast
906.875 MHz; and EU LongFast 869.525 MHz. Each listens to one frequency and PHY;
this is not a complete band survey. The SX1262 reservation excludes Meshtastic,
MeshCore, RNode and other stock owners. Quartermaster does not start a mesh stack
or transmit. CRC/header failures are rejected. RSSI, SNR, length and recognizable
headers are displayed; raw bytes remain available in `radios.jsonl`. Header
recognition does not authenticate senders or decrypt encrypted payloads.

**RTL-SDR:** use the bottom USB-C port with the intended **RTL2832U/R820T2**.
OK starts/stops. Up opens **SDR Controls**: Up/Down selects Mode, Frequency,
Tuning step or Requested gain; OK changes the selected value. On Frequency,
Left/Right tunes down/up and OK cycles presets (100.100, 144.390, 433.920,
868.100 and 915.000 MHz). Steps are 10 kHz, 100 kHz, 1 MHz and 10 MHz within
24–1700 MHz; ADS-B stays fixed at 1090 MHz. Switching modes remembers the last
spectrum frequency. Gain cycles automatic, then nominal manual 0.0, 8.7, 19.7,
29.7, 38.6 and 49.6 dB. These are requested tuner settings, not calibrated gain
or register readback. The driver may report a gain request failure at startup.
Stop only SDR before editing; wardriving, alerts and LoRa continue. Back returns
to the receiver. During ADS-B reception, Down pages the bounded 16-aircraft
history, one readable aircraft card at a time. Spectrum samples at 1.024 MS/s and shows a 64-bin relative dBFS trace,
peak offset and IQ loss count. It is not a calibrated dBm analyzer or raw-IQ
recorder. ADS-B samples at 2 MS/s on 1090 MHz and accepts CRC-valid DF17 frames,
with ICAO, callsign and Q-bit barometric altitude when present. Airborne CPR
position decoding accepts even/odd DF17 position pairs received within ten
seconds, from the same aircraft and altitude family. It does not need receiver
GPS. Coordinates expire after fifteen seconds; the card then waits for a fresh
pair. Surface position, local single-frame CPR, velocity and other Mode S frame
formats are not implemented. CRC validity is not identity verification. A
suitable antenna and reception conditions are still necessary. See the
[decoder contract and reference tests](../../quartermaster/docs/ADSB.md).

The native `sdr_spectrum` service owns USB, power, no-sleep and checked teardown.
A copied receiver configuration adds an IQ consumer on the worker; the USB task
only fills the bounded 256 KiB pull ring. Decoder and buffers use PSRAM; overflow
resets partial decoding and increments visible losses. USB power starts through
the stock guards and settles before enumeration. Battery/thermal/attachment
checks and internal-memory admission remain enforced; bias-T stays off. The
managed driver's R820T2 profile must be recognized; incompatible tuners and
USB/initialization errors display the retained stage and code. The separate
stock FC0013 `.hb` app remains a different execution path.

USB Companion and USB SDR require the same host/device port and cannot operate
simultaneously. Use the native interface, or BLE Companion (which may occupy
BLE survey). A Wi-Fi WebUI transport may occupy Wi-Fi survey. Failed USB startup
or a disconnect releases only the receiver's resources; the drive continues.
Retry explicitly after resolving the displayed error. Real throughput, sample
loss, radio coexistence, port power and disconnect timing require Highboy tests.

LoRa packets and throttled decoded-aircraft reports enter the drive's bounded
queue, then its single SD writer. Receiver-time GPS history supplies the local
receiver location; a later fix never fills an older event. ADS-B event timestamps
are software receive times after USB buffering, not RF hardware timestamps.
`radios.jsonl` retains unlocated events with a null `receiver` position.
ADS-B records separately include `aircraft_position` with latitude, longitude,
position age and `airborne_cpr` source, or null if no fresh pair is available.
An aircraft position never substitutes for the Highboy's GPS fix. The file
uses the existing `.part`/checked-finish lifecycle and `summary.json` counts
radio records. Spectrum IQ is not saved. Existing Wi-Fi/BLE Drive Alerts continue;
recognized mesh headers can produce the existing mesh evidence alert under its
normal policy. Radio reception alone does not invent a new threat classification.

## GPS and storage

The board reference receives NMEA on **P4 GPIO12 / UART3 RX** (V2.03 J14 pin 13).
Verify the delivered board's pin map first. Connect 3.3 V-compatible GPS TX to
RX, common ground and the verified 3.3 V supply. ATGM336H-compatible GGA/RMC
output is supported. GPS RX and PPS are unused; no module configuration is sent.
Bauds: 4800, 9600 (default), 19200, 38400, 57600 and 115200.

GGA/RMC validation, checksum/quality checks and freshness gates prevent stale or
invalid fixes from becoming coordinates. Wi-Fi records use the stock scan
midpoint approximation and its nearest valid fix; moving accuracy still needs
measurement. BLE uses local receive-time GPS history. A later fix never
backfills older records. GPS disconnect and UART overflow invalidate history.

Sessions live in eight-hex-digit directories under `/sdcard/quartermaster/`. Located observations go to
`wigle.csv`; unlocated observations stay in `observations.jsonl`; alert evidence
goes to `alerts.jsonl`; `summary.json` records counts and errors. Repeat samples
are bounded per device. Active files use `.part`; successful stop flushes,
closes and renames them. On the next start, incomplete files can be retained as
`.recovered` without overwriting an earlier recovery. Power-loss durability
still depends on the card and filesystem.

Copy [quartermaster.conf.example](../../quartermaster/assets/quartermaster.conf.example)
to `/quartermaster/quartermaster.conf` on the card for watch/ignore patterns,
category mask, repeat timing and initial GPS baud. Files can be inspected with
the stock storage tools after the session has stopped.

## Settings → Keys

The key fields match the original Quartermaster: **WiGLE API Name**, **WiGLE API
Token**, **WDGWars API Key** and **Wardrift API Key**. WiGLE is configured only
when both fields are present. Status reports presence, not the saved value.

On Highboy, Up/Down selects a field and OK opens a masked replacement editor.
Arrows choose characters; OK types. The bottom row selects lowercase, uppercase,
symbols, Delete or Save. Back cancels and clears the draft. Left on a saved field
opens removal confirmation. Replacements start empty; old keys are never exposed.
Values are limited to 256 visible ASCII characters; WiGLE API Name cannot contain
a colon. A failed save stays visible and does not report success.

Credentials are stored in the P4 `qm_keys` NVS namespace, separate from microSD
sessions and exports. Only the internal uploader reads the required secret
values; status/Companion replies contain only set/unset flags. Temporary native buffers are cleared after use.
Protection at rest follows the existing firmware's NVS/flash configuration; this
feature does not enable flash encryption. Treat firmware/NVS backups as private.

The embedded Companion's Settings provides masked replacement and two-step
removal through the existing authenticated Host Link contract. Prefer the device
editor or USB for entry: Host Link authentication does not encrypt Web/BLE
payloads. No keys are sent to an external service by these controls.

Saving keys does not contact a provider or schedule a transfer. An explicit
upload from Logs uses those credentials; rejection is shown on the upload screen.
There is no separate online key-validation request.

## Logs → Upload

1. Connect Highboy to the Internet using its stock Wi-Fi station settings before
   opening Quartermaster. Set the desired keys in **Settings → Keys**.
2. Save at least one drive with valid GPS-located observations. Start another
   drive if desired; the finished log remains available while it records.
3. Open **Logs**. Up/Down selects one of four saved sessions; Left returns to the
   first page and Right loads the next page. Each row shows a session ID, UTC file
   modification time and size. Only finalized, readable WiGLE CSV files with a
   successful summary and located rows are eligible; active `.part` files are
   excluded. Pagination is by stable session ID, not newest-first date.
4. OK opens the upload screen. Left/Right selects a provider. Press OK to review
   the destination and OK again to send. The screen shows connecting, bytes sent,
   percentage, awaiting receipt, acceptance or a readable error with HTTP status.
5. Back returns to Logs without cancelling. OK during an active upload cancels
   that upload. Navigation, capture and alerts remain independent. Leaving the
   app requests cancellation of its owned upload and save/stop of its owned drive.

One file is sent to one provider per explicit request. There is no automatic
retry, background queue, delete-after-upload or automatic deduplication skip.
**Accepted** means the service acknowledged receipt, not that leaderboard/map
processing has completed. An unknown receipt after a connection failure must be
checked at the provider before retrying. Cancellation cannot retract a request
already received by the server. Successful receipts are appended to
`upload-<site>.jsonl` in the session folder; original logs are retained. A receipt
save failure stays visible even if the provider accepted the file.

The P4 file worker and C5 network worker run below capture/UI tasks. They stream
224-byte chunks through short SPI requests; TLS never runs in the SPI dispatcher.
The recorder and uploader share a counted SD lease, so stopping either one does
not permit MSC/remount while the other still uses the card. Source files are
revalidated when opened. Allocation, missing credentials, SD failure, busy
ownership, authentication failure, rate limits, oversized files and invalid
replies are explicit errors. Temporary credential buffers are cleared.

Quartermaster opts into passive background scans on an existing STA/APSTA radio,
preserving its mode and connection. Band mismatch and a Companion AP lease remain
busy errors. The ordinary stock Wardrive path retains its previous behavior.
Scanning and TLS share the C5 radio: real scan cadence, upload throughput, heap
and alert latency under load remain hardware acceptance items.

| Provider | Request and receipt contract |
| --- | --- |
| WiGLE | HTTPS Basic API Name:Token; multipart `file` to `/api/v2/file/upload`; JSON `success:true` at HTTP 200 |
| WDGWars | `X-API-Key`; multipart `file` to `/api/upload-csv`; HTTP 200/201/202 with `ok:true`, `success:true` or a job ID |
| Wardrift | `X-API-Key`, `X-File-Name`, raw `text/csv` to `/v1/ingest/signals`; HTTP 200 with explicit acceptance/positive item count, or a duplicate receipt |

WiGLE/WDGWars have a conservative 40 MiB client limit; Wardrift has a 10 MiB
limit. The overall transfer deadline is ten minutes, with a 30-second peer lease
and five-second socket-operation timeout. Bounded JSON responses reject HTML,
truncation, excessive nesting, duplicate top-level keys and contradictory failure
flags. Raw response bodies and credentials are not shown or logged.

Endpoints are fixed HTTPS origins, with the existing ESP-IDF certificate bundle
and hostname checks, no redirects and no insecure fallback. The existing C5
profile has `CONFIG_MBEDTLS_HAVE_TIME_DATE` disabled because it lacks synchronized
wall-clock time; this change preserves that platform policy and does not claim
certificate date validation. Device-clock synchronization and a platform-wide
TLS date-policy change are outside this upload implementation.

Request references: [WiGLE Android client](https://github.com/wiglenet/wigle-wifi-wardriving),
[WDGWars API guide](https://www.wdgwars.pl/press), and the existing Quartermaster
Wardrift uploader. Wardrift's public server schema could not be independently
confirmed; its adapter and receipt fixtures follow the current Quartermaster
contract. No real credentials or records were sent to any provider during tests.
Live-service acceptance remains required for all three providers.

The simulator exercises the same masked editor and validation, but only keeps
configured/unconfigured flags for that run; it does not persist credentials or
contact upload sites. It reads real local fixture CSVs and simulates responses
through the same receipt parser. Use synthetic keys when testing. Keyboard typing, Ctrl+V,
Backspace and Ctrl+Enter (Save) supplement the device-style arrow controls.

## Companion

**Apps → Quartermaster** in the embedded Companion uses the same eight home
selections and provides start/save-stop,
pause, Quiet, baud, live status and alert history through the same service.
The shared adapter works with the existing Web, BLE and USB Host Link transport
interfaces. See the [protocol contract](../host_link/quartermaster-commands.md).

Radio ownership applies to the control transport too: Wi-Fi WebUI can prevent
the Wi-Fi survey from starting, and BLE Companion can leave BLE survey busy.
USB is the full Wi-Fi/BLE survey control transport when SDR is off; use native
controls for simultaneous USB SDR and both C5 survey receivers. Errors remain explicit.
Closing a Companion-owned drive waits for save; disconnect or a 30-second
request-lease expiry requests cleanup. Closing a read-only view of a drive
started on the device leaves that drive running.

The firmware handlers and embedded browser adapter are implemented and tested
with host fixtures. Real BLE/USB/Web device sessions have not been exercised.
Separate external Companion application source was not available in this
checkout; its dedicated Quartermaster screen remains an integration item.

## Build, assets and simulator

Use ESP-IDF **v6.1** and the regular `firmware_p4/build` and
`firmware_c5/build` directories. `./tools/build.sh` builds the pair. Windows
users can use `quartermaster/tools/build.ps1 -Target p4` and `-Target c5` with
`-IdfPath` pointing to v6.1. The helper forces Ninja response files for Windows
command-length limits. Check out pinned SDK/dependency sources with LF line
endings (`git -c core.autocrlf=false clone ...`); exact source checks reject
CRLF-transformed inputs. Do not weaken the hash checks or edit managed sources.

The stock boot animation lives in `firmware_p4/assets/quartermaster/boot.gif`.
**It requires the matching P4 assets image**. An app-only update does not install
it. The spyglass is embedded in the application; a missing GIF shows an explicit
assets-install message. Use the existing guarded
[Highboy deployment procedure](../highboy/APP_UPDATE.md) after identifying and
backing up the delivered hardware. These builds preserve stock power/charging
services. They do not use the old preview's charge-disabled power policy.

The [simulator guide](../../quartermaster/README.md) builds the same portable
recorder, classifier and renderer. `--stock` selects the stock home menu and destinations. `--home-exercise`
checks recording and alerts across navigation plus key entry/removal.
`--upload-exercise` covers all three simulated providers, error paths and
cancellation while a second drive continues recording. `--stock --radio-exercise`
checks LoRa/spectrum/ADS-B replay, navigation, USB loss/retry and continuing
observations/alerts. F6 simulates SDR disconnection; F7 simulates a LoRa error.
OK retries from the receiver page. Native launcher/resource behavior is separately exercised with
the real lifecycle wrapper and service under hardware mocks; the simulator is
not a complete TentacleOS emulator.

## Scope and acceptance

LoRa/RTL-SDR receiver controls, status, histories and shared-drive logging are
connected to the native app and embedded Companion. Hardware compatibility and
sustained simultaneous reception remain unverified until the device arrives.

No `.hb` loader or ABI change is required. The current `.hb` API does not provide
the GPS and writable session-storage interfaces this app needs. This native
contribution is intended for review against official `dev`; it is not a signed
SD-card app or an upstream-approved release.

See [validation](../../quartermaster/docs/VALIDATION.md),
[upstream preparation](../../quartermaster/docs/UPSTREAM.md) and
[source notices](../../quartermaster/docs/THIRD_PARTY.md). Physical acceptance
must cover both orientations, selected themes, keys, audio, actual GPIO/GPS,
C5 coexistence, SD failure/recovery, repeated launcher entry/exit, USB/BLE
Companion cleanup, power behavior and an extended moving capture.

## Themes and node modes

See [themes and native nodes](../../quartermaster/docs/THEMES-NODES.md) for the new Settings palettes,
native JCMK and Biscuit Ultra/Pro Wi-Fi node implementations, branded node menu,
shared transport contracts and acceptance checks. Biscuit follows the
Dragon-Detector plain-text manager protocol; encrypted sessions and BLE roles
are unsupported. Both manager models still require physical interoperability
testing. Node mode uses the C5 exclusively and cannot
run concurrently with the local drive or Wi-Fi upload. Theme changes and ordinary
menu navigation preserve running captures and alerts. No physical acceptance is
claimed for these additions.
