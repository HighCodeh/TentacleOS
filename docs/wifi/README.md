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

# Wi-Fi service

## Wardrive capture consumers

`wardrive_capture_start()` extends the existing worker with a copied configuration
containing band, GPS baud and optional AP/NMEA callbacks. `wardrive_start()` keeps
the original recorder behavior with no callbacks. A sink cannot start while a
drive or unsaved stock buffer is pending. Callbacks execute on the capture task,
must copy data immediately and must not block or call LVGL. AP records include
the scan midpoint and nearest eligible historical fix. `capture_ready` becomes
true only after resource/UART/radio setup and clears on cleanup. Pause/stop and
radio ownership remain in the existing service. The
[Quartermaster consumer](../quartermaster/README.md) supplies a bounded queue and
its own SD writer; stock buffers are not silently replaced.


## Wi-Fi menu organization

The root contains Connect to network, Hotspot, Scan & Recon,
Packet capture and Authorized tests. Scan & Recon groups network surveys, ESP
scan, channel analysis, signal location, client/target/probe observation, deauth
monitoring, port scanning and GPS wardriving. Authorized tests contains Captive
Portal and Deauth & frame tests. Captive Portal contains Evil Twin and Common
Portal. Common Portal asks for the SSID to advertise and starts the same captive
portal without deriving its BSSID from a target network. Packet capture
contains Handshake capture and raw/beacon/EAPOL PCAP modes, with separate sections
for live monitoring and capture to SD. BACK returns to the owning group, preserving its selection.
SSID notebook stores editable names, not saved connection credentials. Previously
called Known networks, it lives in Scan & Recon. Saved passwords remain managed
by Connect to network. The Companion hotspot status command reads the C5 AP
configuration (SSID, configured channel, authentication, client limit and hidden
flag) without exposing the password or changing radio state. AP mutation remains
blocked while the browser depends on that AP; see the
[wire contract](../host_link/wifi-commands.md#hotspot-status).

The native Hotspot screen shows its preset SSID, online/applying/error state,
authentication and gateway, with separate Start/Stop and USB Ethernet actions.
UP/DOWN changes focus; OK or touch activates it, and BACK returns to Wi-Fi.
Controls use the selected theme and reflow into columns in landscape.

The Companion WebUI can list credential names through the
C5's bounded pagination API without retrieving passwords. Forget operations use the
same FIFO writer as successful connection saves and report completion separately;
they do not disconnect an active station. See [the wire contract](../host_link/wifi-commands.md#saved-credential-names). Radio initialization and operations are unchanged by these groups.
Connection preferences remain under Settings → Connections; that editor saves
on BACK and contains no external-network connection shortcut.

## Evil Twin captive portal templates

Captive-portal infrastructure is owned by the C5 `Service/wifi/captive_portal`
service. Applications provide their HTTP routes and portal-page handler; the
service owns DHCP option 114, the UDP DNS listener, HTTP probe routing and the
start/stop lifecycle. DNS returns the AP address only for `A`/`ANY` queries and
returns an empty successful answer for other record types, so `AAAA` and HTTPS
record probes are not answered with an invalid IPv4 record. The Android HTTPS
probe names `www.google.com` and `play.googleapis.com` receive NXDOMAIN so a
failed TLS connection to the AP cannot suppress the cleartext probe. The portal
temporarily uses `172.0.0.1` as its AP gateway and restores the configured AP
address when it stops. Known Android, Windows, Firefox and Apple probe paths
are registered explicitly: paths such as `/generate_204`, `/connecttest.txt`
and `/ncsi.txt` return an HTTP 302 to the portal, while
`/hotspot-detect.html` returns a 200 HTML meta-refresh. The service also registers
`/.well-known/captive-portal`, returns the Android Captive Portal API JSON, and
advertises that API URL through DHCP option 114. HTTPS for external probe
domains is not intercepted because the firmware has no certificate for those
names. Unknown probe paths are matched using the same fallback markers as Bruce
(`detectportal`, `connecttest`, `success`, `generate`, `msftconnecttest`,
`clients3.google.com`, `ncsi`, `nmcheck`, `gnome`, `ubuntu`, `canonical`,
`networkcheck` and `hotspot`) and receive the same HTTP 302 response.

The AP browser is live: select a visible network directly in the standard scan
screen with OK; the selected SSID and BSSID are passed to C5. C5 keeps the first
five BSSID bytes and subtracts one from the last byte for the portal AP
(`…:49` becomes `…:48`); a last byte of `00` becomes `01` instead. The selected
BSSID remains unchanged. C5 restores the previous AP mode, configuration and
MAC when the portal stops, including when leaving the screen, so later scans
can use the radio again.

The portal relinquishes its temporary opening view after the live browser loads.
The browser deletes that placeholder asynchronously; deleting it must not invoke
portal cleanup or stop the newly opened scan. The registered portal/browser
regression exercises that handoff before testing live results, Filter, pause,
BACK, network selection and repeated entry. Parent navigation still calls the
portal stop hook, and deletion of a portal-owned view remains a cleanup fallback.

When Evil Twin is started from a selected AP, its channel is also passed to C5.
The portal AP is started on that channel and the existing C5 deauther sends
periodic broadcast deauthentication frames for the selected BSSID while the
portal session is active. The nominal interval is 100 ms. The worker uses an
explicit PSRAM-capable task stack, stops on channel-driver errors, and is
fully retired before the AP is restored. Common Portal has no target BSSID and
does not send deauth.

Deauth supports three concrete reason-code frame types: Invalid authentication,
Inactivity and Class 3. `WIFI_DEAUTHER_TYPE_AUTO` is also available; it selects
those concrete types in order for successive packets and repeats from the first
type after the last one. The selected type is configured at **Settings →
Connections → Wi-Fi → Deauth type** and is shared by native attacks, Evil Twin,
console deauth and one-shot deauth sends.

Handshake capture snapshots this persisted type once before starting channel
hopping. Its deferred TX action uses the validated snapshot for the whole
capture and does not open `wifi_ap.conf` or parse JSON from the hopping task;
changes made during an active capture take effect on the next capture.
Each selected AP receives a three-frame deauthentication batch. With `AUTO`, the
batch uses Invalid authentication, Inactivity and Class 3 in that order; an
explicit type is repeated for all three frames.

Common Portal uses the same captive-portal and template flow without a target
network. Its screen asks for the SSID to advertise, and C5 starts the AP with
that name while retaining its configured AP MAC; no scanned SSID or BSSID is
used.

The native template choice shows the selected SSID and channel above Default
and microSD cards; BACK from the custom picker retains the microSD selection.
While either temporary portal is active, the P4 dashboard keeps status, SSID,
actual AP MAC, connected-station count, saved-submission count and Stop session
visible. The AP MAC is read from C5 on each existing 500 ms metrics poll: startup
is asynchronous, so the first successful read may still be the previous AP MAC.
The UI must replace it when C5 applies the new MAC; a failed read or inactive
session shows an unavailable placeholder instead of retaining a stale value.
The native active-session check also consults the SPI session manager. A session
lost after startup failure, remote closure or link loss must not remain active
merely because the application retained its old ID. This check follows the
existing session-loss notification/heartbeat timing; admission is not proof that
the AP has finished starting. Host regressions cover loss, a replacement session,
failed stop, exhausted start retries and reentry.
Its **Last submit** area shows the most recent successfully saved JSON response, including fields from custom templates. The preview uses a 224-byte
buffer with a UTF-8-safe prefix and `...` when truncated; the complete response
remains in `subs.json`. UP/DOWN or touch scrolls only this area. Changed preview content
returns it to the top; metric refreshes retain its scroll position. Before any
save it shows `No submissions yet.` Fetch/save errors retain the last saved
preview and display the error above it. OK, Stop session or BACK requests stop
and returns to the owning Wi-Fi group. Pending callbacks are generation-checked
before touching a replacement screen. The same presentation serves Common
Portal, in portrait and landscape with the selected theme. Detailed station
records stay internal to the service. The C5 maintains a FIFO of temporary portal
stations with a logical limit of four. It configures the AP
driver for one additional association so a new station can be observed; when
the logical limit is exceeded, the oldest station is deauthenticated and the
new station keeps its place. This queue policy is disabled when the portal
stops and does not change the normal configured hotspot.

The Evil Twin screen (`SCREEN_WIFI_EVIL_TWIN`) lets the user choose between:

- **Default (C5 Flash):** fixed responsive UTF-8 HTML templates bundled in C5 flash
  (`firmware_c5/assets/html/captive_portal/evil_twin_index.html` and
  `evil_twin_thank_you.html`, mirrored in `firmware_p4/assets/html/captive_portal/`
  for first-boot SD provisioning).
- **Custom (microSD):** template folders are placed in
  `/sdcard/wifi/captive_portal/templates/` (`TOS_PATH_CAPTIVE_TMPL`), for
  example `feijao/index.html` and `feijao/thank_you.html`. The picker displays
  only the folder name (`feijao`). A folder is listed when its `index.html` is
  a non-empty, valid UTF-8 file no larger than 64 KiB; `thank_you.html` is
  optional and is used only when it passes the same validation. Hidden folders,
  path-like names, invalid or missing index files, binary files containing NUL
  bytes and non-UTF-8 files (e.g., Latin-1/Windows-1252) are filtered out via
  streaming RFC 3629 UTF-8 validation. The screen scans the directory
  asynchronously on a worker task (`Loading templates...`, cancellable with
  BACK; the worker checks cancellation between directory entries and SD read
  chunks), loads up to 1024 valid folders in PSRAM retaining the alphabetically
  first ones if truncated, reports skipped invalid templates, and paginates
  with LEFT/RIGHT (19 entries per page). Users choose the folder's custom
  `thank_you.html` or the C5 flash default after selecting the template.

The registered `test_wifi_portal_ui.py` fixture compiles these production screens
and shared controls with real LVGL at 240×320 and 320×240. It includes the production live browser and checks navigation,
touch/keys, bounded previews, scroll endpoints, stale callbacks and allocation,
timer and task failures across dark, light and SD-like palettes. Radio, task
scheduling, storage, UI-manager dispatch and header telemetry are explicit host
fakes; destination builders and close hooks run as production code. Physical RF,
display/touch timing and transport behavior still require hardware acceptance.
The layout uses existing fonts and controls, without new SD assets or wire IDs.

Custom pages only replace the login (`GET /`) and thank-you (`POST /submit`
response) screens. The embedded default login keeps the `password` field, while
a custom page may submit any number of named controls through `POST /submit`
(`application/x-www-form-urlencoded`, URL-decoded including UTF-8 sequences).
Text, password, date and other browser input types arrive as string values; the
control's `name` becomes the JSON property. There is no password-only schema.
The C5 stores each complete submission temporarily in PSRAM as a JSON object.
`GET /subs` returns the temporary submissions as a JSON array and is
loopback-only. P4 pulls each submission over SPI and appends it to
`/sdcard/wifi/loot/captive_portal/subs.json`, preserving earlier submissions. P4
validates files before upload, and C5 repeats strict UTF-8/NUL validation when
the complete upload arrives. The HTTP server always replies with
`text/html; charset=utf-8` for portal pages and
`application/json; charset=utf-8` for `/subs`.
After the thank-you response is shown, the portal requests that its captive
browser window close after three seconds. The operating system may ignore this
request when the window was not opened by script.

For example, a custom `index.html` can submit several fields in one request:

```html
<form action="/submit" method="post" accept-charset="UTF-8">
  <input name="first_name" type="text" required>
  <input name="last_name" type="text" required>
  <input name="birth_date" type="date" required>
  <input name="password" type="password" required>
  <button type="submit">Continuar</button>
</form>
```

The resulting entry in `subs.json` is an object such as:

```json
{
  "first_name": "Ana",
  "last_name": "Silva",
  "birth_date": "1990-01-01",
  "password": "exemplo"
}
```

Add another field by adding another control with a unique `name`; its value is
stored in the same object. Multiple submissions are appended to the JSON array.
See [the wire contract](../host_link/wifi-commands.md#evil-twin-portal-template-upload).

## Capture while Companion owns the AP

The P4 `wifi_sniffer_start_current_channel(type)` entry point uses the existing
native SD capture writer and its normal stop/flush lifecycle, but sends the explicit
preserve-channel flag to C5. It does not request channel hopping or a band change.
RAW/beacon capture uses the normal PCAP file path; EAPOL/PMKID keeps the existing
per-AP storage behavior. Invalid types are rejected before touching storage, and a
failed session start closes the opened capture. The status snapshot retains the final bytes after close, including
per-AP captures, and propagates writer-queue errors during shutdown.
Existing local capture entry points
retain their original channel-selection payload.

The Companion native SD adapter now exposes this entry point for RAW, beacon, probe, EAPOL and PMKID capture
through Wi-Fi operations 0xB0–0xB3 (including cached per-AP details), with a worker and ticketed status/stop. The WebUI browser PCAP export is a separate bounded,
best-effort stream and does not run this native writer. Host fault-injection tests
cover the payload, SD open failure and session-start cleanup; device throughput and visual validation remain pending.

The Web capture dialog acknowledges Stop immediately as waiting for file close,
including while START or a status request is in flight. A delayed Recording
snapshot cannot overwrite that stopping feedback. Browse/start remain disabled
until firmware confirms a terminal state; failed cleanup retains the retry
control. This presentation change uses the existing shared capture contract.

## Network survey while Companion owns the AP

The C5 exposes `wifi_service_companion_ap_is_reserved()` as an atomic lease
snapshot for cross-radio coexistence. It stays true during temporary AP borrowing
and unsuccessful cleanup; BLE scanning uses it to retain Wi-Fi airtime while
the embedded Companion controls the device.

While the embedded WebUI holds its AP lease, the normal survey service scans one
channel at a time, with at most 120 ms scan dwell, a separate 120 ms SDK
home-channel dwell and a 500 ms task delay after each completed channel.
The latter deliberately leaves more time before requesting another scan; it
does not guarantee radio airtime. It explicitly requests the SDK's coexistence
background-scan/home-channel behavior. It does not change the selected band,
Wi-Fi mode, AP configuration or channel configuration; the caller's band filter
is intersected with the current driver's band mode. The existing 42-channel
catalog is shared with progressive native scans, and the SDK continues to reject
channels disallowed by its regulatory policy. Five-GHz passes are passive.

Each Companion pass logs one timing summary, including errors: total microseconds,
SDK scan call count and the longest `esp_wifi_scan_start` duration/channel.
It records no SSIDs/BSSIDs. The maximum measures the blocking SDK call, while
the total also includes pacing and result collection; neither proves actual AP
airtime. Host tests inject a slow channel and failures to verify the measurements.

One bounded temporary result batch is allocated in PSRAM and freed at completion
or failure. BSSIDs are merged into the existing PSRAM result cache; when full,
stronger observations replace the weakest entries. Failures clear the result
count so old results are not presented as a fresh scan. Outside the Companion AP
lease the existing scan behavior remains unchanged. The existing asynchronous
runner keeps SPI command handling independent from the scan worker. Compact and
detailed AP scans, and the generic network scan, reject an active radio session
with `BUSY` before starting; they must not stop promiscuous capture owned by that
session. Allocation and worker startup are skipped for busy AP-scan requests.

The 500 ms inter-call delay is a strategy awaiting physical validation, not a
confirmed fix. A prior 120 ms-delay run disconnected on a five-second HTTP
request deadline even though the longest SDK scan call was 402 ms and no
HTTP send reached the 250 ms warning threshold (pass total 13.938 s, 42 calls).
Separating the delays keeps the SDK home dwell within its supported 30–150 ms
range while increasing the opportunity for AP/HTTP service between scans.
Forty-one successful-channel delays add 20.5 seconds to a pass; expected full
scan time is around 30 seconds, still subject to the 60-second acceptance limit.
HTTP, bridge and credit timeouts are unchanged. The previous all-channel 100–300 ms scan could overlap
browser disconnection, but timing alone did not establish the failure's cause:
the SDK already documents a 30 ms default home-channel dwell. See the
[Espressif scan scenarios](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c5/api-guides/wifi-driver/station-scenarios.html):
the driver determines foreground/background scanning. Physical validation
must confirm that the C5 actually services AP clients between these passes,
including dual-band and repeated survey use. `test_companion_wifi_scan.py`
executes the production pacing/merge code with driver fakes and ASAN/UBSAN; it
checks bounds, band preservation, regulatory rejection and allocation/error
cleanup, not actual RF airtime or an uninterrupted browser connection.

## TCP and UDP port scanning

Wi-Fi → Port Scan configures the current gateway, one IPv4 address, the local
subnet, an inclusive IP range or a CIDR such as /16 or /24, with common, custom
or all ports and a TCP/UDP/Both selector. Optional Ping first filters hosts before ports;
it defaults off because an online host can block echo replies. The C5
`wifi_host_probe` service probes up to eight consecutive addresses on one socket
using the shared async radio worker. It retains two 400 ms attempts per address,
retries only unanswered hosts and uses cancellable receive waits and bounded memory.
P4 completes ping discovery over the entire selected interval and retains the
responders in a PSRAM bitmap before scanning their selected ports, one host at a time.
Scan opens a separate live status/result view with discovery and TCP/UDP phase progress.
Cancelling discovery starts no port work; cancelling ports retains collected results.
C5 tracks each concurrent TCP connection until it completes or the connect
deadline expires. A fast reply/refusal on another port does not end the pending
connections' wait. This readiness fix requires the updated C5 app; Common and
Custom share the corrected engine.
UDP uses up to four sockets plus raw ICMP on the existing runner, with two 500 ms
attempts per unanswered port. A datagram confirms OPEN; silence means OPEN|FILTERED;
correlated ICMP distinguishes closed (omitted) from FILTERED. Socket errors stop
with partial results. DNS/NTP get protocol probes; other ports get empty datagrams.
Both mode scans TCP then UDP per host; the UI/archive preserve protocol and state,
counting only confirmed responses as open. Both chips require the UDP update.
Results are archived on microSD by scanned interval; repeating that interval
replaces the old scan, including with new partial results on cancellation.
Saved scans browses networks/intervals, IPs and ports with LEFT/RIGHT paging and
confirmed deletion, using bounded page memory. See [port scanner](../port_scanner/README.md)
for batching, progress, live preview limits, SD error handling and cancellation.

## Signal Locator

Wi-Fi → **Signal Locator** follows discovery → selected AP → observed transmitter.
It reuses the progressive AP discovery service, then stops discovery and observes the
selected channel through `wifi_ap_inspect`. The selected AP and clients seen in
its ToDS/FromDS data traffic can be followed by MAC address. List reordering
cannot change the selected transmitter. This is a native P4 screen using the
existing C5 RAW observer; it adds no C5 wire operation or `.hb` ABI entry.

The large dBm reading is a median of real target RSSI, with the latest raw
sample and its delivery age shown separately. `wifi_signal_tracker` stores a
bounded, time-decimated history in PSRAM: at most one representative per 32 ms,
up to 128 entries. The median covers 500 ms before the last real observation,
extending to 1 s when fewer than five representatives are available. It holds
that value during silence, then becomes unavailable at 3 s. Repainting never
refreshes a sample's timestamp. The graph has sixteen 200 ms bins, preserving
peaks and leaving missing bins empty rather than joining through missing data.
Its fixed display scale is -100..+10 dBm; the numeric/raw readings are not
clamped to that scale. Espressif documents that very strong C5 RSSI may be
slightly positive; this does not certify absolute receiver calibration.

The locator's AP tracker accepts only beacons and probe responses transmitted
by the selected BSSID. The general AP dashboard still retains its all-AP-frame
statistics. A client's RSSI is updated only from that client's own ToDS uplink;
an AP downlink may reveal a client address but cannot measure that client's
signal. ACKs, unrelated transmitters, other channels, malformed headers and WDS
traffic are excluded. These timestamps measure P4 delivery, not synchronized RF
reception on C5. The passive observer opts into progress ACKs every 100 ms to
avoid the previous two-second flow-control stalls; this is not a guarantee of
lossless capture. See [SPI sessions](../spi_bridge/README.md).

The design was checked against the public Flipper **One** Wi-Fi Scanner at
commit `e2ded7f662492aec9ecf16421fff7fce773d1743`: [target frame selection](https://github.com/flipperdevices/flipctl-slint/blob/e2ded7f662492aec9ecf16421fff7fce773d1743/apps/wifi-scanner/src/model.rs),
[median and hysteresis](https://github.com/flipperdevices/flipctl-slint/blob/e2ded7f662492aec9ecf16421fff7fce773d1743/apps/wifi-scanner/src/locate.rs),
and [audio mapping](https://github.com/flipperdevices/flipctl-slint/blob/e2ded7f662492aec9ecf16421fff7fce773d1743/apps/wifi-scanner/src/beep.rs).
This is an independently implemented embedded adaptation, not a port of its
Linux/PulseAudio pipeline, and the repository commit is not verified as the
version in the [camera-search video](https://www.instagram.com/p/DgfuJoWCpwL/).
Upstream's published path also does not calibrate an antenna or estimate meters.
High Boy extends the upper display/cue range and adds a relative reference.

LEFT sets a reference when at least three representatives span 200 ms in the
filter window. The comparison is a dB difference, not RF calibration or distance.
It enables a finer +/-12 dB audio window around the captured level. LEFT again
clears the reference; changing targets, retrying, leaving or reopening clears it.
The Stronger/Weaker label enters at +/-4 dB and returns to Stable within +/-2 dB.
Multipath, body shielding, antenna orientation and a transmitter's power control
can change RSSI without movement. Keep orientation fixed and compare several
positions. Vendor lookup is only a hint, not identification of a hidden camera;
silent, offline and wired devices cannot be found by this observer. Selected
channel observation misses other channels. Supported discovery bands remain
2.4/5 GHz, subject to the driver's channel policy, not 6 GHz.

The LVGL timer ticks at 50 ms, rendering snapshots every 200 ms and scheduling
nonblocking cues between renders. Radio startup and shutdown stay in the service
worker. Close/deletion stop the owned observer, cancel queued locator tones and
remove the timer. BACK returns one level, OK selects a target/opens AP clients,
RIGHT toggles sound or pauses/resumes the AP picker. Sound starts muted.
`audio_i2s_locator_cue` uses the existing FX worker independently of menu sound
effects, respecting master volume and dropping a cue while music owns I2S.
Tones last 40 ms; requested pitch is 900..2400 Hz and onset interval is
1000..120 ms, quantized by the 50 ms timer and actual audio availability.
The audio level has 3 dB steps and 3.5 dB hysteresis. Fresh sparse samples can
produce cues; only setting a reference requires the stability criterion.
Errors, signal age >=3 s, mute, target changes and navigation cancel pending
cues. Queued cues expire within 500 ms or the remaining sample lifetime, whichever
is shorter. A tone already playing can finish its bounded duration; no backlog is kept.
Actual audible cadence and walking-location performance still require hardware
acceptance; software timing is not a calibrated proximity measurement.

Host validation separates layers: `test_wifi_signal_tracker.py` exercises real
median/window/gap/hysteresis code; `test_wifi_ap_inspect.py` checks production
frame attribution and filter integration; `test_audio_locator_cue.py` checks
queue ownership/cancel/deadline; `tools/spi_transport/test_session_ack.py` checks
transport flow control. `test_wifi_signal_locator_ui.py <host-lvgl-dir> <output-dir>`
renders production LVGL in both orientations/themes and checks references,
strong/weak/stale/sparse readings, audio gating and lifecycle/allocation failure.
Synthetic tests and previews do not certify RF sensitivity, calibrated dBm,
acoustic loudness or real walking behavior.

The 2026-12-04 precision candidate, P4 image `095c0c6e1cfe747f`, was installed
through the guarded inactive-slot updater, with the old image retained. Boot
confirmed its health in `ota_0`; live discovery produced 66 AP records. USB was
disconnected before the new target-reference/audio bench check could complete.
The software tests above passed; physical audible cadence and walking behavior
are pending user observation. These checks do not certify absolute RF calibration.
The earlier image `663822d2501234e0` supplied real target RSSI, but that earlier
run is not evidence for the changed estimator or audio path.

## Progressive AP scanning on Highboy

AP discovery screens use `wifi_live_scan` and, except for the dedicated Signal
Locator layout, the shared `wifi_live_scan_ui`:
connection settings, Survey, ESP Scan, channel analysis and AP selection for
signal locator, target clients, attack selection and Evil Twin. Discovery runs
continuously by default. APs appear after each channel completes, with a 200 ms
UI refresh; this is channel-by-channel publication, not a callback per beacon.
The live browser uses the shared header/footer and selected theme. Two-line
rows show SSID, channel, band, authentication and RSSI with signal bars. Signal
values and bars use semantic colors: green ≥ -55 dBm, cyan ≥ -67 dBm, amber
≥ -75 dBm, red below -75 dBm. These are descriptive RSSI bands, not measured
link quality or throughput. Text also names Strong/Good/Fair/Weak.

The AP detail view separates signal from channel/frequency/authentication cards.
The portrait view plots the last 16 observed RSSI samples in chronological order,
with lifetime min/max/average, read count and last-seen age. It is not a spectrum
or time-uniform plot. Each sample comes from a completed channel result, not from
UI polling. The bounded history stays in the scan's PSRAM observation cache;
compact landscape retains the signal and radio cards without the history graph. Sorting
by signal, name or channel retains selection by BSSID as new observations arrive;
duplicate SSIDs remain separate APs. Hidden networks have an explicit label.

- UP/DOWN selects a network; OK opens its live details without stopping discovery.
- Survey follows **networks → AP dashboard → selected function**.
  OK enters each level. BACK/LEFT returns one level, keeping the BSSID selection
  and discovery cache. The AP dashboard combines RSSI/channel/security cards with the four actions
  and stays pinned when signal sorting changes.
  Other AP pickers retain LEFT/RIGHT browsing and OK/BACK to return to their list.
- Connect to network uses this same live browser throughout: OK opens details;
  OK on **Connect** snapshots that BSSID, drains the scan, then joins using saved
  credentials or opens the password keyboard when no saved password exists.
  Open networks connect without a password. The browser and selection remain
  visible, paused, during and after connection. BACK from details returns to the
  same list; BACK from the list exits. There is no second results list. A running
  connection blocks scan resume/selection; BACK cancels its UI result. Rapid
  reentry waits for the previous connection worker to finish.
- Survey dashboard actions are Signal monitor, Observed clients, Save network
  and Network details. The dashboard shows authentication and advertised WPS;
  Network details groups security/ciphers, channel/frequency/band/PHY/country,
  SSID and BSSID into scrollable theme-aware cards. WPS means advertised support,
  not an active pairing window or proof that PIN enrollment is enabled.
  Signal/client views first stop and drain discovery, then passively observe the
  selected AP's fixed channel using the session-controlled RAW frame stream.
  No PCAP is written for these views and no microSD is required to observe.
  OK pauses/resumes; BACK stops capture before another action or scan can start.
  Returning to discovery leaves it paused; RIGHT explicitly resumes its cache.
- The observer filters by BSSID and channel and counts received management/data
  frames. Signal history is based only on frames transmitted by that AP.
  The client list holds up to 32 unicast stations seen in ToDS/FromDS traffic;
  client RSSI is recorded only from uplink frames. Downlink-only clients show
  `RSSI --`. This is observed traffic, **not an authoritative association list**:
  quiet clients may be absent, and dropped SPI/radio frames make counters partial.
  Control, WDS and malformed headers are excluded. Waiting and link-error states
  are explicit; no missing RSSI is presented as a measurement.
- Save network writes the selected discovery record (SSID, BSSID, channel,
  authentication mode and RSSI statistics) under `wifi/loot/networks/` on SD.
  Names use the BSSID plus boot-relative microseconds, not the untrusted SSID.
  The service reports success only after write, flush and close all succeed,
  and removes its own partial file on error. Survey CSV/JSON export also checks
  these failures and uses the current VFS mount status.
- LEFT on the list opens display filters (all/open/protected/2.4 GHz/5 GHz) and
  sorting. Filtering never changes which channels the radio scans.
- RIGHT pauses after the current channel drains; RIGHT resumes the retained
  session at the interrupted channel, preserving observations and completed sweeps.
- Wi-Fi Survey starts continuous dual-band discovery immediately. There is no
  mode/snapshot/timer configuration screen. Filters and sorting remain available
  in the browser. RIGHT pauses/resumes; BACK exits to Wi-Fi and exports JSON/CSV
  asynchronously, with a completion/failure toast. A new survey waits for the
  previous export before reusing its buffers.
- **Scan & Recon → Target Observer** selects a network directly in the live list
  with OK or a row tap and opens the existing Survey **Observed clients** view.
  Discovery stops before passive observation starts. BACK stops observation and
  returns to the same list with its BSSID selection, filter and scroll context;
  a second BACK exits to Scan & Recon. While the observer drains, the list shows
  Stopping observer and refuses another start/resume. No second AP list is built.
  This screen uses the existing `wifi_ap_inspect` owner instead of a separate
  polling worker. The UI-manager close hook cancels discovery/observation on
  programmatic navigation; startup failures remain visible and stale failure
  callbacks cannot close a later screen. Empty results are not labeled as
  connection failure, and an observer error offers retry or return to networks.
  The real-LVGL browser fixture includes the actual Target Observer entrypoint,
  direct selection, retained context, pending stop, errors/retry and reentry.
  This navigation change adds no wire operation; Companion/USB/BLE and UART
  continue using their existing scan/target observation contracts. The passive
  client view shares Survey's limits described above, including missing uplink
  RSSI and no claim of confirmed association.
- Other AP pickers still use BACK to finish and retain the discovered APs in
  their original selection screen. BACK there follows that screen's
normal navigation. The attack target picker recreates its owned results screen
after the live scanner deletes the outgoing screen; later page changes reuse
that results screen. Allocation failure returns to the Wi-Fi menu. This fixes
the invalid-screen access on BACK without changing radio transmission behavior.
`python3 tools/highboy/test_wifi_scan_return.py` exercises the production return
callback with host screen fakes: 100 reentries, empty/populated results, paging,
allocation failure/retry and stale completion. Hardware confirmation remains required.
LEFT/RIGHT pages through the remaining legacy AP selection lists.

The radio worker runs on core 0; all LVGL updates run on the UI thread. Results
are deduplicated by BSSID, with up to 128 records and RSSI observations in PSRAM.
SSID case is preserved: `Sandrinha` and `sandrinha` are distinct names. Different
BSSIDs remain separate even with identical SSIDs. The P4 live-scan and C5
Companion-scan host regressions cover these cases; a missing RF observation is
not evidence of name deduplication.
Storage insertion order stays stable during discovery (the UI sorts an index), and hidden beacons cannot erase
a previously discovered SSID. At capacity, existing records still update. A
stopped snapshot is saved through the existing SD-only AP JSON persistence path.

C5 scans one channel per asynchronous request with 120 ms dwell: active on
2.4 GHz and non-DFS 5 GHz (including primary channel 153), passive on DFS
channels 52–144, subject to the driver's country/channel restrictions. The
Companion AP survey uses the same policy unless the caller explicitly requests
a passive scan. Previously every 5 GHz slot was passive, relying only on a
beacon arriving within that short window; non-DFS discovery now also solicits
probe responses. This does not guarantee reception of an AP in a particular
RF environment. No country policy, channel mask, dwell budget or wire format
is overridden. Each slot
sets the SDK's explicit `channel` field, with no band-bypass bitmap. This avoids
the misleading per-channel "skip all 5G channels" warnings in AUTO mode without
switching the radio to a single-band mode for each scan. The original band mode
is restored if it had to be changed, and failed scans never expose stale results.
The paired
v2 SPI headers add Wi-Fi operations `0x56` (start slot), `0x57` (busy/error/count)
and `0x58` (indexed, 42-byte `spi_wifi_scan_record_t`). C5 keeps a dedicated
compact completed-channel snapshot containing SSID, BSSID, RSSI, channel and
authentication mode, avoiding a second SDK-native AP array in internal RAM;
P4 validates response sizes and merges it before advancing. Cancellation drains
the in-flight channel, then stops; failures preserve already collected records.
First/last-seen timestamps and a consistent record/statistics pair support the UI.
A new session or resume is rejected until the old worker has finished.
Global screen teardown stops the live UI before parent navigation; deletion is
an idempotent fallback. Allocation/start failure cannot stop a different session. The selected-AP worker lives in `Service/wifi/wifi_ap_inspect.c`;
UI code snapshots its mutex-protected state and never does radio or SD work.
The new observer API uses the existing C5 RAW/session protocol; no C5 firmware
change is required. `test_wifi_ap_inspect.py` covers frame direction, RSSI
ownership, bounds, cancellation/drain and storage failures. The LVGL browser
harness covers this navigation in portrait/landscape and light/dark themes.
Legacy console
one-shot scans and monitor-mode capture remain separate.

USB GPS acquisition and the Wardrive dashboard are described in [GPS receivers](../gps/README.md#usb-gps-for-wi-fi-wardriving). This USB transport uses the existing paired C5 survey protocol.

The separate C5 wardriving scan retains its 128-record indexed snapshot in an
explicit PSRAM allocation. It allocates on first use and reuses the buffer for
later generations; reads are rejected while scanning or after a failed scan.
If PSRAM is unavailable, the scan reports `ESP_ERR_NO_MEM` without starting
Wi-Fi or falling back to internal RAM. The paired wire contract is unchanged.
`python3 tools/highboy/tests/test_wardrive_memory.py` checks allocation failure,
retry, reuse, capacity, string termination and stale/busy/error requests.

**Both P4 and C5 applications must be updated for this interface.** P4 alone
cannot enable progressive discovery on an older C5. No flash is performed by
building either target.

Validation: `python3 tools/highboy/tests/test_wifi_live_scan.py` runs the production
P4 worker and C5 channel function with host mocks and sanitizers, including all
42 slot/channel mappings, stop, reentry, malformed replies, capacity,
deduplication, statistics, startup failure and band restore.
On hardware, check each screen in both orientations: APs arrive while scanning,
connection details return to the same list, Survey starts immediately, and repeated entry/exit
leaves no scanner running. Verify both bands and connection after stopping.


### Live browser reference and limits

The list → selected AP dashboard → function flow was reviewed against the official
[Wi-Fi Pineapple Pager Recon theme](https://github.com/hak5/wifipineapplepager-themes/tree/f1cc5c96efa7f6801fc0fac386b22913d458bfe8/themes/wargames/components/recon).
High Boy uses its own LVGL components, assets and layout for portrait/landscape;
no Hak5 code or artwork is included. Discovery supplies AP records; the separate
fixed-channel observer supplies only clients actually seen in received traffic.
Neither view claims a complete client inventory. Discovery now requests the
versioned extended STEP_RECORD response: authentication, secondary channel,
pairwise/group ciphers, PHY flags (including WPS) and country. The legacy
uint16-index request still returns its original compact record for older clients.
A new P4 falls back to compact records when an older C5 rejects the extended
request, and marks absent security metadata unknown rather than claiming WPS
is disabled. Update both chips to obtain full metadata. Channel width remains
unknown; no 6 GHz support is claimed. Passive AP functions reuse the C5 RAW stream.

`python3 tools/highboy/tests/test_wifi_live_scan_ui.py <host-lvgl-dir>` renders the
production browser using the LVGL host build from `test_keyboard_ui.py`. It checks
128 APs, stable BSSID selection, duplicate/hidden/long names, filters, sorting,
pause/drain/resume, partial-error results, retained timed completion, allocation failures,
programmatic navigation/deletion, live rotation, both orientations and both themes.
Set `HIGHBOY_LVGL_HOST` to that directory to include this test in `test.command`.
For platforms with a broken ASan runtime, `HIGHBOY_SANITIZERS=undefined` selects
UBSan for the backend tests; this does not claim ASan validation.

The [ESP SCAN screen](quick_scan.md) uses progressive AP discovery and MAC
vendor table, ranking BSSID/OUI/RSSI snapshots locally on P4. It does not invoke
the separate headless monitor-mode capture backend.

Split across **both firmwares**. The **C5 owns the real radio** (the full esp-idf
Wi-Fi stack, AP/STA, scanning, promiscuous capture, config persistence). The **P4
is a pure proxy**: every public call forwards to the C5 over the SPI bridge. Keep
this split in mind - the two `wifi_service` APIs look almost identical, but the
P4 one has no local Wi-Fi stack behind it.

Both headers share the same file-path defines:

```c
#define WIFI_AP_CONFIG_FILE      "config/wifi/wifi_ap.conf"
#define WIFI_KNOWN_NETWORKS_FILE "storage/wifi/know_networks.json"
```

Both are relative paths handed to the `storage_assets` API; the actual files
live on the C5 (it owns storage for Wi-Fi state).

---

# P4

`firmware_p4/components/Service/wifi/` - a **thin SPI-bridge proxy** to the C5.
There is **no local esp-idf Wi-Fi stack on the P4**: no APSTA mode, no NVS init,
no default event loop, no netif / static IP / DHCP server, no `cJSON`, no local
channel-hop task, and no LED signalling in this module. Every operation is a
`spi_bridge_send_command` (or `spi_bridge_run_scan`) to the C5.

## How state is read without blocking the UI

The header getters (`wifi_service_is_active` / `wifi_service_is_connected`) are
polled from an `lv_timer` on the LVGL thread. Doing a blocking SPI RPC there
froze the renderer whenever the bridge was busy (e.g. during a scan, which holds
the bridge mutex for seconds). So a background `status_poll_task` (pinned to
`SYS_CORE_RADIO`, priority `SYS_PRIO_BACKGROUND`) polls `SPI_ID_SYSTEM_STATUS`
once per second and caches `wifi_active` / `wifi_connected` into volatile flags;
the getters just read those flags. The same poll also feeds
`bluetooth_service_set_running_cached`.

## API Functions

### Initialization & Lifecycle

#### `wifi_service_init`
```c
void wifi_service_init(void);
```
Spawns the background `status_poll_task` (once). It does **not** bring up any
radio - the C5 owns that.

#### `wifi_service_deinit`
```c
void wifi_service_deinit(void);
```
Sends `SPI_ID_WIFI_STOP` to the C5 (functionally identical to
`wifi_service_stop`; there is no local stack to tear down).

#### `wifi_service_start` / `wifi_service_stop`
```c
void wifi_service_start(void);
void wifi_service_stop(void);
```
Forward `SPI_ID_WIFI_START` / `SPI_ID_WIFI_STOP` to the C5.

### Scanning

#### `wifi_service_scan`
```c
esp_err_t wifi_service_scan(void);
```
**Async, proxied.** The C5 runs the scan. This calls
`spi_bridge_run_scan(SPI_ID_WIFI_SCAN, SPI_ID_WIFI_SCAN_STATUS, NULL, 0)`, which
kicks the scan and polls the scan-status id **without holding the bridge mutex**
(so the UI and other peripherals stay free), returning once the C5 reports
completion. Returns `esp_err_t`.

#### `wifi_service_get_ap_count`
```c
uint16_t wifi_service_get_ap_count(void);
```
Fetches the last-scan count from the C5 via `SPI_ID_SYSTEM_DATA` (with the
`SPI_DATA_INDEX_COUNT` magic index). Returns 0 on bridge failure.

#### `wifi_service_get_ap_record`
```c
wifi_ap_record_t *wifi_service_get_ap_record(uint16_t index);
```
Fetches one scan record from the C5 (`SPI_ID_SYSTEM_DATA`, indexed) into a static
cache and returns a pointer to it, or `NULL` on failure. Sanitizes the SSID at
this single point for every consumer (console + UI): non-printable / non-ASCII
bytes become `?` (they hang LVGL's text renderer), and an empty SSID (hidden
network) is replaced with the placeholder `[rede oculta]`.

### Connection & Management

#### `wifi_service_connect_to_ap`
```c
esp_err_t wifi_service_connect_to_ap(const char *ssid, const char *password);
```
Forwards `SPI_ID_WIFI_CONNECT` to C5. A `NULL` password sends only the
32-byte SSID field to request saved credentials; `ESP_ERR_NOT_FOUND` means none
are available. An explicit password sends the full 96-byte `spi_wifi_connect_t`;
an empty string explicitly selects an open network. Both sides validate lengths,
including full 32-byte SSIDs and 64-byte PSKs. Credentials remain on C5; the
lookup never returns the saved password to P4.

Connect to network tries saved credentials when selecting a secured AP and opens
the keyboard only when absent. A failed attempt offers **Password** to replace
changed credentials. Success requires the selected SSID and a nonzero IP, rather
than an old cached connected flag. The footer shows connection progress; Back
cancels the local wait and closes its timer, without disconnecting an accepted
radio connection. Completion is synchronized and cannot open a keyboard or modal
after leaving/re-entering the screen. Only one connection worker can run at once.
Turning the radio off does not forget saved networks; selecting the network after
turning it on reuses the password. This does not add unsolicited boot-time joins.

`test_wifi_saved_networks.py` executes production proxy, dispatcher, C5 persistence
and UI connection functions with SDK/storage fakes and ASan/UBSan. It covers
radio-restart credential reuse, explicit open networks, failed password replacement,
read/write failures, malformed request lengths, timeout, cancellation and late
completion. `test_wifi_saved_ui.py` adds real host LVGL scanner replacement, timer
reuse/failure, themes and both orientations. These are host checks, not RF tests.
Update both P4 and C5 apps for the saved-credential request/status semantics;
existing known-network JSON files need no migration. App-only updates preserve
those files; flashing the C5 assets image replaces that filesystem with the
packaged zero-byte `know_networks.json` placeholder. A first lookup treats that
empty file as no saved networks. After a successful connection, the writer
replaces it with JSON; subsequent loads use the C5 asset loader's terminating
NUL without changing the on-disk format. `test_wifi_saved_networks.py` now uses
the production asset loader for its credential readback checks.

#### `wifi_service_is_connected`
```c
bool wifi_service_is_connected(void);
```
Returns the cached `wifi_connected` flag (refreshed by `status_poll_task`). Does
**not** hit the bridge.

#### `wifi_service_is_active`
```c
bool wifi_service_is_active(void);
```
Returns the cached `wifi_active` flag (refreshed by `status_poll_task`). Does
**not** hit the bridge.

#### `wifi_service_get_connected_ssid`
```c
const char *wifi_service_get_connected_ssid(void);
```
Fetches the STA SSID from the C5 via `SPI_ID_WIFI_GET_STA_INFO` into a static
buffer; returns it (NUL-terminated) or `NULL` on failure.

#### `wifi_service_change_to_hotspot`
```c
void wifi_service_change_to_hotspot(const char *new_ssid);
```
On the P4 this is just a wrapper around `wifi_service_set_ap_ssid(new_ssid)`.

### Promiscuous Mode

#### `wifi_service_promiscuous_start` / `wifi_service_promiscuous_stop`
```c
void wifi_service_promiscuous_start(wifi_promiscuous_cb_t cb, wifi_promiscuous_filter_t *filter);
void wifi_service_promiscuous_stop(void);
```
Forward `SPI_ID_WIFI_PROMISC_START` / `SPI_ID_WIFI_PROMISC_STOP`. The `cb` and
`filter` arguments are **ignored** on the P4 (the capture and its callback run on
the C5); the signature is kept for source compatibility. If the C5 replies
`ESP_ERR_NOT_SUPPORTED`, a warning is logged.

### Channel Hopping

#### `wifi_service_start_channel_hopping` / `wifi_service_stop_channel_hopping`
```c
void wifi_service_start_channel_hopping(void);
void wifi_service_stop_channel_hopping(void);
```
Forward `SPI_ID_WIFI_CH_HOP_START` / `SPI_ID_WIFI_CH_HOP_STOP`. The hopping task
itself lives on the C5.

### Configuration Storage

All setters forward to the C5, which persists to `WIFI_AP_CONFIG_FILE` and
applies any radio state change.

#### `wifi_service_save_ap_config`
```c
esp_err_t wifi_service_save_ap_config(
    const char *ssid, const char *password, uint8_t max_conn, const char *ip_addr, bool enabled);
```
Packs the fields into `spi_wifi_ap_config_t` and forwards
`SPI_ID_WIFI_SAVE_AP_CONFIG`. Returns `ESP_ERR_INVALID_ARG` if `ssid` is NULL.

#### Individual Setters
```c
esp_err_t wifi_service_set_enabled(bool enabled);       // SPI_ID_WIFI_SET_ENABLED
esp_err_t wifi_service_set_ap_ssid(const char *ssid);   // SPI_ID_WIFI_SET_AP
esp_err_t wifi_service_set_ap_password(const char *p);  // SPI_ID_WIFI_SET_AP_PASSWORD
esp_err_t wifi_service_set_ap_max_conn(uint8_t n);      // SPI_ID_WIFI_SET_AP_MAX_CONN
esp_err_t wifi_service_set_ap_ip(const char *ip_addr);  // SPI_ID_WIFI_SET_AP_IP
```
Each forwards one SPI command. `wifi_service_set_ap_password` /
`wifi_service_set_ap_ip` return `ESP_ERR_INVALID_ARG` on a NULL argument.

---

# C5

`firmware_c5/components/Service/wifi/` - this is where the **real Wi-Fi stack
lives**. It manages AP mode, STA mode, scanning, promiscuous capture, channel
hopping, and JSON config persistence directly on the esp-idf Wi-Fi driver.

## Functionality Overview

- **Initialization/Deinitialization:** NVS, Netif, default event loop + handlers,
  and the Wi-Fi driver, brought up in `WIFI_MODE_APSTA`.
- **Access Point (AP):** Configurable SSID, password, max connections, custom
  static IP (default `172.0.0.1`), DHCP server. Settings → Connections → Wi-Fi
  exposes exactly three gateway choices: `172.0.0.1`, `192.168.4.1` and
  `Custom` (with an IPv4 editor).
- **Scanning:** Active scan storing up to `WIFI_SCAN_LIST_SIZE` results.
- **Station (STA):** Joins external networks.
- **Promiscuous Mode / Channel Hopping:** Low-level capture plus a background task
  cycling channels for environment monitoring.
- **Configuration Persistence:** AP settings to/from `WIFI_AP_CONFIG_FILE`
  (`config/wifi/wifi_ap.conf`) via `storage_assets`.
- **Known Networks:** Connected credentials saved to `WIFI_KNOWN_NETWORKS_FILE`
  (`storage/wifi/know_networks.json`).

## API Functions

### Initialization & Lifecycle

#### `wifi_service_init`
```c
void wifi_service_init(void);
```
Initializes the Wi-Fi stack in `APSTA` mode: NVS (preserved on failure), default event
loop + handlers, AP config load (defaults `Darth Maul` / `MyPassword123`), static
IP and DHCP server. If the loaded config has `enabled == false`, the driver is
initialized but the radio is **not** started.

Before the radio starts, STA and SoftAP are configured for 20 MHz on both bands,
then for b/g/n/ax on 2.4 GHz and a/n/ac/ax on 5 GHz. The bandwidth is set first
to prevent a retained HT40 configuration from downgrading the PHY to 11n.
Automatic dual-band selection is applied only after `esp_wifi_start()` succeeds;
the SDK rejects it while stopped. Normal starts, hotspot changes and settings
rollback use the same checked start helper. A band-configuration failure stops
the newly started radio; if that cleanup fails, active state remains set and
the error is reported. No Wi-Fi log level is lowered to hide errors.

After each successful radio start, C5 emits `RADIO_DIAG` lines with the queried
Wi-Fi mode, band mode, primary/secondary channel, country code, country policy,
2.4 GHz range and 5 GHz channel mask. Each query reports its own error; unavailable
values are not presented as a valid snapshot. These are read-only diagnostics:
they do not select a country, change channels or alter startup success.

For ESP-IDF v6.1, a SoftAP error labeling channel 161 as DFS can also indicate
that the channel is outside the active regulatory domain: the driver's DFS
lookup rejects an unmatched country/channel rule. Check the reported country
and mask before interpreting this as radar-channel support. The SDK's world-safe
`01` table includes 5 GHz channels 36–64, with mask `0x000001fe`; it does not
include channel 161. The SDK BR table includes the range containing 161 without
the DFS flag. See the [pinned regulatory table](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_wifi/regulatory/esp_wifi_regulatory.txt).
Regional configuration belongs to the individual deployment: the SDK country-code
API validates and persists it in NVS. Guarded application-only updates preserve
that partition. A failed hotspot start restores its previous AP configuration
and MAC, so seeing the original MAC after a channel error is a recovery result.

The user-facing selector is **Settings → Connections → Wi-Fi → Region**.
`wifi_service_get_region()` queries the current SDK country/range/mask;
`wifi_service_set_region(code, out_state)` validates the shared SDK catalog,
serializes access, calls `esp_wifi_set_country_code(code, false)` and verifies
readback before returning success. Explicit selection disables automatic country
adoption; ordinary startup preserves the current setting. SDK/readback failure
attempts to restore the prior snapshot and logs a rollback failure separately.
No arbitrary channel masks or DFS overrides are exposed. Selection requires no
active scan/session, capture, hopper, temporary hotspot or connected uplink;
an active radio must be on a 20 MHz 2.4 GHz channel 1–11. The AP is not restarted.
See [connection settings](../connection_settings/README.md#wi-fi-region) for
controls, C5 NVS persistence, failure handling and Companion/UART parity.

Historical hardware diagnosis on 2026-12-21 confirmed `country=01`, policy AUTO and mask
`0x000001fe` on the connected C5. A temporary, host-tested boot probe configured
BR through `esp_wifi_set_country_code()` and, after another reboot, observed
`country=BR`, AUTO, channels 1–13 and mask `0x03effffe`. Both AP configuration
with channel 161 and `esp_wifi_set_channel(161, WIFI_SECOND_CHAN_NONE)` returned
`ESP_OK`; channel readback was 161 and restoration to channel 1 returned `ESP_OK`.
The probe was removed from the normal source, and guarded application updates
installed and verified the normal image in both C5 OTA slots. Another reboot of
that normal image retained BR and the same mask, with the P4/C5 link alive and
no temporary channel probe. This qualifies channel admission on that device,
not a complete client-association or deauthentication test.
The final P4 image was installed through the guarded inactive-slot update and
remained selected after reboot, reporting normal boot with no pending OTA
verification. A separate C5 reboot retained the normal image, BR and a live link.

`python3 tools/highboy/tests/test_wifi_radio_startup.py` exercises actual init/start
functions with SDK fakes: retained HT40, enabled/disabled boot, repeated start,
restart, configuration failures, failed cleanup, bounded country diagnostics and
independent diagnostic-query failures without changing startup. AP settings rollback is
covered by `tools/bluetooth/test_connection_backend.py`. These are host checks;
the hardware run also verified live discovery on both bands through the native
network browser. Connection stability with an associated client still requires
physical validation.

#### `wifi_service_deinit`
```c
void wifi_service_deinit(void);
```
Fully shuts down the service: stops the driver, unregisters handlers, deinits the
driver, frees mutexes, and clears static state.

#### `wifi_service_start` / `wifi_service_stop`
```c
void wifi_service_start(void);
void wifi_service_stop(void);
```
Start or stop the driver without full deinit. `wifi_service_stop` also clears
stored scan results.

#### `wifi_service_is_busy`
```c
bool wifi_service_is_busy(void);
```
Returns `true` while a capture (promiscuous sniffer) is running.

#### `wifi_service_set_power_save`
```c
void wifi_service_set_power_save(bool deep);
```
Sets the Wi-Fi modem-sleep depth via `esp_wifi_set_ps`: `deep == true` selects
`WIFI_PS_MAX_MODEM`, otherwise `WIFI_PS_MIN_MODEM`.

### Scanning

#### `wifi_service_scan`
```c
void wifi_service_scan(void);
```
Performs an active Wi-Fi scan (mutex-guarded, stops channel hopping first). Stores
up to `WIFI_SCAN_LIST_SIZE` results and gives LED feedback (red on failure, blue
on success).

#### `wifi_service_get_ap_count`
```c
uint16_t wifi_service_get_ap_count(void);
```
Returns the number of networks found in the last scan.

#### `wifi_service_get_ap_record`
```c
wifi_ap_record_t *wifi_service_get_ap_record(uint16_t index);
```
Returns a pointer to a specific scan result, or `NULL` if the index is invalid.

### Connection & Management

#### `wifi_service_connect_to_ap`
```c
esp_err_t wifi_service_connect_to_ap(const char *ssid, const char *password);
```
Connects (as STA) to an external AP.
- Auth mode chosen by password presence (WPA2_PSK or OPEN).
- Disconnects any existing connection first.
- **Persistence:** saves the active STA SSID/password to `WIFI_KNOWN_NETWORKS_FILE`
  only after `IP_EVENT_STA_GOT_IP`. Failed attempts do not overwrite the previous
  credentials. Identical credentials are not rewritten on each DHCP event.
  The event callback copies a bounded credential snapshot to a nonblocking FIFO;
  the `wifi_save` task performs JSON, file I/O and save-result logging. No file
  access runs on the small default `sys_evt` stack. The copy remains valid if
  the radio stops or a different connection is requested before the write.
- A `NULL` password loads a saved entry and returns `ESP_ERR_NOT_FOUND` before
  changing the radio if absent. An empty string explicitly joins an open network.
- JSON allocation, parse and write failures are logged without claiming a save;
  an unreadable existing file is retained. File writes use the storage service's
  checked temporary-file replacement.

The writer is initialized before registering Wi-Fi events and retried before a
connection request if allocation previously failed. It owns four PSRAM queue
slots for the boot lifetime, with an internal queue control block and an 8 KiB
internal task stack. Flash writes can disable cache, so this stack deliberately
uses internal RAM; see [ESP-IDF's C5 external-RAM restrictions](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32c5/api-guides/external-ram.html).
It blocks on the queue at `SYS_PRIO_BACKGROUND` / `SYS_CORE_MAIN`, with no
periodic polling or power lease. Radio stop/deinit retains this storage worker
so accepted saves can finish; reinitialization reuses it. Failed initialization
unwinds resources and rejects new connection requests until a retry succeeds.
A full queue logs a save error and leaves the connection and accepted entries
intact; a subsequent IP event can retry. Persistence is asynchronous: wait for
`Known network saved` before resetting if retaining a new credential matters.

`test_wifi_saved_networks.py` asserts that storage never runs in the IP callback,
and checks queue saturation, immutable snapshots, FIFO writes, DHCP duplicate
suppression, allocation/task failures and retry. These host tests do not measure
FreeRTOS stack high-water marks. The original on-device failure was a `sys_evt`
stack protection fault immediately after obtaining IP; repeat connection,
radio off/on and saved-credential reuse on hardware to validate the correction.
The pinned C5 compiler's `-fstack-usage` check reports 32-byte and 304-byte local
frames for `event_handler` and `queue_known_network` respectively. Those figures
exclude callees and are not runtime stack margins. This correction changes only
the C5 application; the existing paired protocol and stored files are unchanged.

#### `wifi_service_is_connected`
```c
bool wifi_service_is_connected(void);
```
Returns `true` if connected to an external network and holding an IP. This is
**the C5's own STA connection**, set by `IP_EVENT_STA_GOT_IP` and cleared by
`WIFI_EVENT_STA_DISCONNECTED`. It says nothing about a monitored AP restarting
or another client's reconnection. Capture observations must come from received
frames for the relevant BSSID/station, independently of this getter.

#### `wifi_service_is_active`
```c
bool wifi_service_is_active(void);
```
Returns `true` if the service is started (driver up, interface up).

#### `wifi_service_get_connected_ssid`
```c
const char *wifi_service_get_connected_ssid(void);
```
Returns the connected SSID, or `NULL` if not connected.

#### `wifi_service_change_to_hotspot`
```c
void wifi_service_change_to_hotspot(const char *new_ssid);
```
Reconfigures the AP to an **Open** network with the given SSID: briefly stops the
driver, sets `authmode` to `WIFI_AUTH_OPEN`, restarts with the new config.

### Promiscuous Mode

#### `wifi_service_promiscuous_start`
```c
void wifi_service_promiscuous_start(wifi_promiscuous_cb_t cb, wifi_promiscuous_filter_t *filter);
```
Enables promiscuous (sniffer) mode with the given packet callback and filter mask
(e.g. `WIFI_PROMIS_FILTER_MASK_MGMT`; `NULL` for no filter).

#### `wifi_service_promiscuous_stop`
```c
void wifi_service_promiscuous_stop(void);
```
Disables promiscuous mode and clears the callback.

### Channel Hopping

#### `wifi_service_start_channel_hopping`
```c
void wifi_service_start_channel_hopping(void);
```
Starts a background task cycling channels 1..13 (250 ms cadence via
`esp_wifi_set_channel`), useful for promiscuous applications (e.g. deauth
detection). Both the task stack and TCB are allocated in **PSRAM** (`SPIRAM`) to
spare internal RAM.

#### `wifi_service_stop_channel_hopping`
```c
void wifi_service_stop_channel_hopping(void);
```
Stops the channel-hopping task and frees its resources.

### Configuration Storage

#### `wifi_service_save_ap_config`
```c
esp_err_t wifi_service_save_ap_config(
    const char *ssid, const char *password, uint8_t max_conn, const char *ip_addr, bool enabled);
```
Validates SSID (1–32 bytes), password (empty/open or 8–63 bytes), maximum
clients (1–8) and optional IP. Serializes before touching the radio, then applies
AP settings and requested running state. Writes `WIFI_AP_CONFIG_FILE` only after
hardware success; driver or write failure attempts to restore the previous AP/IP
and radio state. The SPI dispatcher rejects competing scans/sessions and
terminates fixed-width input strings before validation.

The P4 [connection settings menu/service](../connection_settings/README.md) owns
user edits, persistence and boot restoration. Its password is the Highboy hotspot
password; external-network credentials remain in Connect to network.

#### Individual Setters
Helpers that update a single parameter while preserving the rest, auto-saving and
triggering state changes when `enabled` toggles.
```c
esp_err_t wifi_service_set_enabled(bool enabled);
esp_err_t wifi_service_set_ap_ssid(const char *ssid);
esp_err_t wifi_service_set_ap_password(const char *password);
esp_err_t wifi_service_set_ap_max_conn(uint8_t max_conn);
esp_err_t wifi_service_set_ap_ip(const char *ip_addr);
```

**Internal loader:** an internal `load_ap_config` runs during init. If `enabled`
is `false` in the config, `wifi_service_init` brings the driver up but does **not**
start the radio.

## Internal Implementation Details

### Event Handling
A static `event_handler` (registered for `WIFI_EVENT` and `IP_EVENT`) manages
station connect/disconnect and IP-assignment events, logging and driving LED
feedback (green on connect / IP, red on disconnect).

### Thread Safety
A mutex protects the scan path (`wifi_service_scan`) against concurrent scan
requests.

### Channel Hopping Task
Runs as a static FreeRTOS task; stack and TCB are placed in **PSRAM** (`SPIRAM`)
to preserve internal RAM.

### Memory & String Handling
`cJSON` is used for config parse/serialize; SSIDs/passwords are copied with
`strncpy` plus explicit NUL-termination.
</content>
</invoke>

## Integrated dual-band analysis

The integrated C5 enables automatic 2.4/5 GHz band selection and provides
`wifi_service_scan_ex()` for explicit band, passive/active mode and dwell times.
P4 survey screens use SPI proxy results rather than local radio access. Scan band
selection is scoped to the scan and restored afterward. Packet analysis supports
band-constrained capture and counter-only monitors.

C5 channel-hopping and sniffer stream tasks are pinned to `SYS_CORE_MAIN`;
P4 proxy/UI workers use the central `sys_prio.h` policy. Availability of bands and
channels still depends on the configured radio and region. Source/host validation
does not establish physical reception or packet-capture reliability.

### Handshake capture and lifecycle

Capture timing belongs to the C5 Wi-Fi service; received frames feed observations
from the C5 sniffer. The P4 owns the proxy/session interface and presentation.
Do not open P4 SPI client sessions from C5 application code. The manual console
command uses the existing asynchronous deauther session API, reports start
failure through its return code, and makes no claim about a client's reconnection.
It is separate from the lab capture window and its per-boot budget.
Verbose sniffer diagnostics use `ESP_LOGD` instead of per-frame stdout/flush.

The P4 handshake screen allocates its polling task stack in PSRAM, preserving
internal DMA memory for peripherals. Capture-start failure and task-allocation
failure are shown on screen instead of leaving a false capturing state. Back
and programmatic navigation request cancellation through the registered close
hook; deletion is a fallback. Updates carry a generation token so a closed
session cannot update a later screen. Re-entry while the previous worker is
still stopping reports that state and keeps Back available instead of reviving
the old worker. The worker stops the capture it successfully started before
releasing its busy state. These paths require hardware acceptance under sustained
capture and repeated entry/exit; host tests do not validate RF capture quality.

The handshake screen starts the EAPOL filter with SD persistence. Default EAPOL
and PMKID captures use one file per BSSID in `/sdcard/wifi/loot/handshakes/`:
`<sanitized-SSID>_<12-digit-BSSID>.pcap`. ASCII letters, digits, `_` and `-` are
preserved; other SSID bytes become `_` in the filename only. Original SSID bytes
remain in the captured frame. Same-name APs have separate files. Existing files
for a BSSID are found by suffix, checked for a compatible header and complete
records, and appended across capture sessions. Invalid/truncated files are
reported as errors, never overwritten. If a known SSID changes, the established
filename is retained; newly observed metadata is appended on a subsequent session.

No file is created for an AP until an EAPOL frame arrives. A frame arriving before
SSID identification creates `hidden_<BSSID>.pcap`; a later identifying frame is
appended and the file is renamed without replacing an existing destination.
Until that identification arrives, conversion may lack the required SSID. APs
with no EAPOL traffic only occupy the bounded metadata cache and create no files.
The P4 cache has 32 entries in PSRAM, with replacement; eviction does not delete
files. At most one file is open while appending. Each append checks write/close
results. The per-AP PCAP uses raw 802.11 link type 105 with the received FCS removed.

C5 also forwards beacons, probe responses and association/reassociation requests
in these filters. Beacon and probe-response forwarding is limited separately to
one of each per AP every five seconds, within the existing 128-AP table. P4 caches
an identifying frame and writes it with that AP's EAPOL traffic. This preserves
SSID/BSSID metadata without saving every surrounding beacon. No probe injection
is performed by this path; EAPOL/PMKID hopping additionally schedules the
three-frame deauthentication batch described above. Both chips must be updated.

An explicitly opened capture file retains the single-file radiotap path used by
console callers; its header must be written and flushed before radio start.
The UI worker refreshes C5 statistics and checks storage status every second.
Statistics, session or storage failures stop capture and keep Back available.
Default per-AP capture copies each complete SPI frame into a bounded 128-slot
PSRAM queue (2048 bytes per frame, about 264 KiB plus an 8 KiB writer stack).
A separate P4 service task serializes SD writes and close operations. The SPI
callback never waits for SD or queue space. PCAP timestamps represent P4 frame
receipt, including cached AP metadata, rather than delayed disk writes.
Queue overflow or contention drops the new frame and increments a visible loss
counter; it never overwrites a frame being written. The first loss also emits a
warning log/LED. SD failure latches an error and discards remaining queued frames,
counted separately. Pending/peak/lost/failed counters are shown in the storage card.
Stopping closes admission, drains accepted frames, and only then frees queue and
AP-cache memory. BACK shows “Finishing SD writes...” until this completes. The
explicit-file radiotap path remains synchronous. `wifi_sniffer_flush_capture()`
checks the per-AP writer status; it is not a queue-drain barrier. Stale session
callbacks are rejected before enqueueing. A write failure is latched; no later records are appended to a damaged
stream. Successful close/flush does not guarantee survival of power loss or that
every frame observed on C5 arrived at P4. The public capture-path getter returns
the directory for per-AP mode; `AP capture:` and `AP identified:` logs show files.

The handshake screen refreshes every second with the channel, received-packet
count, successfully saved EAPOL count/bytes, and the eight most recently updated
AP files (newest first). UP/DOWN scrolls within chrome bounds in both orientations;
BACK stops capture, waits for pending SD writes, then exits. Files remain on SD after leaving the screen.
The list uses the sanitized filename/SSID plus BSSID so equal names remain distinct;
unknown names show `hidden` and a name-pending status, updated after SSID discovery.
Counters cover this session, not pre-existing PCAP contents. The bounded recent
list is not a full SD inventory. First saved EAPOL for an AP outside that list emits
`EAPOL saved:` and the semantic INFO LED (purple by default); repeated packets for
listed APs update counters without repeated flashes. Metadata alone or failed
writes never signal capture success. Snapshots are copied under the capture mutex,
then published to LVGL through a generation-checked asynchronous update. Capture
errors remain visible with BACK usable. C5 observations are displayed separately
from persisted P4 records; saving EAPOL alone does not prove a complete handshake.

The EAPOL-pair observation accepts **M1+M2, M2+M3 or M3+M4**; PMKID remains
an independent capture condition. It means an adjacent pair was observed on C5,
not four-way completion, MIC verification or proof of a usable saved PCAP.
M3+M4 alone may lack the SNonce needed by an offline verifier; preserve the other
EAPOL records and validate the exported file separately.

The receive path admits a bounded LLC/SNAP EAPOL frame to the PCAP even when its
Protected bit or ToDS/FromDS direction is unconventional. Those frames still
count as received, but are excluded from handshake classification unless they
pass the stricter bounds, descriptor, length and direction checks below.
Matching requires the same AP/station, key-descriptor type and key version,
with each message no older than ten seconds. M1/M2 and M3/M4 require equal replay
counters; M2/M3 requires the latter to be exactly one greater, checked across the
full eight-byte counter without accepting overflow. Skipped replay values from
retransmissions are deliberately not guessed. Messages can arrive in either
order. Up to sixteen AP/station sessions retain separate timestamps and counters
for each message; stale observations expire and a full table replaces a session.
M1/M2/M3 require a nonzero nonce. M4 requires a zero nonce, no key data and the
Secure flag for RSN; legacy WPA can omit Secure. Group-key, error/request and SMK
frames are excluded. Frame/header bounds, LLC/SNAP, EAPOL-Key type, descriptor,
declared lengths and AP/client direction are checked before classification.
The conventional 16-byte-MIC WPA/RSN layout is used; this is not a classifier for
all WPA3/Enterprise variants (such as the 24-byte-MIC layout). Valid EAPOL
records with unsupported layouts remain in the PCAP without being classified. PMKID detection
accepts a bounded plaintext KDE or RSN PMKID list. Encrypted key data is not parsed.
The detector does not transmit probe requests from the Wi-Fi callback.

A bridge-streaming C5 session does not allocate or fill a duplicate 200 KiB PCAP
buffer; a counter-only monitor also needs no PCAP buffer. The paired SPI v2 sniffer statistics append lab-attempt/failure counters and
remaining hold time; both firmware applications must be updated. Host tests `test_handshake_parser.py`, `test_sniffer_pcap.py` and
`test_handshake_lifecycle.py` exercise all three pairs in either order, isolation,
replay carry/overflow, expiry/clock wrap, malformed PMKID data, storage
failure and cancellation with ASan/UBSan. They do not measure RF reception or
validate the saved file against a real AP exchange. The EAPOL field definitions
follow the pinned SDK's `wpa_supplicant/src/common/wpa_common.h`.
`test_ap_capture.py` executes the production writer with synthetic frames and real
host files: AP isolation, duplicate names, late SSID discovery, restart/append,
filename sanitization and damaged-file rejection. When `tshark` is available it
also checks that the generated PCAP exposes EAPOL and identifying management
frames. This does not establish Hashcat conversion or RF capture success on hardware.

For acceptance, start Handshake with an SD card, reconnect a client to an owned
WPA2 test AP, exit with Back and inspect the logged per-AP PCAP. Check its SSID,
BSSID and EAPOL messages in Wireshark, then verify conversion with hcxpcapngtool.
Repeat entry/exit to confirm the same AP file grows; test a second BSSID with the
same SSID to confirm separation. Inspect errors rather than relying on the C5
EAPOL-pair observation as proof of saved records.

The UI uses hopping; the existing sniffer API can select a fixed channel, which
is not a BSSID filter. For EAPOL/PMKID hopping only, C5 now uses a deterministic
passive dwell policy: 120 ms for an unobserved channel, at least 200 ms after a
beacon/probe response, 750 ms after observed authentication/association, and
1000 ms after a structurally bounded EAPOL frame. Repeated activity extends the
visit up to a hard 2000 ms cap, except for the bounded lab AP observation
window described below, then the channel-selection policy runs again. Timing is
checked every 20 ms (plus task scheduling/channel-switch overhead). Other hopper
users retain a 250 ms dwell. Band lists are unchanged: dual-band visits 22 channels;
the empty-channel nominal cycle falls from 5.5 s to 2.64 s, while activity extends
it. These are configured timing estimates, not measured capture performance.

Observations only update synchronized timing state, never perform radio/I/O calls
inside the receive callback. Events from a different channel or after a committed
hop are ignored. Stop clears the policy so later tools do not inherit a hold.
`test_capture_hopping.py` exercises production timing with a fake clock, including
hold caps, stale observations and reset. C5 must be updated to use this policy;
the lab action/status extension also requires the matching P4. Test repeated phone reconnection with a
saved password against a known AP and compare with fixed-channel reception.

Source comparison (2026-11-13): [Bruce sniffer](https://github.com/BruceDevices/firmware/blob/main/src/modules/wifi/sniffer.cpp)
uses a separate writer queue and exposes manual channel selection in its sniffer
loop; the presence of a `HOP_INTERVAL` define alone does not prove its use.
[Pwnagotchi agent](https://github.com/evilsocket/pwnagotchi/blob/master/pwnagotchi/agent.py)
groups APs by channel, orders populated channels first and controls dwell via
Bettercap. Its waits also relate to active operations, so its results cannot be
attributed to ML or hopping alone. These sources informed the comparison; the Gutem handshake adaptation is
attributed separately below.

Capture hopping uses recent activity to select revisits as described below. The default per-AP P4 path
uses the writer queue described above; C5 stream queues can still drop frames
when full. The Wi-Fi sniffer dispatch queue is bounded to 128 records and uses
explicit PSRAM storage; the bridge stream ring remains a separate bounded stage.
P4 loss counters do not account for losses before SPI frame assembly.
Host tests (`test_capture_queue.py`, `test_ap_capture.py`) verify bounded storage,
copy ownership, FIFO order, receipt timestamps, concurrent drain, SD failure and
restart. These mocks do not establish capture performance on hardware. A broad scan listens on one channel
at a time and can still miss an entire exchange on another channel; holding a
channel helps only after activity is actually observed.


### Capture memory placement

C5 AP metadata, handshake sessions, channel scores and AP activity histories use
explicit `MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT` allocations. Capacities remain
128 known APs, 16 handshake sessions, 32 channels and 64 activity entries. The
four tables occupy 6,464 bytes on C5, excluding allocator overhead. They are
allocated in task context before capture starts, with partial allocations freed
on failure and no fallback to internal RAM. START fails if preparation fails.
The bounded allocations are retained for reuse across stops/restarts, avoiding
freeing storage that late RX callbacks could still reference; session histories
are cleared on restart. Locks and the per-boot BSSID attempt/captured ledger stay
in internal RAM. Linker headroom is a static budget, not measured runtime heap.

### Recent-activity channel selection and Gutem attribution

For EAPOL/PMKID capture on C5, the hopper first visits every channel in the selected
band plan. Subsequent visits use a bounded, deterministic recent-activity score:

- A distinct BSSID contributes one AP point at most once per 30 seconds. Beacon
  and probe-response frames share that allowance; repeated beacons do not inflate
  it. BSSID must be nonzero/unicast, and beacon source must match BSSID.
- Association/authentication contributes four points, and a structurally validated
  EAPOL-Key contributes eight. Each class is limited to once per BSSID/channel per
  second. These are observations, not proof of a complete or persisted handshake.
- Each channel score saturates at 64 and halves every 30 seconds. Time since the
  previous visit adds up to 20 points; ties prefer the older visit.
- Unvisited channels take precedence. Once the oldest visited channel has waited
  five seconds, it takes precedence over scores. Five seconds is a revisit trigger,
  not a hard RF latency guarantee: current dwell and other overdue channels still
  take time. Without a lab AP observation window, the nominal conservative bound is five
  seconds plus two seconds per channel, excluding scheduling/radio overhead.
  Lab AP windows can add up to 15 seconds to a visit and delay exploration. Initial exploration and channel-change failures also consume time.
- The selected channel may remain the same if it wins again. The existing
  association/EAPOL dwell extension remains; empty channels still use 120 ms.

The capture scheduler accepts beacon/probe-response observations only when their
complete IE list contains a structurally valid RSN or WPA element. It validates
version, selector-list counts, optional capabilities and RSN PMKID-list bounds;
omitted trailing fields use protocol defaults, as in the pinned SDK parser.
Empty elements, partial fields, truncated trailing IEs and duplicate RSN/WPA
elements are rejected. This is structural validation, not proof that an advertised
cipher is supported, that a handshake can be obtained, or that TX will succeed.
Open networks with neither RSN nor WPA are excluded. The current implementation
has no SSID-name filter and does not consult the client table.

A matching M1+M2, M2+M3 or M3+M4 observation, or detected PMKID marks its BSSID independently of the
single-result UI flags. Both PMKID KDE and RSN-list paths mark observations, even
when another AP has already produced the session's first badge. The shared
64-entry boot ledger also reserves a record for an AP observed before its first
attempt; a record with zero attempts but an observation is occupied, not reusable.
Repeated marks are idempotent. A full ledger never evicts a record; untracked APs
cannot receive new attempts while it remains full.

Marking an AP cancels its not-yet-claimed pending action without touching another
AP's action or shortening an existing listening window. An action already claimed
by the worker cannot be recalled. The observation and attempt ledger survives
capture stop/restart until C5 reboot. **Observed on C5 is not saved on P4:** the
suppression flag does not acknowledge SD persistence, MIC verification or a full
four-message handshake. Loss on SPI or SD failure can still leave no usable PCAP;
consult P4 saved-record/error indicators separately.

C5 reception only schedules a bounded action. The channel-hopper task invokes a
registered application callback after releasing the observation lock. Service
owns timing/budgets; Applications supplies the checked three-frame radio adapter.
There is no Service-to-Applications include or P4 session API on C5. The adapter
checks the actual channel, does not retune it, attempts the three frames in order,
returns the first SDK TX error while still attempting the rest of the batch, and
does not start the continuous deauther worker or bypass the SDK's frame validation.
A rejected transmission remains a failure, not a successful deauthentication.

Each visit schedules at most one AP action and then listens for **15 seconds from
the batch's completion**, including failed calls. The three frames are attempted
consecutively and cannot extend the window. After expiry the ordinary channel
selector resumes. A later attempt requires another identifying frame on a
subsequent visit; each BSSID has at most **three reserved attempts
per C5 boot**, across channels, stop/restart and band changes. Cancellation of a
pending action still consumes its reservation. The static 64-BSSID ledger never
evicts; when full, additional APs remain passive until reboot.

Stopping synchronizes with an in-flight TX call, cancels pending work and clears
the hold before deleting the hopper and freeing its stack. Fixed-channel capture
and non-EAPOL/PMKID modes do not schedule lab actions. The sniffer's EAPOL/PMKID
hopping modes enable this scheduler; starting Handshake enables this behavior.
No inference is made from `wifi_service_is_connected()` or from a successful TX
return about AP availability, client reconnection or handshake completeness.

The P4 screen shows remaining hold seconds, last per-AP attempt
number, total attempted TX calls and failures for this session. INFO means the
C5 driver accepted a TX call; warnings mean it rejected one. Packet persistence
and EAPOL-pair/PMKID indicators retain their separate meanings. Both SPI header copies
append the same six-byte status tail within the existing payload limit; no new
operation is allocated. Install matching P4/C5 apps for the status display.

History contains at most 32 channel records and 64 BSSID/channel records. Full AP
history replaces the least recently observed entry, so deduplication is bounded,
not a lifetime inventory. Channel scores remain capped even under cache churn.
Only observations on the current visit update history. Stop and band-plan changes
clear it; no NVS/SD persistence, allocations or radio calls occur in the observation
callback. Non-capture tools retain round-robin hopping and their existing dwell.

Credit for the scheduling ideas (decaying activity, weighted selection, and
periodic exploration) goes to **Gutem and contributors, pwnagotchi-esp32**:
[radio scheduler at revision 976a8afab0745693e0d9693dd1e72bf9e9a7f700](https://github.com/Gutem/pwnagotchi-esp32/blob/976a8afab0745693e0d9693dd1e72bf9e9a7f700/firmware/pwnagotchi-esp32/radio_scheduler.cpp).
Its [NOTICE](https://github.com/Gutem/pwnagotchi-esp32/blob/976a8afab0745693e0d9693dd1e72bf9e9a7f700/NOTICE)
credits Copyright (C) 2026 Gutem and contributors and specifies GPL-3.0-only.
The Highboy scheduler uses BSSID deduplication and oldest-visit deadlines
instead of the upstream 12-work-choice exploration interval, retains Highboy's
short dwell policy, and has no ML dependency. The scoped lab TX workflow above
supersedes the previous passive-only AP/client hold.

Handshake pair recognition in C5 `wifi_sniffer.c` is adapted from Gutem's
[`capture_model.cpp` (`hs_complete`)](https://github.com/Gutem/pwnagotchi-esp32/blob/976a8afab0745693e0d9693dd1e72bf9e9a7f700/firmware/pwnagotchi-esp32/capture_model.cpp).
The upstream copyright is Copyright (C) 2026 Gutem and contributors; the
upstream-derived logic retains GPL-3.0-only terms, without the "or later" option.
Its notice is preserved immediately above `track_handshake`, alongside the
HIGH CODE adaptation notice dated 2026-11-14. Local changes integrate the logic
into C with AP/client correlation, replay and descriptor/key-version checks,
and per-message expiration. The revision linked here is the verified reference;
the original copy revision has not been established. The project's first-party
header does not replace the license terms of the upstream-derived logic.

`tools/highboy/tests/test_capture_hopping.py` runs the production policy with a
controlled clock and sanitizers, checking initial survey, score preference,
deduplication, aging, saturation, bounded revisits, stale events, band changes,
stop/restart, legacy dwell, RSN/WPA bounds, malformed IE tails, per-BSSID
observations before/after attempts, pending-action cancellation, deferred TX, TX failure,
15-second expiry, per-BSSID boot budgets, invalid MACs and ledger exhaustion. This is host validation, not RF
performance evidence.
The lab capture update requires matching C5 and P4 applications. The P4 writer
queue remains responsible for SD persistence. Hardware acceptance compares
repeated reconnections on an owned AP against fixed-channel capture, then repeats
with APs on different channels; inspect saved EAPOL frames and P4 queue losses.

## Hotspot authentication

The shared C5 AP service uses WPA2-Personal (`WIFI_AUTH_WPA2_PSK`) whenever
its configured password is nonempty, both at boot and when applying settings.
An empty password retains open authentication. Restarting the device does not
switch a protected AP to legacy WPA/WPA2 mixed mode. Native settings and Companion
BLE/USB/WebUI use the same service; no protocol change is required.
`test_wifi_radio_startup.py` checks protected/open boot configurations with the
radio enabled and disabled. Physical iPhone association remains a hardware check.

## Ethernet-backed hotspot

Hotspot includes **Share USB Ethernet**, opening the
[Ethernet sharing screen](../ethernet_share/README.md). It waits for adapter/link
and DHCP before starting the AP shown in the Hotspot preset. Wi-Fi must be off
before entry; sharing applies that preset, reserves the radio and stops on Back.
Opening the Wi-Fi menu does not start the radio or persist an enabled preference.
The Connections setting and Home/main-menu quick switch remain available to turn
it off before following this menu path.

The Hotspot screen and USB Ethernet sharing use the shared firmware preset in
`firmware_p4/components/Service/wifi/include/wifi_hotspot_preset.h`. Its current
values are `HighBoy_AP`, open authentication, `172.0.0.1` and eight clients.
See [Ethernet sharing](../ethernet_share/README.md) for application and persistence.

## CPU buffer memory placement

The P4 sniffer reassembly buffer and common-port file parsing scratch buffer
use external BSS (PSRAM). Their sizes, scan ordering and deadlines are unchanged.
The C5 radio and TCP/UDP scanner implementation is unaffected.

## C5 memory lifecycle

The bounded AP result cache uses explicit PSRAM allocation before Wi-Fi startup;
allocation failure does not fall back to internal RAM. The cache stays valid for
result readers through radio stop. The credential writer is created on the first
connection request, before association, rather than at boot. Once created, its
8 KiB internal stack remains until reboot so queued flash saves can finish even
when the radio stops. Flash-writing stacks must not move to PSRAM.

The Wi-Fi driver/netifs still remain initialized while the radio is stopped.
Existing scan, configuration rollback and Ethernet workflows depend on this
contract; this change does not substitute driver destruction for radio stop.

## WPA3 Personal station connections

Normal and provisioned STA connections explicitly select `WPA3_SAE_PWE_BOTH`,
allowing hunting-and-pecking and H2E access points. The C5 defaults pin WPA3 SAE
and H2E support on. PMF remains capable, not universally required, so WPA2-only
networks keep working; the WPA2 minimum auth threshold is not an exact-mode
restriction and permits WPA3. Saved credentials use the same STA configuration.
Disconnect logs include the SDK reason code without logging passwords.

`python3 tools/highboy/tests/test_wifi_wpa3.py` executes the connection function
with driver fixtures for fresh/saved credentials, PMF/SAE and open networks.
The Samsung S25 hotspot handshake still needs physical confirmation.

### Companion capture preparation

The C5 sniffer provides `wifi_sniffer_start_current_channel()` for the
WebUI packet monitor. It reads the current channel, leaves channel/band and
hopping configuration untouched, and preserves them on stop. This is not
all-channel capture and the browser explicitly labels it as current-channel monitoring. The SPI sniffer adapter accepts an
explicit preserve-channel flag and rejects ordinary retuning while WebUI owns
its AP. The ordinary
sniffer entry point retains its channel selection behavior.

Capture startup uses `wifi_service_promiscuous_start_checked()`: filter, callback
and enable errors propagate instead of reporting an active capture. Existing
promiscuous ownership is rejected without replacing its callback. Failure clears
the new callback; a failed hopping start unwinds its hopper. Host fault-injection
tests cover the checked driver sequence; AP coexistence still requires device
validation. The browser counter monitor is wired through the existing session
adapter; PCAP recording and export remain separate pending work.
