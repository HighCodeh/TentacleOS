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

# Embedded Companion acceptance matrix

This is an execution checklist, not a claim that every feature works. It inventories
the 17 categories in `src/catalog.mjs`, visible actions in `src/app.mjs`, and their
dialog modules. OTA is tracked under Configuration. Games and external `.hb` apps
are excluded by the user's scope. Sources are under
`firmware_c5/components/Applications/companion_web/`.

## Immediate Web reconnect (2026-12-11)

A production-client check reused one Connection instance against the embedded AP.
The first login/state query passed in 568 ms; immediate close/open then timed out.
P4 recorded `HOST_LINK: HELLO rejected: ESP_ERR_TIMEOUT`. Source inspection
identifies the unchanged one-second Web HELLO retry floor. Evidence:
`/tmp/highboy-same-client-reentry.log` and the P4 UART session log.

The client now paces reopening from its preceding close and cancels the wait
with the session abort signal. With the updated production module and unchanged
installed firmware, three consecutive login/state-query/close rounds passed in
499, 1424 and 1433 ms (`/tmp/highboy-same-client-reentry-fixed.log`). Eight
connection regressions pass, including no late HELLO after cancellation. This
fix addresses rapid reuse of one client, not unrelated browser stalls, a new
client racing the shared authentication limit, or SPI admission rejects.

The C5 candidate `cd571b218a780b641ac7b7cc5a48d658a025d94b0b04b5e969c07c31a39dea17`
was installed through guarded application-only OTA; the flash verifier passed and
the P4 observed the C5 SPI link return. The reusable acceptance runner
`--suite reconnect` then passed all three immediate reopen/state-query rounds
in 1442, 1437 and 1560 ms (`/tmp/highboy-deployed-reconnect.log`).
In a fresh native Chrome tab, login populated firmware/radio/storage state;
Terminal `battery` completed, navigation back to Dashboard worked, and explicit
Disconnect followed by login returned Connected. The old tab remained blank
during reload; the fresh-tab success does not establish that old-tab issue as fixed.
These observations do not complete the full feature matrix.

## Screen reentry timeout (2026-12-11)

Current extended check: P4 `72f853396…` / C5 application-image
`affc2f43db7d28feec6cc2b8853cb5a9694382353038c1748952d2d6a4bae60e`,
two 120-second rounds through the embedded AP and production frame assembler.
The strengthened runner requires continued complete frames, not just one early
frame. Both rounds passed: 80 frames in 121184 ms, then 79 in 120592 ms,
240×320 throughout, with STOP/state-query/reentry and final intentional close.
Evidence: `/tmp/highboy-screen-extended.log` and the two UART session logs.
P4 internal free memory was 146011 bytes while streaming and 169599 after
cleanup (minimum 145120); PSRAM was 32246592 then 32393968 bytes. Screen worker
minimum free stacks were 10972 and 8236 bytes. The physical display dimmed and
slept during the test; frames continued, with no observed reboot or session loss.
This does not prove entry into CPU light sleep or C5 heap headroom.

C5 counters nevertheless reached 491 rejected frames by uptime 481888 ms:
473 FETCH-ahead, 18 envelope, zero CRC, plus 15 idle frames. Recovery prevented
session loss in this window, but the admission/timing cause remains unresolved.
Four minutes of acceptance is not a claim of indefinite stability or a fixed
SPI physical layer. No radio signal injection, BLE or USB client was tested.

The following checkpoints are historical and refer to their stated images.

Installed P4 `9ba619fe9…` / C5 `9d8b75e2a…`, actual Chrome over the embedded AP:
first screen stream started at 154914 ms and stopped at 190118 ms. Reentry started
at 205753 ms, then `HOST_WEB_RX` (`0x06a9`) timed out at 220609 ms. C5 reported
84 FETCH-ahead rejects. P4 stopped screen sharing and Companion without a panic;
Chrome showed Disconnected and disabled both stream buttons. Internal heap was
154283 bytes during streaming and 179207 after cleanup; PSRAM recovered from
32273276 to 32428736 bytes. UART evidence remains in
`/tmp/highboy-webui-p4-session.log` and `/tmp/highboy-webui-c5-session.log`.
This failed sustained screen reentry on that pair. P4 `4476b336f…` was then
installed app-only with verified image/fallback digests. With C5 unchanged, the
real embedded-AP screen-soak passed three rounds of 30.769, 30.801 and 31.056
seconds, decoding 19, 20 and 20 complete 240×320 frames. Each stop/reentry
completed and the test intentionally closed its final session. A subsequent read
suite passed, including battery console output. Evidence:
`/tmp/highboy-spi-deadline-flash.log`,
`/tmp/highboy-spi-deadline-screen-soak.log`,
`/tmp/highboy-spi-deadline-read.log`. This is protocol/hardware acceptance, not
a rendered Chrome test. FETCH-ahead rejects still occurred; long-duration SPI
stability is not established. P4 heap after the soak was 170815 bytes internal
(minimum 146316) and 32428956 bytes PSRAM (minimum 32263924).
The C5 diagnostic correction `e85ff7beb…` remains uninstalled.

## Whole-LAN ping repeat after P4 retry update (2026-12-11)

TCP+UDP follow-up on C5 `affc2f43d…` failed while admitting UDP port 69:
`WIFI_UDP_SCAN` recorded `stage=UDP socket errno=23`. The WebUI retained the
partial TCP result and remained connected; this was socket-pool exhaustion,
not a browser crash. The shared UDP engine now drains a smaller admitted batch
before retrying the remaining ports under ENFILE/EMFILE/ENOMEM/ENOBUFS pressure.
ASan/UBSan tests cover one to three available UDP sockets, all-port coverage,
reply deadlines, cancellation and no-slot errors. Browser tests pass 1533/1533.

C5 app `f87c52e716ef7da4ccd0c67b83ee1668e685c88fde3515776bafc3a08c950674`
was built canonically and flashed app-only with image/selection/fallback checks
and P4 link confirmation (`/tmp/highboy-udp-batch-flash.log`). HTTP served the
exact built 154583-byte gzip JavaScript, SHA-256
`266265075f7daa2528fbe1c1f62968fbb7934d18d4a67927ebc7b1bce6912bff`.
With P4 unchanged, real Chrome selected Local network, TCP+UDP, common ports
and ping. All 254 probes preceded port scanning; three hosts replied and 251
were skipped. It completed 104 TCP plus 19 UDP checks per responding host in
about 52.2 seconds (P4 uptime 5805474–5857649 ms), saved 23 records and displayed
four confirmed OPEN, 19 OPEN|FILTERED and zero FILTERED. Pagination and Close
worked without a reboot/session loss. Saved scans then read the archive back:
nine records for .1, nine for .48 and five for .160. Both UART logs record
completion and UDP classifications. The starting state also rendered cleanly
without old results. This is one completed real combined scan, not exhaustive
accuracy, prolonged resource-contention or all-Companion-transport validation.

On the same installed pair, Chrome then started gateway-only UDP ports 1–65535
without ping and stopped it during scanning. The dialog reached Cancelled and
retained 37 partial records (one OPEN, 36 OPEN|FILTERED); UART confirmed the
archive write at P4 uptime 5960043 ms. Configure another scan reset the display
before starting a UDP port-53 query. That query completed with one OPEN result
and saved successfully at 5983551 ms. Closing the dialog returned to the
connected panel; the Terminal subsequently acknowledged `battery` as completed.
The gateway archive was replaced by the new query as designed; the whole-LAN
archive is a different interval. This checks cancellation and immediate reentry,
not a completed 65535-port scan. Chrome remained responsive throughout.

Earlier rendered Chrome repeat: P4 descriptor `72f853396…`, C5 application
`affc2f43d…`. The saved WXT-5G uplink obtained 192.168.0.155/24; after its
channel migration the Mac rejoined the embedded AP and authenticated again.
In the actual scanner dialog, Local network and ping were selected. All 254
addresses were probed before TCP; two hosts replied and 252 were skipped.
The 104 common TCP ports completed in about 35.6 seconds including discovery.
Chrome displayed Completed, 254/254 hosts and three saved results:
192.168.0.1:53, 192.168.0.160:22 (OpenSSH_10.5), and
192.168.0.160:5000 (AirTunes/1005.13.5). UART confirmed archive save and finish
at P4 uptime 5141508–5141509 ms. No reboot or WebUI session loss was observed
during this scan. Both UART session logs remain the evidence; the rendered
progress and final results were also inspected. This repeat does not establish
UDP coverage or exhaustive detection accuracy; gateway port 80, found in an
earlier run below, was not returned this time.

On P4 `4476b336f…` / C5 `9d8b75e2a…`, the saved WXT-5G connection obtained
192.168.0.155/24. Its AP channel change interrupted the connection request reply;
UART confirmed association and DHCP, then the Mac rejoined the Highboy AP.
The real shared Web protocol scanner traversed 192.168.0.1–254 with ping enabled,
completed all 254 probes before TCP, and scanned 104 common TCP ports on each of
two responding hosts. It skipped 252 nonresponders and completed with no scan or
storage error. Results: 192.168.0.1 ports 53 and 80 (Boa banner), and
192.168.0.160 ports 22 (OpenSSH) and 5000 (AirTunes). Four records were retained in
`/sdcard/wifi/port_scans/scan_c0a80001_c0a800fe.csv`; a subsequent command succeeded
in the same session. Evidence: `/tmp/highboy-spi-deadline-lan-scan.log` and both
UART session logs. Chrome automation returned stale state during this repeat;
this validates hardware/protocol execution, not its rendered scanner dialog.
UDP and exhaustive detection accuracy were not tested in this run.

## Archive browser and lifecycle follow-up (2026-12-11)

On the same P4 `4476b336f…` / C5 `9d8b75e2a…` pair, native Chrome controls
opened Saved scans, selected 192.168.0.0/24, displayed two hosts with two ports
each, then displayed the .160 SSH and AirTunes banners. Close returned to Wi-Fi
with the connection and uplink retained. Accessibility output confirms these
labels/actions; screenshots intermittently showed the preceding Dashboard, so
pixel-level layout acceptance is not claimed for this run. The browser login
worked after reloading; no console errors were displayed when inspected.

The real embedded-AP `safe-actions` suite then passed 18 checks in two rounds:
scratch file roundtrips/removal, print-only Lua/JS execution, IR receive modes,
three Sub-GHz receive modes, and spectrum start/status/stop. `error-actions`
passed five checks for rejected scanner input/cursor, missing directory, and
Lua/JS syntax failure followed by successful commands. Both sessions remained
connected until test cleanup. No injected RF signal or transmission was involved;
these results prove bounded lifecycle/reentry, not RF decoding accuracy.
Evidence: `/tmp/highboy-spi-deadline-safe-actions.log`,
`/tmp/highboy-spi-deadline-error-actions.log`, and both UART session logs.
FETCH-ahead diagnostics continued without an observed panic in this window.

The packet-monitor suite also passed two four-poll rounds on channel 161, reporting
151 and 136 packets (five beacons each) without recording. IMU lifecycle passed
twice with 1403 and 1421 samples. Microphone spectrum passed twice with sequence
91 and 88, and speaker melody start/progress/stop passed twice. Each suite kept
its connection through cleanup. Speaker audibility and microphone calibration
were not assessed; these are service progress/lifecycle checks. Logs:
`/tmp/highboy-spi-deadline-packet-monitor.log`,
`/tmp/highboy-spi-deadline-motion.log`, `/tmp/highboy-spi-deadline-audio.log`.

Despite the audio suite passing, P4 UART at 735537 ms reported SYSTEM_STREAM
`0x0006` timeout after 101 ms, 27 zero reads and zero retries. This is a transport
failure, not a clean pass for SPI stability. The new candidate enables exact
cached-request recovery for STREAM; host fault-injection tests pass, but the
candidate was written and verified, but boot audit later proved rollback to
`4476b336f…`; its physical regression therefore remains unverified.

The file-lifecycle suite passed a 131072-byte roundtrip, cancelled upload and
download after 3072 bytes, shorter overwrite, empty file, and cleanup without
session loss (`/tmp/highboy-spi-deadline-file-lifecycle.log`).

After the `72f853396…` write/reset, audio (four checks), settings (five checks)
and screen-soak (three rounds: 31.137/30.544/30.766 s, 20 frames each) passed.
However, reading `/sdcard/update/ota-history.jsonl` proved that these ran on
`4476b336f…`, not the candidate: ota_1 remained VALID and ota_0 was ABORTED.
No candidate boot-observed record was present. Do not attribute these results to
STREAM retry. `/tmp/highboy-stream-retry-runtime.log` records the audit and last
crash metadata (Panic/exception, dump present). The retained coredump has an unusable crashed-task stack (synthetic PC
`0x70000000`, ipc0) and does not establish the cause. A second guarded write
with console capture booted the same candidate successfully: ELF `72f853396…`,
ota_0, health confirmed at 10740 ms. Evidence:
`/tmp/highboy-stream-retry-second-flash.log` and
`/tmp/highboy-stream-retry-console-capture.log`. The initial boot failure remains
unexplained; repeat acceptance must use the now-confirmed candidate.
The settings originals were restored and verified in all five cases.

The `settings` suite temporarily changes display brightness (preserving rotation,
timeout and dim), volume (preserving vibration enable), LED brightness, UI sounds
and haptic intensity. It waits for checked save completion, reads back around an
identity query, and restores/verifies each original value in `finally`. It does
not alter charging, radio credentials or wallpaper. The log records original nonsecret setting bytes before each write.
Disconnect is a failure and can prevent restoration; the suite never reconnects into a different session.
Readback proves the save contract and current configuration, not reboot durability.

## Confirmed STREAM-retry candidate (2026-12-11)

P4 `72f85339659c3fa09732cbd920f1813b369348e1a1c6a5b60350f3d81851071c`
was confirmed in ota_0; the microSD audit separately records the same running
hash and VALID state (`/tmp/highboy-72f8-runtime.log`). C5 remains `9d8b75e2a…`.
On this confirmed pair, audio passed four lifecycle checks and settings passed
five save/readback/restore checks. Screen sharing passed three stop/reentry rounds
of 31.107, 30.957 and 30.532 seconds, each with 20 complete 240×320 frames.
The following read suite passed 33 checks, including terminal `battery` and
unknown-command recovery. Logs: `/tmp/highboy-72f8-{audio,settings,screen,read}.log`.
P4 UART diagnostics at uptime 220211 ms reported all three SPI failure groups
with count zero, and no panic/low-memory event was observed during this window.
C5 FETCH-ahead drops still occurred, so this is bounded protocol/hardware
acceptance, not proof of a fixed underlying admission race or long-duration
stability. Pixel layout and physical BLE/USB clients were not exercised here.
The first candidate boot rollback remains unexplained.

Actual Chrome review on this confirmed pair also succeeded: Configuration loaded
the current settings, the shared theme picker opened `/sdcard/themes/default`
and returned without applying a theme, and Files switched to grid view, entered
`/sdcard/wifi`, previewed `scanned_aps.json`, and closed back to the same folder.
The preview wrapped its text within the modal and kept Close visible. At 320 CSS
pixels, Configuration used one column with readable controls; horizontal category
navigation remained scrollable. This is a scoped visual check, not acceptance of
every dialog at that width. Chrome DevTools showed no console messages during
the check. A subsequent Terminal `battery` command at P4 uptime 712087 ms completed;
the rendered output included Faults/Decode and retained the connection. UART
monitoring remained active without an observed restart during these actions.
C5 FETCH-ahead rejection counters continued increasing, so these successful
interactions do not close the transport-stability investigation.

At P4 uptime 814052 ms, `c5 diagnostics` executed in the actual Chrome terminal
reported count zero in all three retained failure groups. The IR page then
started RAW reception, navigated to Files (stopping its operation), reentered IR,
started decoded reception, stopped it, and returned to Terminal while connected.
A second navigation clicked before the first cleanup finished was rejected with
the visible wait message; navigation worked after cleanup. The capture panel
kept newest-first start/stop history, not a current-state-only label. No optical
signal was supplied, so this checks start/cleanup/reentry and interface response,
not capture decoding or transmission. These observations do not make cumulative
FETCH-ahead counters a successful-link metric: those counters and command failure
records measure different events.

The native 1 MiB microSD test completed, cancelled at 21% with the expected
cancelled status, then completed again, retaining the connection. Reported
read/write rates were 6.23/4.33 and 6.33/5.97 MB/s; these short runs are lifecycle
checks, not a sustained storage benchmark (`/tmp/highboy-72f8-storage.log`).

## Terminal deduplication follow-up (2026-12-11)

P4 ELF `9ba619fe9…` was installed application-only with new-image and preserved
fallback digest verification (`/tmp/highboy-console-dedup-flash.log`). C5 remains
`9d8b75e2a…`. After reopening Web Companion and authenticating in Chrome,
`battery` completed and a native screenshot showed the full ending through
Faults/Decode, with no repeated profile lines after it and no session loss.
Chrome accessibility text truncates this long preformatted element; that alone
is not evidence of lost output. UART monitoring remains active; this single
command does not establish sustained stability or physical BLE/USB parity.

## Reproducible hardware runner

The `player` suite creates a uniquely named 20-second silent, mono 16 kHz PCM
WAV on microSD. It verifies active progress, pause with a stationary position,
seek/resume at 10 seconds, stopped state and a subsequent system command twice,
then stops and removes only its scratch file. It refuses to replace existing
playback. Disconnect is a failure; a retained scratch path is reported when
cleanup cannot run. This checks the playback lifecycle, not speaker audibility.
On confirmed P4 `72f853396…` / C5 `9d8b75e2a…`, both rounds passed, each resuming
at 10192 ms with zero device error; connection and cleanup succeeded. Evidence:
`/tmp/highboy-72f8-player.log`. Chrome opened the Player and audio picker before
this test; no matching audio was present in `/sdcard/ringtones`.
After C5 `236293370…` was installed app-only, the same two rounds passed again,
including cleanup and a retained connection (`/tmp/highboy-player-new-c5.log`).
P4 UART recorded starts/stops at 1476687/1478269 and 1478539/1480013 ms.
The served JavaScript matched the built gzip bytes. In actual Chrome, clicking
Refresh then Music library displayed the new busy notice; retry opened the
scanning library, and Cancel returned to Player without disconnecting. C5 still
reported FETCH-ahead drops (20 by uptime 86535 ms), so transport root cause and
long-duration stability remain open despite the successful playback checks.

A subsequent actual Chrome terminal `battery` completed at P4 uptime 1681264 ms
without disconnecting. The first Player-to-Terminal click did not change the
view; a second did, so this observation does not establish reliable first-click
navigation. With Chrome explicitly disconnected to release the single-client
session, `screen-soak` passed three rounds on this pair: 20/19/19 complete
240x320 frames over 31244/30507/30354 ms, including stop/reentry and concurrent
state queries. The runner intentionally closed the session at the end
(`/tmp/highboy-player-c5-screen-soak.log`). C5 reported 120 rejected frames
(115 FETCH-ahead, five envelope, zero CRC) by uptime 404809 ms. These counters
remain a transport investigation item; successful retries are not evidence that
the underlying rejection cause is fixed.

Run from a Mac/computer already connected to the embedded AP. Node.js with native
Fetch, Blob and Web Crypto is required. The runner imports the same repository
client parsers as the WebUI; it does not substitute protocol mocks.

```bash
read -s HIGHBOY_WEB_PASSWORD
export HIGHBOY_WEB_PASSWORD
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite safe-actions
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite error-actions
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite file-lifecycle
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite storage-test
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite motion
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite audio
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite settings
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite player
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite survey-soak
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite packet-monitor
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite sd-capture
unset HIGHBOY_WEB_PASSWORD
```

Default `read` reads status/settings/lists and executes only the known `battery`
and deliberately invalid console commands. It does not change settings or start
radio capture. The terminal battery check feeds real LOG payloads through the
bounded WebUI `TerminalLog` assembler and verifies separate Battery / system,
VBAT and Faults lines, plus non-concatenated BATTERY_PROFILE events. Only line
counts are recorded; battery values and console content are not printed.
Directory checks retain the legacy listing requests and traverse the page-state
form for `/sdcard` and `/assets`, requiring an empty final page with `has_more=0`.
Traversal is bounded to 100 pages; exceeding it fails acceptance explicitly.
Explicit `safe-actions` creates UUID-named scratch files on the SD,
checks transfer integrity, executes print-only Lua/JS, and starts/stops receive
and spectrum operations twice. It does not transmit RF. `motion` allows the IMU
startup/calibration interval before checking samples. `audio` explicitly enables
the microphone spectrum and plays the existing speaker melody twice.

`error-actions` checks rejected malformed scanner requests/cursors and a missing
directory, then creates temporary Lua/JavaScript syntax-error files. Each is
overwritten with a valid print-only script and executed again to check recovery.
It then stops an actively running bounded interpreter loop and verifies another
valid script can run after confirmed cancellation.
The suite checks subsequent device-state access and removes only its own scratch
files. It does not send network probes or change configuration.

`file-lifecycle` creates a UUID-named scratch directory and validates an empty
file, a 128 KiB byte-for-byte roundtrip, download cancellation after a confirmed
chunk, truncating overwrite to 17 bytes, upload cancellation after a confirmed
chunk, partial-file contents, and truncation back to empty. It checks on-device
directory sizes and removes its file/directory in cleanup. It does not reconnect
after a lost session; partial data may remain if cleanup cannot be confirmed.

`storage-test` runs the native 1 MiB benchmark to completion, cancels another
run, then verifies successful reentry. It uses the production status parser,
checks firmware state after each round and requires an actual cancelled result;
a too-late cancellation is not counted as coverage. Operation and cleanup polls
have 60-second deadlines; failed cleanup closes the connection. The firmware
uses exclusive creation for its temporary file, verifies data and removes only
the file created by that invocation. This does not format the card. Five host
fixtures cover normal lifecycle, late cancellation, malformed status, bounded
cleanup and lost sessions. Hardware evidence is recorded below.

`survey-soak` runs three sequential finite Wi-Fi surveys through the real
`RadioSurvey` client, with 100 ms between steps, a 60-second per-pass deadline
and three seconds between passes. It checks authenticated device status after
each pass and reports counts only, never SSIDs, BSSIDs or credentials. Failure
records include elapsed time, current phase/pass and the connection-close reason.
It does not reconnect or retry failed requests. A successful summary reports
`suiteClosedSession: true` and `connected: false` because cleanup is intentional.
Finally it retires browser
polling and closes the Companion session; the existing finite firmware survey
has no independent abort command. This is nearby-network discovery only, with
no host/port probing or attack operation. Host tests cover completion, session
loss and deadline; unattended hardware reproduction remains separate.

`screen-soak` uses the production `ScreenFrames` assembler for three live-view
rounds. Each runs for at least thirty seconds and must produce its first complete
frame within thirty seconds. A subsequent gap of thirty seconds without another
complete frame also fails; one early frame cannot qualify a stalled long run.
The reusable runner accepts `rounds` (1–10) and `roundMs` (30000–600000) for
extended hardware checks; the CLI keeps its three 30-second rounds.
START acknowledgement alone is insufficient. RGB565 strip geometry,
contiguous rows and both supported display dimensions are validated by the actual
client decoder. Device-state snapshots run serially every 500 ms between waits,
with no concurrent acceptance commands. Each round checks STOP, then reads device
state before reentry. The suite closes its authenticated connection at the end,
including on malformed frames, missing frames, failed STOP or session loss; it
never retries after disconnect. Output contains only dimensions, frame count,
round and elapsed time, never pixel content.

```sh
node tools/host_link/webui_acceptance.mjs --host 192.168.4.1 --username YOUR_USER --suite screen-soak
```

Host fixtures exercise complete frame assembly, invalid geometry, missing strips,
stall after the first frame, extended rounds, invalid duration/count bounds,
session loss and failed STOP. Hardware results belong in the physical execution
records below; a passing fixture does not establish device throughput or stability.

`packet-monitor` uses the production `WifiMonitorSession` for two current-channel
rounds with recording disabled. Each round reads four snapshots 250 ms apart,
validates the native statistics schema/channel/counters, checks STOP acknowledgment
and then reads device status. Zero received packets are allowed; a quiet channel
is not a test failure. Output contains counters/channel only, never frame contents.
Session loss stops the suite; failed cleanup closes the transport. Host fixtures
cover quiet success, malformed channel, disconnect and rejected STOP.

`sd-capture` runs two beacon-only captures with the native START/status/STOP
contract and ticket checks. It waits for recording, captures one second, waits
for confirmed close, then downloads the returned safe microSD PCAP path (maximum
4 MiB). Validation checks PCAP magic/version/radiotap type, timestamp bounds and
each record length; a header-only quiet capture is accepted. Generated files are
retained, with path/byte/record counts reported and no frame content printed.
For a longer payload capture, use `--suite sd-capture --capture-ms 5000`.
The default remains 1000 ms per round; explicit integer durations are limited to
1000–10000 ms and rejected before radio/file operations outside those bounds.
Each result includes `captureMs`. A longer window does not guarantee traffic,
and zero records remain valid on a quiet channel. The flag is rejected for other
suites. No existing file is deleted. Failure stops subsequent rounds, and cleanup failure
closes the transport. This suite records nearby beacon traffic on the AP channel.

Each suite logs JSON Lines and exits nonzero on failure. Stop/delete runs in
`finally`; if the session is lost, the runner stops remaining tests immediately
and relies on firmware disconnect cleanup. It neither reconnects nor retries
mutations. Scratch files can remain after connection loss; their UUID names avoid
replacing user data. A cleanup failure closes the session rather than allowing
another operation to start over it. Save stdout alongside firmware ELF hashes.
The runner has passed syntax/help checks; repeating it on the corrected firmware
is separate physical validation. It is not a rendered-browser layout test.

## Evidence rules

- **H**: named host tests exist under `tests/` (suffix `.test.mjs`). They use DOM,
  transport or driver fakes. Their passing does not establish real RF, filesystem
  persistence, rendered layout or device stability. The full run recorded in
  `/tmp/highboy-webui-tests-current.log` passed 1343 Node tests with no failures;
  rerun after integrating later changes.
- **S/R/C/E**: start the actual operation; inspect concrete results/errors;
  cancel/close during start and activity; reenter and repeat. Also disconnect and
  reconnect to exclude late replies from a previous session. For read-only actions,
  test closing during the read. Closing does not undo completed mutations.
- **PENDING**: no complete physical S/R/C/E record is entered here. Parent-agent
  observations of login, screenshot/log delivery and isolated `battery` cover only
  those paths, not other commands or stability during survey.
- Every physical record needs P4/C5 ELF hashes, transport, fixture, parameters,
  outcome, cleanup/reentry and log/screenshot paths. A successful GET or empty
  error-free dialog does not validate its Start, Save, Write or Stop actions.
- Use scratch files and disposable tags. Formatting requires a spare microSD;
  do not erase the user's working card as a routine check. HID uses a consenting
  test computer and a harmless editor. RF uses owned fixtures/isolated networks.
- Unavailable operations must return explicit busy/unsupported reasons. Testing
  that rejection is not proof that the physical operation works. Normal BLE/USB
  Companion acceptance remains separate from embedded WebUI acceptance.

## Cross-cutting gates

| Gate | Required execution | Existing evidence | Remaining |
|---|---|---|---|
| Login/account/logout | Correct/wrong login, cancel derivation, logout, rotate account, reboot without SD | H: web_account, pairing_form, startup, connection | Login observed; full persistence/rotation lifecycle PENDING |
| Command/log transport | Read, invalid command, long output, disconnect in flight, reconnect | H: protocol, connection, terminal_lifecycle; C test_console_exec.py | Isolated battery/log observed; sustained traffic PENDING |
| Navigation ownership | Leave each running tool, confirm firmware stop, reopen | H: navigation_lifecycle, action_lifecycle | Per-operation hardware cleanup PENDING |
| AP coexistence | Repeated dual-band survey plus terminal/status/log traffic | H: radio_survey; C test_companion_wifi_scan.py | Prior session loss observed; patched hardware acceptance PENDING |
| Layout | Desktop, 390px mobile, short viewport/keyboard, long names, errors, light/dark | H: theme_palette, content_security | Combined latest CSS visual acceptance PENDING |
| BLE/USB parity | Same shared commands/results/cancel and ownership on both transports | Shared handlers/contracts | Client availability and physical runs PENDING |

All action rows below are **physical PENDING** until an execution record is added.
Each row groups closely related controls; execute every action named in the row.

## 01 Dashboard

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Radio/device/battery/storage summaries; refresh | Connected/disconnected/missing SD; no stale capacity/version | dashboard_lifecycle, storage_summary, battery | Highboy, SD present/absent |
| Quick actions; recent activity; settings/update/files shortcuts | Every destination and return; cleanup before navigation | catalog, navigation_lifecycle | Highboy |

## 02 Wi-Fi

Chrome checkpoint, 2026-12-11: installed P4 ELF `e20bbc654…`, C5 app
`f87c52e716…`. Local-network common TCP + UDP scan with ping enabled completed
through the embedded AP. Discovery covered 192.168.0.1–254 before port checks:
three hosts replied, 251 were skipped. Final UI showed 254/254 hosts, 123/123
checks on the last host, five confirmed-open and 21 open-or-filtered records.
SSH `SSH-2.0-OpenSSH_10.5` and AirTunes `AirTunes/1005.13.5` were visible on
192.168.0.160 ports 22 and 5000. UART recorded start at 417817 ms and saved/finished
at 465902/465903 ms, with no observed reboot or browser disconnection in this
run. Archive: `/sdcard/wifi/port_scans/scan_c0a80001_c0a800fe.csv` (26 records
reported; independent archive readback was not repeated in this checkpoint).
The absent SD common-port override correctly fell back to the flash list.
The preceding production-client safe-actions suite passed 22 checks on this pair
(`/tmp/highboy-safe-actions-file-stat-p4.log`); those checks exercise lifecycle,
not physical IR/Sub-GHz signal decoding. Sustained SPI stability and full feature
parity remain unverified.

Recovery dialog follow-up on C5 `9d8b75e2a…` (P4 unchanged), 2026-12-11:
Check uplink correctly returned no IPv4 before association. Saved-password
submission displayed its pending/channel-change explanation while keeping Close
available. The channel switch reproduced the HTTP interruption; the dialog
showed the unconfirmed-outcome explanation and Reconnect panel. That action
opened login, authentication succeeded, and station identity read `192.168.0.155`
without resubmitting the Wi-Fi credentials. Dashboard navigation remained usable.
The raw timeout remains in activity history and the transport interruption itself
is not fixed. Six production-dialog binding tests cover busy admission, duplicate
submit, disconnect/reconnect, close while pending, device rejection and read-only
identity checks; all 1512 browser tests pass. Build/flash/boot evidence:
`/tmp/highboy-wifi-recovery-tests.log`, `/tmp/highboy-wifi-recovery-build.log`,
`/tmp/highboy-wifi-recovery-flash.log`, `/tmp/highboy-wifi-recovery-c5-boot.log`.
The flash script's confirmation wait expired with physical BOOT still held; after
the P4 reset released it, C5 explicitly logged bridge confirmation and acceptance.

Physical Chrome run on 2026-12-11, P4 `cd9cf614a…` / C5 `75ab25f80…`:
saved credentials connected WXT-5G and identity returned `192.168.0.155/24`.
The AP channel change interrupted the browser session and the connect dialog
reported `signal timed out`; logging in again recovered the panel. This remains
a connection-feedback/recovery issue, not a failed station association.
Local network + ping + common TCP ports completed through the rendered panel:
254 addresses, three ping responders, 251 skipped, 104 ports per responding host.
Discovery preceded port scanning. The panel and UART agreed on three open ports:
`192.168.0.1:53`, `192.168.0.160:22` (OpenSSH), and `192.168.0.160:5000`
(AirTunes). P4 logged the archive save and completion at 421705/421706 ms;
the panel retained the results and enabled Configure another scan. No restart
or WebUI disconnect occurred during this scan. P4 internal free heap during the
scan was 164795 bytes, minimum 155868 bytes. C5 still reported FETCH-ahead sequence
rejections (counter seven, CRC zero); they are not considered resolved. This run
does not establish exhaustive port accuracy or UDP acceptance. Evidence:
`/tmp/highboy-webui-p4-session.log`, `/tmp/highboy-webui-c5-session.log`.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Continuous survey/start/stop-after-pass/restart; live rows | Many APs/none; invalid records; retain AP connection | radio_survey, survey_navigation, radios | 2.4/5GHz APs |
| AP inspect; connect entered/saved credentials; disconnect uplink | Auth/WPS/channel details; WPA2/WPA3/open; actual IP; wrong password | radios, radio_identity_lifecycle, action_lifecycle | Owned APs |
| Saved networks/pages/refresh/forget | No password disclosure; remove scratch SSID; persistence; close pending | saved_networks | Scratch saved SSID |
| Hotspot name/auth/password/client limit/hidden/channel | Save/readback/next-session behavior; no live transport loss | hotspot, hotspot_dialog | Highboy AP/client |
| USB Ethernet sharing/start/status/stop/retry | IP and client traffic/counters; unplug; cleanup or explicit route busy | ethernet, ethernet_dialog | Supported adapter, router, client |
| Packet monitor modes/clear/export/stop | RAW/beacon/probe/EAPOL/PMKID; actual PCAP, preserve AP channel | wifi_monitor, wifi_pcap | Isolated traffic |
| SD capture modes/start/status/details/stop/open-folder | Closed file valid, folder handoff; absent/full SD; pending cancel | wifi_sd_capture | Scratch SD, traffic |
| Port scan target/subnet/range/CIDR, common/custom/all, TCP/UDP/both, ping | Known endpoints; both phases; banners; partial stop results | port_scanner, port_scanner_dialog | Isolated TCP/UDP services |
| Saved scans/network/IP/ports pages; banners/delete | Partial overwrite only same interval; scratch delete; stale read | port_archive, port_archive_dialog | Scratch archives |

## 03 Bluetooth

Preference admission follow-up: production-handler host tests now cover a busy
save leaving the form usable, retry succeeding, no duplicate save/reload during
persistence, and storage/discovery errors restoring controls. The old handler
latched its saving state before a silent busy rejection. The corrected C5 bundle
builds with 1506 browser tests passing. C5 `75ab25f80…` was subsequently installed
and OTA accepted. Chrome saved the existing TentacleOS / three peers / visible
preferences, displayed checked success, and reloaded the same values with usable
controls. This verifies same-value save/readback, not altered-value persistence
across reboot. Logs:
`/tmp/highboy-bluetooth-save-tests.log`, `/tmp/highboy-bluetooth-save-build.log`.

On that pair, the BLE advertisement monitor received 51 records with zero invalid
frames, stopped while retaining rows, restarted with a fresh count, and closed
while actively receiving. C5 UART confirmed both explicit session stops at
509671/521633 ms and sniffer termination. Radio disable subsequently read back
Disabled/Stopped; the WebUI stayed connected. These passive observations do not
establish lossless RF capture or GATT/HID behavior. UART bridge rejection counters
still increased (FETCH-ahead and length, CRC zero); that separate issue remains.

Latest rendered checkpoint (2026-12-11): P4 `cd9cf614a…` and C5 `a93c7b029…`.
Starting discovery from Radio Disabled initialized BLE; stop-after-pass retained
15 readable results. A second scan started and navigation to Dashboard remained
connected. C5 UART recorded completion at 185735 and 206548 ms, reason 0, and
initial internal heap 57775 bytes / largest 40960. Returning to Bluetooth and
disabling the radio read back Disabled/Stopped, though the first disable click
had no visible effect and a second was required. No GATT connection, tracking
of a discovered device or RF transmission was requested in this checkpoint.
Logs: `/tmp/highboy-webui-c5-session.log` and P4 counterpart (append-only; earlier
boots are also present). The reversed identity/scan address display found here
was corrected and host-tested. The subsequent C5 `6963e8107…` bundle was built
and installed app-only, with bridge confirmation recorded in
`/tmp/highboy-bluetooth-address-c5-boot.log`. Chrome reloaded the served bundle;
enabling Bluetooth displayed `44:BD:8D:BF:CE:4A`, matching the C5 UART. Disable
returned Disabled/Stopped with success feedback and the WebUI still connected.
The 1501-test host suite additionally verifies busy radio controls send no command,
show a reason and accept a later retry; that precise contention timing was not
forced in rendered acceptance. Discovery-address formatting is parser-tested;
there was no known external advertiser used for an independent address comparison.
This record covers discovery/reentry and explicit radio shutdown, not all rows.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Radio enable/disable, advertise/quiet, identity refresh | Actual C5 state; repeated entry; WebUI Wi-Fi retained | radio_identity_lifecycle, bluetooth_config | BLE observer |
| Advertisement name/preferences read/save/reload | Validate/persist and observe after restart | bluetooth_preset, bluetooth_config | BLE observer |
| Discovery start/stop/result actions | Addresses/RSSI/services; stable selected device | radio_survey, bluetooth_result_actions | Known advertisers |
| Advertisement and exposure monitors | Payload/types/counters; matching/nonmatching/no data | ble_monitor, ble_exposure | Controlled advertisements |
| Tracker/suspicious-module indicators; tracker selection | RSSI/results/errors; no fabricated hit; cleanup | ble_detector, ble_tracker, ble_tracker_dialog | Owned matching fixtures |
| GATT connect/discover/read/write/notify/disconnect | Known values and notifications, invalid write; reconnect | gatt, gatt_dialog, ble_connection_retirement | Test BLE GATT peripheral |
| BLE keyboard/mouse | Pair; keys/modifiers/pointer/buttons/scroll; release held state on close/loss | mouse, mouse_dialog | Consenting computer |

## 04 NFC

NFC/RFID admission follow-up (2026-12-11): these pages still used the silent
background gate for 20 manual bindings, unlike Player/Configuration. Their
controls now use the shared interactive gate, including antenna status/cleanup,
identification and session-library actions. Production bindings cover 21 entry
controls under foreground contention and configuration admission after telemetry,
including navigation, content replacement, disconnect and epoch retirement.
The full browser suite passes 1587 tests including the Terminal cases below.
C5 canonical image
`312eacf97e7c6fe470de0a8c99d104627232f588eb39205160f34a2749cddd33`
builds successfully and passes embedded bundle verification. Guarded app-only
deployment completed with image/fallback verification and P4 confirmation of the
C5 link (`/tmp/highboy-rf-terminal-c5-flash.log`). The AP serves the exact built
JavaScript, SHA-256
`2fe8a00a8e4c9ab8d515e387189f3a847434164c97e4e14756bf0004106ee6e7`.
Chrome reached NFC configuration Ready with field Disabled, then closed to the
connected page. However, the subsequent status did not visibly update and
navigation reported an operation still in progress; the session was explicitly
disconnected. This is incomplete rendered acceptance, not a clean lifecycle pass.
The next independent embedded-AP read suite passed 33 checks, including antenna
status, terminal battery and invalid-command recovery
(`/tmp/highboy-rf-terminal-read.log`). Those protocol results alone do not resolve the rendered observation.
A subsequent Chrome retest on the same installed pair reached Ready, closed the
configuration, returned antenna status Idle / No cleanup pending and navigated
to Terminal. `c5 diagnostics` completed and its three groups were visible in a
screenshot. This is one successful close/status/navigation cycle; the earlier
delay remains recorded rather than being attributed conclusively to firmware.
The native browser-control tool also returned `noWindowsAvailable` once while
Chrome remained open; recovering the app handle restored navigation. Accessibility
text and rendered command fields did not always agree during this observation.
No restart was observed in the concurrent UART window. Native service handlers
and the BLE/USB wire contracts are unchanged; this is not additional physical
card-protocol acceptance.

Rendered hardware checkpoint (2026-12-11), P4 `72f853396…` / C5 `f87c52e7…`:
Configure NFC loaded the disabled field and fast polling settings. Run diagnostic
returned chip 0x31, amplitude 88, regulator 3000 mV/automatic and current limit
Clear. Enable field read back Enabled. Closing without explicitly disabling it
returned shared-antenna status Idle / No cleanup pending; reopening configuration
read back Disabled. Both close and reentry retained the authenticated AP session.
P4 UART recorded ST25R3916 initialization at uptime 6224269 ms and successful
configuration operations at 6229067 and 6233873 ms. No regulator adjustment or
persistent polling-setting change was performed.

The dictionary loaded 83 entries; Next displayed 17–32 and Previous restored
1–16 with the first-page Previous button disabled. The saved-card library loaded
one existing MIFARE Classic identity and displayed its UID, saved ATQA/SAK and
100-byte payload after selection. A Chrome screenshot confirmed readable details
and accessible footer controls. Closing returned to the connected NFC page.
No keys or cards were added/deleted, no card contents were written, and neither
card identification nor emulation was exercised in this checkpoint. This is
configuration lifecycle and read-only library acceptance, not full NFC coverage.
After closing, UART `free` reported 169159 bytes internal RAM free (minimum
145120) and 32389596 bytes PSRAM free (minimum 31815796). This is a post-cleanup
snapshot, not an isolated leak measurement. C5 transport rejection counters still
rose to 32 (30 FETCH-ahead, two envelope, zero CRC); the uninterrupted panel in
this checkpoint does not resolve that separate transport issue.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Identify A/B/FeliCa/15693; antenna status/recover/stop | Each technology, no card, error, released field | rf_tags, rf_session_lifecycle, nfc_identified | Owned tags |
| Save identification | Name validation, checked persistence, pending close | nfc_identified | Scratch SD |
| Reader configuration read/edit/apply | Readback, failed apply/retry, field ownership | nfc_config, nfc_config_dialog | Test tag |
| Dictionary list/select/add/remove/search | Pending cancel; invalid dictionary; persisted scratch entry | nfc_dictionary, nfc_dictionary_dialog | Scratch dictionary |
| Classic read/write | Known keys, intended blocks only, verify write, failure/stop | nfc_classic, nfc_protocol | Disposable Classic tag |
| Protocol tools/catalog; saved profile/exchanges | Each exposed operation, unsupported/busy distinct, stop | nfc_protocol, nfc_catalog, nfc_catalog_dialog | Matching owned tags |
| Type4 create/profile/emulate | Validate content; external reader sees it; stop/reentry | nfc_create, nfc_protocol | External reader |
| APDU exchange/history/clear | Known APDU SW/data; close in flight | nfc_apdu, nfc_apdu_dialog | Programmable test card |
| EMV inspect | Bounded redacted fields and errors; stop/reentry | nfc_emv | Nonfinancial EMV test fixture |
| P2P start/send/receive/status/stop | Real peer traffic; absence; pending close | nfc_p2p, nfc_p2p_dialog | Compatible peer |
| Library/pages/details/rename/delete; archive browse/export/load | Mutate scratch only; missing/corrupt saved files | nfc_library, nfc_archive, nfc_rename, nfc_delete | Scratch captures |

## 05 RFID

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| EM4100/EM4102 read; antenna/recover/stop/clear | UID/parity/no tag; released field | rf_tags, rf_session_lifecycle | Owned LF tags |
| Native Close and disconnect | Retain the editor until release, clear it on dismissal, reopen before the previous browser close event | `rfid_native.test.mjs` with deferred events | Loaded file, paused response and disconnected transport |
| Native Read and Load summaries | Read v7 and Load v9 preserve the FDX-B number with either value of the animal flag. Check the independent `?` temperature marker, removal on edit and explicit fallback to v5 | `rfid_native.test.mjs` and `test_rfid_service.py` | Synthetic FDX-B records with and without an additional block |
| Native microSD library, Check or create /sdcard/rfid | Explicit start, Done, occupied directory, cancellation, draft retained, no retry on lost response | `rfid_native.test.mjs` and `test_rfid_service.py` with RAM volumes | Mounted scratch SD with a missing or occupied root |
| Signal analysis, Browse RAW files | Separate folder, direct page lookup, previous and parent navigation, draft preservation, byte progress, structural failure positions, v1 fallback, cancellation, disconnect, reentry and stale rows | `rfid_native.test.mjs` and `test_rfid_service.py` | Scratch folder with synthetic LF RAW v1 files |
| Analyze ASK + PSK | Open either file, verify separate counts and offsets, inspect the failing part, cancel or disconnect without a partial report | `rfid_native.test.mjs`, `test_rfid_file.py` and `test_rfid_service.py` | Mixed-case pair with unequal sizes in the same folder |
| Files to RFID | Record metadata and RAW statistics under `/sdcard/rfid` and `/sdcard/lfrfid`, exact path on inspection, no switch on refusal, stale row retirement and pending release | `file_list_lifecycle.test.mjs` and `rfid_native.test.mjs` | Check return focus with both directories on the card |
| Native Load and Edit errors | Verify v9 reason and line, no field contents, original path for File info, fallback on initial refusal only and one Edit submission | `rfid_native.test.mjs` and `test_rfid_service.py` | Historical file, malformed file and older peer |
| Native File information | Record line and lengths, RAW header offset and unchecked body, expanded report, scroll restoration, inspection after load, edit or analysis errors using the submitted path, draft retained, missing file and read failure | `rfid_native.test.mjs` and `test_rfid_service.py` | Check modification time on an installed card |
| Native Search RFID files | Library and archive results, duplicate basenames, both cursor fields, cancellation, stale rows, reserved paths, limits and opening a library parent | `rfid_native.test.mjs` and `test_rfid_service.py` | Check long CP437 paths and cancellation on a populated card |
| Native Favorites | Pin from file lists, locate the on-card spelling in either browser, reject a replacement folder, order across pages, remove, retain drafts, lost response and stale rows | `rfid_native.test.mjs`, `test_rfid_file.py` and `test_rfid_service.py` | Confirm order after reinserting a scratch card |
| Native Organize files | Nested folder, path validation, both file types, move to root, rename and delete from a reviewed path, conflicts, lost results, cancellation, drafts and stale rows | `rfid_native.test.mjs` and `test_rfid_service.py` | Verify directory entries, file contents and updated favorites on a scratch card |
| Native Find in library | Separate search field, blank uses editor filename, focus without loading, position, Previous after a jump, missing entry, cancellation and editor retention | `rfid_native.test.mjs` and `test_rfid_service.py` with 602-byte maximum reply | Scratch folder with three pages and mixed-case names |
| Native microSD pages | Exclusive cursor, v1 lowercase files, v2 folder mask, reserved folder, length limits, stale cancellation flags | `rfid_native.test.mjs` and P4 adapter tests | Synthetic pages and a scratch folder tree |
| Session library refresh/select/add/save-read/delete | Bounded UID/name; explicit session-only persistence | rfid_library | Known LF tag, scratch UID |

## 06 Infrared

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Decoded/RAW capture/stop/repeat/save/rename | External comparison; file persists; no signal state | infrared, ir_sequence_lifecycle | Remote, receiver, scratch SD |
| Remote picker/key pages/send | Built-in/SD .ir; previous/next; malformed/empty file | infrared, file_picker | Known .ir + receiver |
| Universal category/key load/send/cancel | Cancel loading and sequence; no subsequent transmissions | ir_universal, ir_sequence_lifecycle | Receiver/assets |
| Burst list/load/send/stop | Ordered delays; pending cancel; partial failure | ir_burst, ir_sequence_lifecycle | Scratch burst + receiver |
| AC brand/mode/fan/temperature/power/send | External frame decode; invalid values; no duplicate TX | ir_ac | IR decoder/owned AC |

## 07 Sub-GHz

Chrome analyzer checkpoint (2026-12-11), installed P4 ELF `edd381d3…` and C5
ELF `f4ed8fccf…`: 433.92 MHz / AM270 / 2 MHz span produced a rendered waterfall
and 264 displayed sweeps; Stop returned `Radio operation stopped` without losing
the Web session. Startup nevertheless displayed `Invalid spectrum range`.
The shared spectrum getter exposed its zeroed startup snapshot before a sweep
completed. It now returns false without modifying the caller output until a
complete sweep is available. Native and all Companion consumers share this fix.
Production-source spectrum tests pass for startup, completion, cancellation,
radio errors and reentry. The broader Sub-GHz suite exposed two old RF3-at-915-MHz
assertions in `test_radio.c`; they now match the integrated RF2 prototype policy
already specified in `docs/cc1101/README.md`. No radio driver selection changed.
The complete suite then passed (`/tmp/highboy-spectrum-start-tests.log`).
The canonical P4 build passed at `0x494110` bytes, with 24% slot free.
Deployment and rendered verification of the new startup behavior remain pending.
No known RF source was used to qualify sensitivity or frequency accuracy.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Carrier dial/catalog/modulation/hopping/gate/modem fields/reset/reload | Readback/persistence, busy error, saved-file settings preserved | subghz_config | CC1101 |
| Read/RAW/continuous start/finish/stop/clear | Decode/fallback/multiple samples/no signal; cancel | radio_lifecycle, subghz_capture_lifecycle | Owned remote/generator |
| Captures select/details/save | Keys/bits/timing, samples independent, checked save | subghz_capture_lifecycle, signal_info | Scratch SD |
| Saved .sub browse/details/send/hold/release/stop/delete | Receiver confirms; pointer/window loss stops; scratch deletion | hold_transmission, signal_info, subghz_delete | Receiver + .sub |
| Analyzer/spectrum/waterfall/span/start/stop | Known carrier/error/absence, reentry; actual streamed bins | spectrum, spectrum_routing | RF generator |
| RF audio | Supported-mode output, busy/unavailable, cleanup | rf_audio | RF signal/speaker |

## 08 LoRa

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Join/leave MeshCore/Meshtastic; announce/broadcast | Both protocols; queue acceptance distinct from peer receipt; cleanup | lora, radio_lifecycle | Compatible owned nodes |
| Nodes/contact pages/refresh; peer key/direct message/traceroute | Real peer identity/RSSI; delivered message; trace completion/cancel | lora_message, lora_traceroute | Two or more mesh nodes |
| MeshCore frequency/bandwidth/SF/CR/power | Save/readback and rejoin; range validation | lora | Peer, legal RF settings |
| Meshtastic region/preset/role | Save/readback, role policy; rejoin applies RF change | meshtastic_config | Peer |
| Both protocols' channel read/rename/create/disable | Scratch channel; key/role preserved; failed save explicit | meshtastic_config, lora | Spare channel slots |
| Fixed position read/enable/coordinates/save; alerts preference | Read-before-write, invalid values, persistence, actual advertisement | lora_position, lora_alerts | Peer/test coordinates |
| Radio telemetry | Active/inactive counters and RSSI; stale response ignored | lora_telemetry_lifecycle | Active mesh |
| Receive-only Radio Lab configure/start/status/stop | Packet/RSSI, reserve conflicts, pending cleanup | lora_lab, lora_lab_dialog | LoRa test transmitter |

## 09 BadUSB

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| DuckyScript pick/review/layout/output/run/stop/refresh | Harmless editor script; progress, malformed script, immediate stop | badusb, script_status | Consenting USB/BLE HID computer |
| Mouse output/move/buttons/scroll/release | Real movement; release on close/disconnect | mouse, mouse_dialog | Consenting computer |

## 10 GPIO

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Pin map/reserve/input/read/LOW/HIGH/PWM/release | Shared pins rejected; measured outputs; release state | gpio, gpio_dialog | Safe documented-header loopback/analyzer |
| SPI clock/mode/CS/reserve/transfer/control/release | Correct RX bytes; close during open/TX; no blind retry | header_spi, header_spi_dialog | 3.3V loopback/peripheral |

## 11 Configuration

Rendered follow-up (2026-12-11), C5 `cd571b218…`: Chrome changed brightness
100% → 80%, received “Interface applied and saved”, navigated to Dashboard and
back, and read 80% from the device. It then restored 100% with a save acknowledgement.
Home wallpaper opened/read the existing Octobit configuration and closed without
changing it. This checks rendered save/readback and dialog cancellation, not
persistence across reboot, media decoding, animated wallpaper or sleep behavior.


Current-pair IMU lifecycle check (2026-12-11), P4 `d656f88e5…` / C5
`312eacf97…`: two authenticated production-client start/poll/stop rounds produced
1455 and 1425 samples, checked cleanup and retained the connection
(`/tmp/highboy-motion-current-recheck.log`, 2/2 passes). During the first round,
UART reported 157619 internal bytes free, minimum 157284, and 32424208 PSRAM bytes
free. This is bounded service/reentry evidence, not rendered calibration,
controlled rotation accuracy or a long-running memory test.

Storage checkpoint (2026-12-11), P4 `72f853396…` / C5 `f87c52e7…`:
actual Chrome completed the 1 MiB read/write verification twice with cleanup
success displayed. Read throughput was 6.45 MB/s; writes were 5.71 and 5.76 MB/s.
The attempted rendered Cancel arrived after completion, so it does not establish
mid-operation cancellation. After intentionally disconnecting Chrome, the
authenticated production-protocol `storage-test` suite completed, cancelled at
28%, then completed again without session loss. Cancellation returned pending=false,
cancelled=true, error=259; completed rounds returned error=0 and 100% with nonzero
read/write rates. Each round also read firmware state successfully.
Evidence: `/tmp/highboy-storage-reentry-current.log` (exit 0) and UART completion
records at P4 uptime 6537917/6539338 ms. A strengthened follow-up runner reads all
root-directory pages before and after each round to independently check absence
of `.hb_bench.tmp`; preexisting leftovers block the test without deleting them.
Eight host tests cover this gate, leftovers on later pages, failed directory reads,
cancellation, malformed replies and bounded cleanup. The hardware repeat passed
completion/cancellation at 25%/completion with `scratchAbsent:true` for every
round (`/tmp/highboy-storage-cleanup-verified.log`, exit 0). This verifies
cancellation, acknowledged cleanup, independent directory absence and reentry,
not abrupt card removal or a full card. No format/eject or user-file mutation occurred.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Brightness/orientation/timeout/dim/theme/SD theme | Save/readback/reboot; dim preserves saved brightness | settings_queue, settings_read_lifecycle, themes | Physical display, SD theme |
| Wallpaper browse/preview/enable/save/remove | Large/corrupt files; decode error; animation stops for sleep | wallpaper, wallpaper_dialog | Valid/corrupt image/GIF fixtures |
| Volume/vibration/intensity/UI sounds; LED brightness/colors | Saved values and physical output, disconnected edits blocked | settings_queue, led_colors | Speaker/haptic/LED |
| Speaker test/audio spectrum/microphone record/save/stop | Actual tones/spectrum/WAV; full/absent SD; pending close | speaker, audio_spectrum, recorder | Acoustic source, scratch SD |
| Motion/IMU read/calibrate/reset/stop | Actual orientation/calibration, hold-still/error, cleanup | motion | Stable surface/IMU |
| Battery saver/charge ceiling/enable/pause | Configured versus measured values; persistence; source limitation | battery, charge_limits | Instrumented suitable supply; preserve safety limits |
| Supply/charger registers/I2C scan | Snapshot age/registers; no hidden writes; pending close | supply, power_registers, i2c_scan | Onboard peripherals |
| SD/flash information; storage read/write test/cancel | Capacity, byte/hash result and temporary-file removal | storage_info, flash_info, storage_test | Scratch SD directory |
| SD eject/remount/format | Stop owners; mount lifecycle; format confirmation/status/cancel | storage_eject, storage_format | Disposable card for format |
| WebUI username/password | Validate/rotate, NVS persistence without SD, reconnect | web_account | UART recovery available |
| USB route choice | Ownership and safe loss of transport; conflicting route rejected | usb_route, usb_route_dialog | Test host/cables/UART |
| Date/time; C5 state; identity/about | Set/readback date, malformed values; accurate firmware state | clock_settings, c5_status, identity | Highboy |
| Restart P4/deep sleep/power off | Explicit confirmation; actual disconnect; BACK wake/reentry | restart | Safe power/UART recovery |
| OTA host/check/current-version/download/install/cancel/refresh | Manifest/hash/staging, errors, selected image after reboot; no false success | checked_update, update_read_lifecycle, update_action_lifecycle | Versioned server, external power, spare device for migration |

## 12 Files

File-status error correction (2026-12-11): the shared P4 handler previously
returned a successful nonexistent-file reply for every `stat()` failure. It now
reserves that reply for ENOENT and returns an explicit error for other failures,
preventing the WebUI upload preflight from treating an I/O error as an absent
destination. Production C tests under ASan/UBSan cover files, directories,
missing paths, EIO/EACCES/ENOMEM/ENOTDIR and subsequent recovery. All 53 browser
file-mutation lifecycle tests pass, including no upload after a failed stat.
The canonical P4 build passed; application image SHA-256 is
`b52a0763431f9784985ff9c49a211681694eccebab5a7f549f2fae4eaba537e0`.
App-only deployment verified the inactive image, OTA selection and retained
fallback (`/tmp/highboy-file-stat-flash.log`, exit 0). The physical file-lifecycle
suite then passed a 131072-byte roundtrip, upload/download cancellation at 3072
bytes, shorter overwrite and cleanup with the session connected
(`/tmp/highboy-file-stat-hardware.log`, exit 0). A subsequent captured UART boot
reported ELF `e20bbc654…`, matching the canonical ELF SHA-256, running `ota_1`
at 0x620000 with no pending verification (`/tmp/highboy-file-stat-boot.log`).
Actual card I/O fault injection remains untested. No wire-layout or C5 change
was required; error injection is host evidence, distinct from normal hardware I/O.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| SD/assets roots/path/up/refresh/pages/grid/list/folder | Boundaries, long UTF8 names, missing roots, stable pagination | files, file_picker, file_list_lifecycle | Scratch tree and built-in assets |
| Download/upload/cancel/mkdir/delete | Hash equality; interrupted upload; overwrite; scratch-only deletion | files, file_mutation_lifecycle | Zero/small/multi-chunk files |
| Text preview/edit/save | Assets read-only, SD writable; checked close/save; invalid/large text | text_preview, text_editor | Scratch text fixtures |
| Image preview/video metadata/cover/audio handoff | Bounded decode/errors; correct Player route; no stale UI replacement | image_preview, video_info, video_cover, player | Valid/corrupt media |

## 13 Player

Rendered audio acceptance (2026-12-11), installed C5 `326ea881…` and P4
`d656f88e…`: two unique, silent, 20-second 8 kHz PCM WAV files (320044 bytes each)
were uploaded under `/sdcard/hb_player_ui_4a7576a5-5c14-43cd-ac72-212a60459f72`.
Chrome Browse music selected `01-silent.wav` without auto-playing. Play returned
Playing / 8000 Hz / 0:20 and increasing progress. Pause held at 0:08 across
separate observations; Resume returned Playing. Next selected `02-silent.wav`,
Previous selected `01-silent.wav`; its natural completion subsequently selected
and started `02-silent.wav` without another click. Stop returned Stopped with
Play enabled and Stop disabled. No Web session loss or P4 restart was observed.
P4 UART records playback start/stop transitions at 2518505, 2551159, 2551307,
2561527, 2561834, 2582135 and 2586055 ms. The fixture directory and both files
were then deleted through the authenticated protocol and directory absence
verified (`/tmp/highboy-player-ui-cleanup.log`); no user files were changed.
The fixtures were silent: this establishes rendered controls, playback lifecycle
and sequencing, not audible output quality or MP3 decoding. SPI FETCH-ahead
warnings increased during fixture upload; they remain unresolved.

The test also exposed retained inactive telemetry: selecting the new 8 kHz WAV
initially displayed 0:10 and 16000 Hz from an older stopped stream. The WebUI now
shows zero elapsed/progress and unavailable duration/rate when playback is inactive,
while preserving error feedback and active/paused telemetry. Two production-binding
regressions cover stopped/error states; all 1555 browser tests pass. The canonical
C5 build and embedded bundle verifier passed for image
`789c77e09f2b2cb3ddd046557ae859b2f44c13ce7c423bde5f85a88fd96d0f55`.
The guarded C5 app-only flash verified the inactive image, selected it as NEW,
and confirmed the C5 link through P4. The AP served JavaScript matching the built
bundle byte-for-byte (SHA-256
`0779a4fe7c5ff0a708df1a85bae688e5b3418f6086f6025d7e5e7a97fb95f219`).
Chrome reload/login and Player navigation showed Stopped, elapsed 0:00, progress
zero and unavailable duration/rate while remaining connected. P4 was not reflashed,
so this also exercised the retained audio-service state. Evidence:
`/tmp/highboy-player-idle-c5-flash.log` and the live Chrome inspection on 2026-12-11.
This presentation fix does not change the shared audio status wire contract.


Rendered follow-up (2026-12-11), C5 `cd571b218…`: Player → Browse music →
`/sdcard/ringtones` showed an empty filtered list and closed successfully.
Opening Music library immediately afterward reported the shared busy notice;
a subsequent click started scanning folders. Cancel closed the indexer and
returned to Player with the connection intact. This reproduces an admission
race, not a permanent ownership leak. Periodic `refresh()` owns the same `busy`
gate as `runInteractive()`; interactive actions now wait for that background
promise, suppress duplicate pending clicks and discard waits after navigation,
screen replacement or session change. Foreground operations still reject overlap.
Ten targeted host regressions pass, including the production Player bindings;
all 1553 browser tests pass. The canonical C5 build and embedded bundle verifier
pass for image `326ea881c47c058385531b0e178ad44f9e77206d17c3f7a4a2b7cd2b5cea2cbb`.
Guarded app-only C5 deployment passed (`/tmp/highboy-interactive-c5-flash.log`),
and the HTTP JavaScript matched the built bundle exactly (SHA-256
`a11cfb83687d6fd9995a6affda6385c62adc565a49338b226e66ebf8a783611e`).
After Chrome reload/login, Browse music → Close → Music library opened with
one click; Cancel returned to Player, and a second single-click entry started
indexing again. No busy notice or disconnect appeared in these repeats. The
host tests deterministically cover an action during an outstanding refresh;
the rendered runs establish successful use, not exhaustive race scheduling.
During indexing, P4 UART reported 169763 bytes internal free, minimum 159984.
The second index completed with “0 tracks”; Close returned to Player while still
connected. This validates the empty-library completion state, not actual audio
playback, end-of-track sequencing or a populated 64-track library.


Deployment follow-up, 2026-12-11: C5 `e6ab18b6…` was installed and its HTTP
JavaScript matches the built bundle. The P4 candidate `d656f88e…` was written
and verified, but subsequently booted previous ELF `e20bbc654…` from ota_1.
Read-only OTA metadata inspection confirmed sequence 29 ABORTED and 28 VALID.
The 2752-byte coredump reports ipc0 with synthetic PC 0x70000000 and no useful
backtrace; it does not establish a cause or implicate video parsing. Evidence:
`/tmp/highboy-assets-video-both-flash.log`,
`/tmp/highboy-assets-video-boot.log`,
`/tmp/highboy-assets-video-otadata.bin`,
`/tmp/highboy-assets-video-coredump.txt`.
The temporary video acceptance run verified SD title, duration, resolution,
audio-track presence and PNG cover, then failed the assets-path expectation
because the older handler still ran. Its unique scratch file was removed and
absence checked (`/tmp/highboy-video-acceptance.log`). This is a failed overall
test, not proof of the new assets support. A guarded P4 retry with immediate
post-reset UART capture is recorded in `/tmp/highboy-assets-video-p4-retry.log`;
the retry completed successfully. `/tmp/highboy-assets-video-first-boot.log`
records ELF `5fdf93dd1…`, ota_0 and explicit local-health confirmation at 10666 ms.
The original rollback cause remains unresolved; the stored coredump cannot by
itself prove which boot produced it. A successful retry is not a stability fix.
The subsequent production-client video check passed on this installed pair:
SD metadata returned the fixture title, 125 seconds, 1920×1080 H.264 and audio;
the bounded PNG cover read returned 69 bytes. Both metadata/cover requests for a
unique absent `/assets/*.mp4` reached the parser and returned ERROR, while a
lookalike `/assets-other/` root returned INVALID_ARG. The session remained alive,
and the unique SD fixture was removed and verified absent. Evidence:
`/tmp/highboy-video-acceptance-retry.log`. This verifies the shared wire adapter
and SD parsing, not a successful read of an existing flash video, rendered cover
acceptance, or the standalone BLE/USB client.
On the same installed pair, the Player hardware-protocol suite passed two rounds
of silent WAV start, pause, held position, seek to 10 seconds, resume and checked
stop/reentry. UART recorded starts at 152066/154024 ms and stops at
153554/155522 ms; the WebUI transport remained connected. Evidence:
`/tmp/highboy-assets-video-player-lifecycle.log`. The runner removed its temporary
WAV after cleanup. This verifies service state/progress, not audible speaker
quality, rendered Player controls or automatic end-of-track sequencing.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Audio picker/library/pages/play/pause/resume/stop/next/previous/sequence | Actual audio/end-of-track, failed track, selected file preserved | player, player_queue, player_sequence, music_library | Supported audio + speaker |
| Volume/video picker/metadata/cover | Save/readback volume, corrupt cover; metadata is not video playback | player_volume, video_info, video_cover | Supported video files |

Actual Chrome follow-up on the same pair selected the unique SD MP4 through
Files → Video details. The dialog displayed the fixture title, 2:05, 1920 × 1080,
H.264 and audio Present. Load cover reached the browser image-load callback and
reported Embedded cover loaded for the 69-byte, 1×1 PNG. Close removed the dialog;
a later reopening read the metadata again. The file was then removed through the
shared file API and FILE_STAT confirmed absence. No user file was changed.
This is metadata/decoder acceptance for one small synthetic file, not video
playback, large-cover memory qualification or an existing flash video.

Navigation attempts also produced the shared busy notice after closing. The
browser observation intermittently retained earlier accessibility/screenshot
states, so the duration and cause of that wait are not established. No console
JavaScript error was observed. Do not treat the wait as a proven permanent gate
leak or as resolved: repeat with request timing and the rendered navigation
transition. The UART watcher remained live without a newly observed panic in
this check; existing FETCH-ahead rejects remain unresolved. Two host regressions
add queued (browser-style) close events after successful/failed metadata and
check that completion and reentry release the dialog; they are not hardware proof.

After intentional browser disconnect and scratch cleanup, all 33 read-only
hardware checks passed on the same pair, including configuration snapshots,
storage lists, battery terminal output, unknown-command error handling and a
subsequent system query. The independent production client remained connected
until its normal close (`/tmp/highboy-video-followup-read.log`). This excludes
a persistent device-side session failure at that checkpoint, but does not prove
the earlier browser navigation wait resolved. Focused video dialog tests pass
13/13; no production firmware changed during this follow-up.

## 14 Dev

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Diagnostics/history/battery/bridge/boot map/last crash refresh | Compare UART/counters; no stale data after navigation | diagnostics, diagnostic_history, developer_lifecycle | Device logs/known boot map |
| PC Monitor start/status/stop | Actual host metrics; no producer explicit; cleanup | pc_monitor | Compatible metrics producer |
| Console/Scripts/OTA shortcuts | Correct destination/return and cleanup | catalog, navigation_lifecycle | Destination fixtures |

## 15 Remote screen

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Start/frame display/stop | Physical screen comparison; portrait/landscape; malformed frame, close midframe | screen, screen_lifecycle | Highboy screen with known content |

## 16 Terminal

Admission follow-up (2026-12-11): on installed C5 `789c77e09…`, the first
Run command click for `c5 diagnostics` left the input and output unchanged;
the second completed at P4 uptime 3233493 ms. The submit handler used the silent
background gate. It now uses interactive admission, retaining the submitted text
while waiting only for periodic telemetry and rejecting foreground contention
with feedback. Six production-binding regressions cover execution once and
cancellation after navigation, panel/session replacement or disconnect; existing
draft preservation and failure cases still pass. See the NFC admission entry for
the installed candidate and bounded rendered acceptance. No console commands are
retried after submission to the device. A further independent authenticated read
suite passed 33/33 checks on that pair (`/tmp/highboy-terminal-recheck.log`),
including 25 battery lines, seven profile lines, invalid-command rejection and a
subsequent device-state query. Chrome reported command completion, but the latest
battery output was not independently verified in its rendered log; do not equate
the protocol check with that remaining visual check.

Rendered checkpoint (2026-12-11), P4 `72f853396…` / C5 `f87c52e7…`:
with the WebUI still authenticated, Clear display removed the earlier output.
Running `c5 linktest 100` through the panel completed 300/300 read-only SPI
requests at 10 MHz, zero failures, worst 4940 microseconds, elapsed 620 ms.
This does not test sustained contention or identify the FETCH-ahead cause.
An unknown command (`hb_unknown_test_command`) then displayed
`Console could not execute command: ESP_ERR_NOT_FOUND` and an explicit failed
status, without disconnecting. Clearing and running `battery` next produced
fresh profile/USB/charge output and Command completed at uptime 6432845 ms.
Thus invalid-command recovery and the subsequent valid command were observed
in Chrome; no command implementation or charging settings were changed.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Run command/output/error/pause/resume/latest/clear | battery, invalid command, long output, failed exit, repeat/reconnect; no mutation retry | terminal_lifecycle; C tools/host_link/test_console_exec.py | UART alongside WebUI |

## 17 Scripts

The Scripts review control now shares the bounded file text viewer and displays
language/byte-size metadata. Twelve additional host regressions cover review,
retired connections/panels, invalid sizes and cancelled selection. The complete
WebUI host suite passed 1599/1599. Canonical C5 build and embedded bundle
verification passed; image SHA-256 is
`fb544a0977ca59b6c50fc125b250cdbdf32fd75f64d3f99f7e68614a2abe9ec0`.
Guarded app-only flash verified the inactive image, OTA selection and fallback;
the C5 SPI link returned (`/tmp/highboy-script-review-c5-flash.log`).

On-device Chrome verification (2026-12-11) used two uniquely named, 705-byte
print-only Lua/JavaScript fixtures, uploaded and read back through the production
file protocol. The picker, language/size label and read-only preview worked for
both. Run displayed `HB_REVIEW_LUA_OK` and `HB_REVIEW_JS_OK`, each Completed;
P4 UART independently recorded exit 0 at uptime 878217 and 903033 ms. Navigation
to Terminal, `battery`, and back to Dashboard succeeded without disconnection.
The browser was disconnected intentionally and only those two fixtures deleted.
Afterwards P4 reported 163307 bytes internal free (minimum 159936), PSRAM
32422900 free (minimum 31882184). No reboot or allocation failure was observed
in this test interval. One C5 FETCH-ahead sequence rejection was logged before
script execution; it remains an unresolved transport diagnostic, not a clean
zero-error qualification. This test does not cover arbitrary scripts or physical
BLE/USB execution. The initial browser tab had stale/unusable content through
the automation interface; a new Chrome tab worked, so this does not establish a
Chrome process hang.


Current hardware error/reentry checkpoint (2026-12-11), P4 `72f853396…` /
C5 `f87c52e7…`: the production-protocol `error-actions` suite passed all five
cases and remained connected (`/tmp/highboy-error-actions-current.log`, exit 0).
Invalid scanner requests/cursors and a nonexistent directory returned explicit
errors, followed by a successful firmware-state query. Each Lua/JavaScript
scratch script produced a syntax failure, then executed corrected print-only
content, then ran an infinite loop that was stopped and followed by another
successful print-only run. The runner removed its uniquely named scratch files.
This is protocol/hardware error and cancellation evidence, not a rendered editor
test or proof for arbitrary third-party scripts.

| Actions | S/R/C/E checks | H evidence | Fixture |
|---|---|---|---|
| Lua/JavaScript picker/preview/run/status/output/stop | Harmless scripts; syntax/runtime/missing-file errors; cancellation; not BadUSB | scripts, script_status | Scratch Lua/JS scripts |
| Permission allow/deny/cancel | Capability request, deny/allow, pending close, no stale authorization | scripts, script_status, action_lifecycle | Harmless capability-requesting script |

## Findings and limits

- On C5 `74f0612…`, RAW capture to microSD started and wrote packets, but Stop
  disconnected WebUI. P4 recorded SESSION_STOP `0xfff2` timing out with 503
  zero replies, closed the 53000-byte PCAP, then lost Web output-credit status.
  C5 logged explicit session stop but never logged promiscuous shutdown.
  Source review found legacy session cleanup holding its mutex while disabling
  the radio, whose RX callback can wait on that same mutex in `try_emit`.
  Legacy cleanup now releases the mutex while retaining stopping ownership,
  matching the checked path's locking discipline. Host regressions pass for
  callback reentry/replacement exclusion and release. An additional pthread
  fixture runs the production close and emission functions through 100 radio
  shutdown/RX races under ASan/UBSan without deadlock. Session ACK and stream
  fairness regressions also pass. The canonical C5 build and embedded-bundle
  verifier passed (image SHA-256
  `77da564c2b3aa418e2c53dd46ff500bfdcc189d9648c44a619ee881e45b34d2c`).
  Installation stopped before writing because the old device could not enter
  the loader. P4 physical-C5-boot acknowledgement was unavailable, and P4
  automatic loader recovery returned invalid packet head 0x55. A physical
  restart was requested; installed-device retest remains pending. There is no
  claim that all SPI rejects are caused by this deadlock. Evidence logs are
  `/tmp/highboy-session-stop-c5-build.log`, `...-c5-flash.log` and
  `/tmp/highboy-session-stop-p4-recover.log`.
  The same failed run exposed delayed Stop feedback: Recording stayed visible
  while cleanup was requested. The dialog now shows waiting for file close
  immediately and does not replace it with a stale in-flight Recording status.
  Two delayed START/status regressions verify this without claiming a saved
  file before the terminal reply. All 1605 browser tests pass. The regenerated
  bundle and final C5 build passed verification, image SHA-256
  `3cd9dcb982200aa624fa93bf24e9bd0012da069f3f71cc1fdc43add64b66b90e`,
  size `0x240500` (25% slot free). This newer candidate includes both fixes.
  Software P4 restart subsequently restored physical C5 boot control. The retry
  wrote and verified the inactive C5 image and selected it as NEW; verification
  also retained the previous image. However, final P4 confirmation of C5 boot
  failed. Both UARTs currently remain silent to console requests, and native
  Chrome is responsive but shows Not connected. A device restart is requested;
  successful activation, rollback status and the capture retest are unverified.
  Evidence: `/tmp/highboy-session-stop-c5-flash-retry.log`. Do not infer a
  successful running update from the verified flash write alone.
  Subsequent console recovery and P4 software restart allowed the bridge
  supervisor to reset C5. UART then reported ELF `f4ed8fccf…`, matching the
  canonical candidate ELF, and `Bridge confirmed by P4; firmware update accepted`.
  `c5 wait 10` returned ALIVE. Against that installed image, the production Web
  client completed two five-second beacon captures, STOP, file download and
  PCAP validation while staying connected: 38029/37631 bytes, 96 records each.
  Evidence: `/tmp/highboy-capture-stop-deployed.log` and both UART session logs.
  This establishes beacon capture reentry on hardware, not yet RAW capture or
  rendered Chrome Stop feedback, nor completion of the remaining feature matrix.
  Subsequent native Chrome RAW capture ran from P4 uptime 179144 to 188716 ms.
  Stop immediately displayed `Stopping capture… waiting for file close`, then
  `Capture saved`. Browse saved captures opened the PCAP directory and showed
  `2026-11-25_raw_05.pcap` at 53.6 KiB while the panel remained connected.
  UART confirms 54899 bytes closed, SESSION_STOP completed, and C5 promiscuous
  mode disabled. C5 reported 717 captured packets and 539 session drops due to
  backpressure: shutdown passed, but this is not lossless capture validation.
  Earlier SPI admission rejects remain unresolved; no claim of full stability.

- On the Saved networks fixed C5 image below, native Chrome control recovered
  after a tooling connection failure; the browser itself remained responsive.
  The running local-network TCP scan had ping unchecked. Stop completed and
  retained partial results. A new Local network/Common ports/TCP scan explicitly
  enabled ping in the actual dialog. Chrome showed Ping discovery before TCP,
  then Completed: 254/254 addresses, 252 skipped, 104 checks per responding
  host, and three open ports (192.168.0.1:53, 192.168.0.160:22 and :5000).
  SSH and AirTunes banners were legible. P4 UART recorded start at 2025735 ms
  and saved completion at 2061935 ms; C5 independently logged all three hits.
  No reboot or Web disconnect was observed during this roughly 36-second run.
  C5 still reported FETCH-ahead rejects; this does not qualify the underlying
  SPI timing. A following actual Chrome TCP+UDP/Common ports run kept ping
  checked and completed 254 addresses, three responders and 251 skipped,
  with 123 checks per responding host. It saved 27 records: four OPEN and
  23 OPEN | FILTERED, including a confirmed UDP DNS response. P4 recorded
  start/completion at 2121681/2171573 ms (about 50 seconds). Previous-page
  navigation worked after completion. Saved scans opened the same /24 archive,
  showed host counts 9/13/5, and retained SSH/AirTunes banners and uncertain UDP
  states for .160. Closing both dialogs returned to Wi-Fi while connected.
  During the run P4 reported 163771 internal bytes free (minimum 159936) and
  32389840 PSRAM bytes free (minimum 31882184). This is a scoped successful
  run, not proof of C5 heap headroom, lossless scans or resolved SPI timing.

- Hardware navigation exposed a blank Saved networks dialog: its initial `run`
  was nested inside `runInteractive`, so the active command gate skipped the
  read. The opening action now awaits the read directly; later actions acquire
  their own gate. Four new regressions execute the actual admission function
  for success, read error, close and reconnect. The older confirmation tests
  mocked the gate permissively and could not detect this failure. All 1603 host
  tests passed, canonical C5 build/bundle verification passed, and guarded
  app-only installation verified image/selection/fallback and restored SPI.
  C5 image: `74f0612b927e11dddfdd30955c8920737fde079e4abeda5c76ff69db52f3d4ac`.
  In Chrome against the device, the dialog first displayed Reading saved networks,
  then populated both existing SSIDs with Showing 1–2, without requiring Refresh.
  The C5 UART independently recorded the saved-network file read. Refresh and
  Close remained usable; no credentials were deleted. Scan/connection testing
  continues separately.


- Wi-Fi SD-capture completion used `page='files'`, whereas the category identifier
  is `folder`. The parent corrected it in `app.mjs`. The `wifi_capture_handoff` host regression test
  executes the callback and verifies Files rendering/loading, cancellation,
  disconnect and survey cleanup gating (four passing cases).
- Scan pacing and active-radio-session guards were changed in this work. Their
  host tests establish the code paths, not actual uninterrupted AP airtime.
- Console responses now check dispatch/exit/capture rather than claim success.
  The previously installed UART/Host Link paths used the SDK parser without
  shared execution admission. Source inspection of pinned IDF v6.1 `components/console/commands.c` confirms that
  `esp_console_run` copies arguments into shared `s_tmp_line_buf` and retains
  pointers into it while invoking the handler. Both the SDK REPL and Host Link
  call it, so concurrent execution can overwrite a running command's arguments.
  The new P4 linker guard rejects overlapping execution before the SDK parser.
  Its ASan/UBSan pthread regression checks 1000 competing admissions, argument
  integrity, recursive rejection and error/reentry cleanup. Host Link maps busy
  admission to BUSY across Web/BLE/USB. Canonical P4 build passed at `0x494100`
  bytes (24% app-slot free), image SHA-256
  `1b851808f409756a6c73eb345fa643a0f97a36363d4a1f5d03654d64e08af4bf`.
  `tools/console/verify_dispatch.py` confirmed guarded UART/Host Link calls,
  no direct SDK parser callers outside the guard, and internal guard placement.
  Excluding only SDK `commands.c` from LTO was necessary: the verifier rejected
  the earlier image whose calls bypassed interposition.
  Guarded app-only flash passed inactive-image, selection and fallback checks
  (`/tmp/highboy-console-guard-p4-flash.log`). The SD audit records `boot_confirmed`
  at uptime 8669 ms, running/selected address `0x620000`, VALID state (2), and ELF
  SHA-256 `edd381d3f03469c65a940209f2e398065e2fa836115feb386aad370619370599`,
  matching the build. A UART `c5 linktest 100` overlapped a Web `battery`:
  Web returned BUSY with an explicit not-executed log and no battery profile;
  UART completed all 300 queries, then Web `battery` produced 25 lines and a
  subsequent device-state query succeeded
  (`/tmp/highboy-console-overlap-result.log`). This establishes one UART/Web
  overlap and recovery; BLE/USB physical overlap and concurrent console teardown
  remain untested. C5 was unchanged by this correction.
- Native functions unavailable because they replace/stop the active AP must be
  explicitly unsupported/busy. Menu/protocol presence is not complete parity.
  Disruptive native Wi-Fi test tools and external USB SDR apps are not tested
  actions in this navigation inventory. Games and external apps remain excluded.
- Module presence proves neither firmware-handler execution nor physical result,
  persistence or cleanup. Every physical PENDING remains open until recorded.

## Physical execution records

Installed pair for the records below (before the next correction flash):

- P4 ELF SHA-256: `1912a3e34cf19047686201a49a699172a3194c03ba6274cc3eeda2e201eca32c`
- C5 ELF SHA-256: `456883962178d57b0f267181ef4f26143d18fd03a892d54619d4b0ad8fc10cbf`

These results must not be attributed to a later rebuilt or flashed pair without
retesting. Copy a row for each attempt, including errors and supported
busy/unsupported paths:

| Action | P4/C5 ELF + transport | Fixture/parameters | Start/result evidence | Cancel/close/disconnect | Reentry/persistence | Outcome/remaining |
|---|---|---|---|---|---|---|
| Motion session, two extended attempts | Installed pair above; WebUI hardware | Start, allow sensor startup/calibration, poll, Stop | `/tmp/highboy-webui-motion-results.log`: both rounds produce samples, calibrated=true, error/errors/gaps=0 | Both stopped=true, error=0 | Two rounds complete; link remains connected | PASS for start/data/stop/reentry; forced-disconnect behavior still pending |
| Microphone spectrum and speaker, two attempts | Installed pair above; WebUI hardware; log path still to record | Parent operator reported both operations passed twice | Concrete values/audio and log path still to attach | Full mid-start/disconnect matrix still pending | Two repetitions reported | PARTIAL: physical operation reported, complete S/R/C/E evidence pending |
| File roundtrip; Lua; JavaScript | Installed pair above; WebUI hardware | Safe action batch rounds 0 and 1 | `/tmp/highboy-webui-safe-actions-results.log`: all six attempts ok=true | Per-operation cancellation not recorded | Both rounds pass, link remains connected | PASS for operation/reentry; forced-disconnect matrix PENDING |
| IR receive modes 1/2; Sub-GHz receive modes 0/1/2; spectrum | Installed pair above; WebUI hardware | Safe action batch rounds 0 and 1 | Same safe action log: all twelve attempts ok=true; this is session operation, not proof of decoding an external RF/IR fixture | Full cancellation timing matrix not recorded | Both rounds pass, link remains connected | PASS for exercised lifecycle/reentry; external-signal accuracy PENDING |
| BLE passive monitor | Installed pair above; WebUI hardware | Action batch round 0 | `/tmp/highboy-webui-actions-results.log`: fetch failed; link disconnected | Connection lost | Second attempt is a dependent failure, not another independent BLE result | FAIL: root investigating; remaining round-1 actions NOT TESTED |
| NFC configuration start | Installed pair above; WebUI hardware | First start | Operator reports fetch failure/session loss; dedicated evidence path pending | Connection lost | Not independently repeated | FAIL pending correction/retest; dependent GPIO and recorder live attempts NOT TESTED |
| Remaining actions | To record | To record | To record | To record | To record | PENDING |

The action-batch summary reports 11 failures, but ten are downstream attempts
after BLE lost the session. Do not count those as independently reproduced
failures in Files, Scripts, IR, Sub-GHz or spectrum. A later safe action batch
independently passed 18/18 attempts across two rounds, with the connection still
active. The NFC-start failure separately blocked subsequent GPIO and recorder
live tests; it does not establish defects in those operations. The `/tmp` logs are local
transient evidence; preserve them with the final validation artifacts before
cleaning the machine.

## IR physical failure, 2026-12-10

With P4 ELF `6180dcece702615f6b985ea6bf8695736c9902fd558c321fd5b37ca9b590bda1`
and C5 ELF `b20d42d95bfaefaa359e913c03d2e4243af3f998b237435f83982e5e4f02201d`,
Web Companion decoded IR reception received external pulses but reported no
matching protocol. Continuous UART capture in
`/tmp/highboy-webui-p4-session.log` records `ir_rx` stack headroom falling from
140 bytes to 44 bytes, followed by the monitor's controlled restart at uptime
174207 ms. This is an observed task-stack failure, not evidence of exhausted
heap. No decoded IR success is claimed. Fix and physical retest are pending;
keep both UARTs recording during the next optical test.

After the stack correction, P4 ELF
`bc7b147bc5eea458c1f533decdf0c024a7ab911de5145e4439a892ac7f39be7d`
received a valid RAW frame with three pulses (568 us mark, 7348 us space,
569 us mark). Subsequent decoded RX reported 39–99-symbol unmatched frames.
The UART `stack` snapshot at approximately 370 seconds showed 3684 bytes
minimum free in `ir_rx`, with no restart in this attempt. This validates the
exercised stack path, not protocol decoding. An earlier RAW delivery was rejected
by the client for starting with a space; the shared-service leading-idle
normalization remains pending physical validation. Raw evidence is in
`/tmp/highboy-ir-physical-raw.bin` and
`/tmp/highboy-webui-ir-frame-evidence.log`.

## Later physical retest, 2026-12-10 — previous installed pair

The following observations apply only to this pair, before the next flash:

- P4 ELF SHA-256: `bc7b147bc5eea458c1f533decdf0c024a7ab911de5145e4439a892ac7f39be7d`
- C5 ELF SHA-256: `8ce6d2da8d3f890bb8ffe9dd730835ed4228627b6a7d9c3444c6b64e4c88a129`

The two JSON-line retest logs were inspected directly. Browser observations below
were reported by the root operator using actual Chrome against the embedded AP.
They are scoped results, not acceptance of all actions in their categories.

| Action | Evidence/result | Cleanup/reentry | Limits |
|---|---|---|---|
| NFC configuration, GPIO ownership, microphone recorder, live screen | `/tmp/highboy-webui-peripheral-retest.log`: eight attempts, all ok=true; failures=0, connected=true | Each of four operations repeated twice | Validates the exercised checks; not arbitrary GPIO peripherals, NFC tags or all recorder features |
| BLE passive monitor | `/tmp/highboy-webui-ble-final-retest.log`: two attempts ok=true; failures=0, connected=true | Two rounds pass | Supersedes the earlier failing start for this pair and exercised path; long-duration soak still pending |
| Terminal `battery` in Chrome | Complete command output, no connection drop | Command completed | Chunk-boundary display defect inserted prefixes midword; browser stream-assembly fix pending installation/retest |
| Remote screen in Chrome | Actual 240×320 live frame rendered | Navigation to Wi-Fi stopped streaming; P4 UART minimum stack headroom reported as 11072 bytes | Other display orientations and interrupted-frame rendering not established by this observation |
| Files and Sub-GHz picker | SD root/list, Sub-GHz picker and RAW-file metadata opened | Closed without transmission; session remained usable | No Sub-GHz TX or saved-capture correctness claim |
| Sub-GHz analyzer | 1012 sweeps observed | Stop succeeded | No calibrated frequency/RSSI accuracy or external-signal matching claim |
| LoRa Radio Lab receive | 314 RSSI samples; minimum −127, average −116, maximum −113 dBm; chip 0x22; error=0 | Stop and Close succeeded; connection remained active | Receive/measurement lifecycle only; no peer, transmit or mesh-delivery validation |
| Unattended Wi-Fi survey | One session disconnected; cause not established | Stale connected UI observed after loss | Disconnect UI correction pending installation; underlying survey stability remains unresolved |

A new pair was being flashed after these observations. Neither successful host
tests nor the results above validate that newer pair. Repeat the affected paths
on its recorded hashes, especially terminal assembly, disconnected-state UI and
leading-idle IR normalization. The earlier NFC/BLE failures remain historical
records; later passing starts do not erase the need for extended stability tests.

## Subsequent physical retest, 2026-12-10 — before LOG producer LF fix

Installed pair for this evidence:

- P4 ELF SHA-256: `bd24fcac16830a2b5ec9e45e916a7feb739020c121170f357056f84ce502ff64`
- C5 ELF SHA-256: `f204f1217174dd0fe3111e573d2e9347e484f42dc48d669c8ce27fc7f243968b`

The root operator confirmed P4 booted `ota_1` without pending verification and C5
was accepted through the bridge. `/tmp/highboy-webui-new-c5-boot.log` captures the
C5 boot, including the initial pending-verification stage and the explicit
“Bridge confirmed by P4; firmware update accepted” at uptime 4986 ms.

| Action | Evidence/result | Scope and remaining limits |
|---|---|---|
| Read-only/status and known console suite | `/tmp/highboy-webui-latest-read.log`: 31 passed, zero failures, connected=true; suiteClosedSession=false | Includes battery and invalid-command rejection, not every mutating action |
| Wi-Fi survey over embedded AP | `/tmp/highboy-webui-survey-soak-hardware.log`: three completed passes, 17/14/17 APs, elapsed 18876/39892/62306 ms; each disconnectReason=null | No disconnect during these approximately 62 seconds. Final connected=false is the runner's intentional closure (suiteClosedSession=true), not a survey failure. Longer stability remains unproven |
| LoRa Radio Lab in actual Chrome | 1218 samples before Stop, then Close; remained connected | Stale “Wait...” feedback no longer appeared in this attempt. No peer-delivery or RF accuracy claim |
| Wi-Fi connection layout in actual Chrome | Definition lists visually compact; no vertically stretched rows | Validated observed viewport, not every viewport/theme combination |
| Wi-Fi scan disconnect display in actual Chrome | “Disconnected. Reconnect to start a new scan.” displayed and results cleared | Correct visible loss-of-session state observed; does not establish why a connection is lost |
| Terminal battery in actual Chrome | Command completed; primary lines readable | Trailing background ESP_LOG events concatenated because upstream stripped their terminators. New producer-side LF fix is **not installed in this pair** and remains pending build/physical validation |

The later P4 LOG producer patch must be tracked under its own ELF hash and retest.
Do not mark that fix installed or physically validated using the evidence above.

## Historical safe-action retest and failed first LF-patch deployment

`/tmp/highboy-webui-latest-safe.log` reports 18 passed, zero failures and
connected=true (suiteClosedSession=false). These two rounds of file roundtrip,
Lua/JavaScript, IR receive, Sub-GHz receive and spectrum ran on the installed
`bd24fcac…` P4 / `f204f121…` C5 pair identified above, before the producer LF fix.
They validate only those exercised actions and do not establish optical/RF
protocol accuracy.

The LF-patch P4 build succeeded with ELF SHA-256
`52035ed7aa48666d544b9d1aa1d2654f16742a5fbb8267180e64378fd58d50be`,
but **was not installed**. The attempted 460800-baud read failed during the initial
partition read, before any application write. Normal 230400-baud reconnection
and a separate 460800-baud esptool recovery both received no serial data. The
attempt did not replace the installed `bd24fcac…` application; the device's current
runtime/bootloader state still needs recovery and confirmation.

Evidence retained on the computer:

- `/tmp/highboy-webui-log-boundary-p4-flash.log`: initial read failure and failed final reset.
- `/tmp/highboy-webui-log-boundary-p4-flash-retry.log`: connection retry returned no serial data.
- `/tmp/highboy-p4-loader-recovery.log`: esptool recovery returned no serial data.

The operator requested a physical BACK+OK reset. This failed attempt did not
establish an SD OTA audit acknowledgement or successful boot of the new image.
Recovery and the subsequent successful deployment are recorded below; retain
the failed-attempt logs rather than treating them as a completed update.

## Current physical retest — recovered UART and LOG producer fix

Installed pair:

- P4 ELF SHA-256: `52035ed7aa48666d544b9d1aa1d2654f16742a5fbb8267180e64378fd58d50be`
- C5 ELF SHA-256: `f204f1217174dd0fe3111e573d2e9347e484f42dc48d669c8ce27fc7f243968b`

The P4 application-only update completed using the normal 230400-baud read
setting. `/tmp/highboy-webui-log-boundary-p4-flash-final.log` records verified
application selection and reset. `/tmp/highboy-webui-52035-boot-confirm.log` records
the new hash, boot from `ota_0`, and explicit firmware health confirmation at
uptime 10730 ms. Both UARTs remained under continuous capture during retesting.

| Action | Evidence/result | Limits |
|---|---|---|
| Read/status/console suite | `/tmp/highboy-webui-terminal-fixed-read.log`: 31 passed, zero failures, connected=true; battery assembled into 32 separate P4 lines | Exercised reads and console commands only |
| File integrity, Lua/JS, IR/Sub-GHz receive, spectrum | `/tmp/highboy-webui-52035-safe.log`: 18 passed, zero failures, connected=true across two rounds | No external-signal decoding or RF transmission claim |
| Motion start/sample/stop | `/tmp/highboy-webui-52035-motion.log`: two passes with 1438 and 1458 samples, zero failures, connected=true | No forced-disconnect calibration test |
| Microphone spectrum and speaker playback | `/tmp/highboy-webui-52035-audio.log`: four passes, zero failures, connected=true | Firmware progress/completion verified; acoustic fidelity not measured |
| Terminal in actual Chrome | Fresh `battery` output readable, including separate trailing background log events; command completed and session stayed connected | Duplicate tee/console events remain; old browser-retained output needs Clear display |
| IR RAW and navigation in actual Chrome | RAW listening started; navigation during capture was explicitly busy; Stop capture released the operation and Remote screen then opened | No new optical fixture sample required or decoded in this attempt |
| Remote screen in actual Chrome | Live 240×320 frame displayed the connected Companion screen and readable Stop footer; Stop then Disconnect produced the correct disconnected state | Landscape and mid-frame loss remain separate checks |
| NFC configuration, GPIO ownership, recorder, live screen | `/tmp/highboy-webui-52035-peripherals.log`: eight passes across two rounds, zero failures, connected=true | Session lifecycle only; no arbitrary GPIO device or NFC write claim |
| BLE passive monitor | `/tmp/highboy-webui-52035-ble.log`: two passes, zero failures, connected=true | Start/read/checked stop only; no advertising or GATT validation |
| Wi-Fi survey after BLE monitor | `/tmp/highboy-webui-52035-survey.log`: HTTP request timeout at 6551 ms in pass 1; C5 later finished scanning, without a recorded restart | FAIL: intermittent transport stability remains unresolved |
| Instrumented independent survey repetition | `/tmp/highboy-webui-survey-latency.log`: three passes completed in 60487 ms; successful HTTP requests during scan sometimes took over one second | Does not erase the previous failure; final AbortError follows intentional session cleanup |
| Packet monitor in actual Chrome | Two starts rejected with status 2; P4 UART reports `WiFi radio busy; cannot start op 0x0125` | FAIL: Web Companion holds the exclusive Wi-Fi lease before the session can reach C5. Stop/Close restored navigation without disconnecting |

The complete local browser-module suite passed 1358 tests with zero failures in
`/tmp/highboy-webui-final-host-suite.log`. These are host tests, not physical
acceptance of all controls. HTTP timing instrumentation records only endpoint
paths, durations/status and exception names, never headers, credentials or payloads.

The subsequent scoped AP-monitor lease correction and C5 timing instrumentation
have passed their host tests and both canonical builds. P4 build
`dd826d4cbd587a9a1af785ae171afa68277d3b8a69567c3559be459717a54d2d`
and C5 build
`2ab6f2b022cffe8cb11104ac09d5a27b9e7e36b9b3b5111cf2f7f747cf5098fb`
require their own deployment/physical records; do not transfer the preceding
pair's results to these images. Timing instrumentation changes neither scan
pacing nor HTTP deadlines.

### Scoped monitor correction deployment and retest

The `dd826d4c…` P4 / `2ab6f2b0…` C5 pair above was subsequently installed.
`/tmp/highboy-webui-timing-c5-flash.log` records the C5 write/verification and
failed automatic boot confirmation while physical download mode was retained.
After the P4-controlled reset, `/tmp/highboy-webui-2ab6-c5-boot.log` records
the new C5 hash and explicit bridge acceptance at 4992 ms. Only then did P4
application update proceed. `/tmp/highboy-webui-monitor-p4-flash.log` completed
successfully and `/tmp/highboy-webui-dd826-boot-confirm.log` records `ota_1`
and explicit P4 health confirmation at 10852 ms.

`/tmp/highboy-webui-dd826-monitor.log` passed the two-round `packet-monitor`
hardware suite: four polls per round, channel 1, final counters 148/109 packets,
checked stop and device-state reads after each round, connection retained.
Both UARTs record C5 sniffer shutdown and P4 session stop for both sessions.
This validates the exercised receive-only shared-AP path; PCAP export and
microSD capture remain separate tests. The later microSD lease correction was
not part of this installed P4 image.

On that same installed pair, `/tmp/highboy-webui-timing-survey.log` reproduced
an HTTP RX request timeout at 5000 ms, 12932 ms into the first survey pass.
C5 subsequently reported 42 scan calls, 13938374 us total and a slowest SDK
call of 402024 us on channel 13. No HTTP-send warning above the instrumented
250 ms threshold appeared in that attempt. This narrows the observation but
does not establish whether the remaining delay is airtime, scheduling or client
network latency. The separate 500 ms inter-call yield experiment requires a
new C5 build and physical retest; it is not an accepted timeout fix.

The microSD-capture lease correction separately built as P4
`15050078d5b99856251bb0b2f7b867332eded367ab9ddb05989349de521bd46f`;
that image was subsequently installed with C5
`b8ac7346a22348cb74a610be456fba6cd09b5a20cdc6b58a2b6a8c5b0c1900b8`.
The C5 retains the SDK 120 ms home dwell and uses a 500 ms task delay between
single-channel calls. This delay is not a guarantee of RF airtime.
`/tmp/highboy-webui-pacing-c5-flash.log` records verified installation followed
by failed automatic confirmation in retained download mode;
`/tmp/highboy-webui-b8ac-c5-boot.log` records the subsequent new hash and bridge
acceptance at 4992 ms. P4 flash then completed successfully in
`/tmp/highboy-webui-capture-p4-flash.log`; the new hash, `ota_0` boot and health
confirmation at 10845 ms are in `/tmp/highboy-webui-150500-boot-confirm.log`.

On this pair, `/tmp/highboy-webui-150500-monitor.log` passed two current-channel
monitor rounds with 112/110 packets and checked stops. The separate
`/tmp/highboy-webui-150500-sd-capture.log` passed two beacon capture lifecycles,
confirmed file close and downloaded structurally valid PCAP files. Both were
24-byte header-only files with zero records, so this does not validate payload
record storage. The generated `2026-11-25_beacon_01.pcap` and `_02.pcap` remain
under `/sdcard/wifi/loot/pcaps/`; no existing capture was deleted.

`/tmp/highboy-webui-b8ac-survey.log` completed three surveys (14/18/17 results)
in 109585 ms without timeout. The client intentionally closed the session at
the end. SDK scan passes took approximately 30 seconds each; this is slower
than the previous pacing. Two passive BLE monitor rounds also passed in
`/tmp/highboy-webui-b8ac-ble.log`. The subsequent three-survey sequence also
passed in 107022 ms (`/tmp/highboy-webui-b8ac-survey-after-ble.log`), followed
by 31/31 read/status/terminal checks in `/tmp/highboy-webui-150500-read.log`.
Neither pair of three-pass tests lost the HTTP session. UART still recorded
isolated SPI response timeouts (`cmd=0x0006`, 101 ms) during this workload;
these bounded successes do not establish sustained coexistence or eliminate
that transport warning.

Actual Chrome on the same embedded AP completed another survey, then started
packet monitoring, displayed live counters (1877 packets at stop), acknowledged
Stop while retaining counters, closed the dialog and disconnected cleanly.
The monitor checkbox was visibly separated from its label and the long counter
list pushed Close below the initial viewport; this layout defect is pending
correction, not counted as visual acceptance. Both UARTs continued recording
through this browser exercise.

These scoped results do not close the remaining physical matrix. In particular,
BLE/USB transport parity, sustained stress, destructive storage actions and
fixture-dependent transmit/read/write paths are not established by this batch.

### Follow-up live-screen failure and monitor layout

The same installed pair passed 18 safe-action checks in
`/tmp/highboy-webui-150500-safe.log`. The subsequent peripheral run
(`/tmp/highboy-webui-150500-peripherals.log`) passed seven checks but lost its
session during the second live-screen operation. At P4 uptime 991119 ms,
output-chunk delivery timed out; status command `0x06a7` also timed out at
991121 ms. Screen sharing stopped and the Companion closed without a recorded
panic. A retained diagnostic read at uptime 1256344 ms confirms the first
other-command failure was `0x06a8`, phase LOCK, elapsed 999059 us: that output
attempt had not acquired the SPI mutex. This distinguishes it from an uncertain
transmitted chunk; the correction remains under test.

The monitor layout correction generated a new bundle and passed both canonical
builds plus 1358 browser-module tests. Root inspected the actual Chrome local
fixture at `http://127.0.0.1:8769/monitor-sizes.html`: desktop 1100x760,
mobile 390x640 and short 700x320 retain a visible Close footer, inline checkbox
and compact three/two-column counters. These are fake-counter visual fixtures,
not a new hardware acceptance result. Deployment is recorded below.

The five-second SD capture rerun on the same installed pair passed both rounds
(`/tmp/highboy-webui-150500-sd-five-sec.log`): 1288 bytes / 3 records and
899 bytes / 2 records, with successful stop and native download. Files
`2026-11-25_beacon_03.pcap` and `_04.pcap` are retained beside the earlier two.
This adds real record-boundary validation to the prior header-only checks.

The per-call SPI phase / unsent-TX contention correction passed its focused
host tests and the paired canonical build (`/tmp/highboy-webui-lock-phase-build.log`).
Candidate ELF hashes: P4 `0e3b93d4d2869565334a241139538bc55f9455e0ab1c8cc129e1dd858ab09440`,
C5 `5ae2bea77bc788f1bb843226044fb1b737a515275871f629f264d7b31ffec6fd`.
C5 includes the reviewed monitor layout.

### Per-call phase correction: installed pair and bounded retest

The candidate above is installed. C5 booted and accepted its bridge health check
(`/tmp/highboy-webui-5ae2-c5-boot.log`). P4 booted the expected `0e3b93d4d` ELF
from `ota_1` and confirmed health at uptime 10789 ms
(`/tmp/highboy-webui-0e3b-boot-confirm.log`). Both UARTs were recorded during
the following real embedded-AP tests; these are not host mock results.

| Check | Evidence | Result and limits |
|---|---|---|
| Live-screen reentry with device-state polling | `/tmp/highboy-webui-0e3b-screen-soak.log` | Three rounds, 6/7/7 complete 240x320 frames over 10.9/11.1/11.3 seconds; checked STOP and reentry. Intentional final connection close. Not a sustained throughput benchmark. |
| Previously failing peripheral sequence | `/tmp/highboy-webui-0e3b-peripherals.log` | Eight checks passed: NFC configuration, GPIO ownership, microphone recorder and live screen, twice each. No session loss. No NFC tag write or external GPIO peripheral validation. |
| Files, Lua/JS, IR/Sub-GHz reception and spectrum lifecycle | `/tmp/highboy-webui-0e3b-safe.log` | 18 passed, zero failures, session retained. Does not establish optical/RF decoding or transmission correctness. |
| Read/status/console | `/tmp/highboy-webui-0e3b-read.log` | 31 passed, including battery output and invalid-command rejection without disconnect. |
| BLE passive monitor | `/tmp/highboy-webui-0e3b-ble.log` | Two rounds passed with checked stop and session retained; no GATT/HID coverage. |
| Wi-Fi survey after BLE | `/tmp/highboy-webui-0e3b-survey.log` | Three passes, 13/11/11 results over 106192 ms; no disconnect. Final session close intentional. |
| SD beacon capture | `/tmp/highboy-webui-0e3b-sd.log` | Two five-second rounds, confirmed close/download: 346 bytes / one record, then 24-byte header / no records. Files `_05.pcap` and `_06.pcap` retained; no old files removed. |
| Motion | `/tmp/highboy-webui-0e3b-motion.log` | Two start/sample/stop rounds passed with 1460/1454 samples and connection retained. |
| Audio | `/tmp/highboy-webui-0e3b-audio.log` | Two microphone-spectrum and two speaker-melody lifecycles passed; acoustic fidelity not measured. |
| Session ownership and invalid login | `/tmp/highboy-webui-0e3b-auth.log` | A second client was rejected while the first retained authenticated status access. An invalid all-zero login key did not pair; a subsequent valid login/read succeeded. No credentials changed. This does not measure rejection latency or validate account persistence/rotation. |

Actual Chrome on the embedded page showed the corrected inline checkbox and
three-column monitor counters with Close visible. Opening monitor during an
unfinished survey showed a wait message without losing the session; after the
pass completed, monitor start and checked stop worked (1392 packets in the last
browser snapshot). Closing it, starting live view, then navigating directly to
Terminal stopped screen sharing before navigation. The live 240x320 frame was
visibly rendered; `battery` then completed twice without Wi-Fi loss, followed by
an intentional Disconnect. This desktop run does not validate every viewport.

After audio/motion and SD capture, four more authenticated screen sessions each
completed three start/frame/status/stop rounds: 12 rounds, 76 complete frames,
131148 ms total measured round time, zero suite failures
(`/tmp/highboy-webui-0e3b-screen-repeat.log`). UART continued to report stream
timeouts/rejection aggregates, but no reboot or Web session loss in this run.
This is repeated lifecycle coverage, not a single uninterrupted long stream.

The screen test still generated C5 aggregate RX-rejection warnings with zero
reported CRC and short-frame errors. They do not establish electrical corruption;
their cause and long-duration transport stability remain open. UART additionally
recorded a receive-phase `0x0011` (IR_REMOTE) timeout during the safe-action suite
and isolated `0x0006` stream-poll timeouts. Retained diagnostics at P4 uptime
1075462 ms reported group 2 count 1, command `0x0011`, receive phase, elapsed
261531 us. Passing client assertions do not clear these internal failures.
The per-call phase
fix retries only mutex-wait failures before transmission and does not convert an
uncertain transmitted command into a safe replay. Full physical acceptance and
BLE/USB client parity remain incomplete.

The next candidate adds bounded wire-rejection diagnostics without changing
retry behavior, and fixes stale Dev refresh data plus per-section settings-save
feedback. Browser tests: 1362 passed; production SPI transport tests passed;
paired canonical build passed (`/tmp/highboy-webui-wire-feedback-build.log`).
Candidate ELF hashes are P4
`6ca89fcabde45f02173edb68edc089c88b56a5b6d75516cb3039e31d3066cd3f`
and C5 `a707c563505e5998bcd25737ee0c27a518e47ed5ce735c11710a55721509c959`.
Both candidates are now installed: C5 `a707c5635` accepted bridge confirmation
at uptime 4986 ms (`/tmp/highboy-webui-a707-c5-boot.log`), and P4 `6ca89fcab`
confirmed `ota_0` health at uptime 10800 ms
(`/tmp/highboy-webui-6ca8-boot-confirm.log`). The preceding batch still belongs
to the `0e3b93d4d`/`5ae2bea77` pair.

The new pair passed three screen-soak rounds with 6/7/6 complete frames
(`/tmp/highboy-webui-6ca8-screen.log`). C5 diagnostics during this run classified
the rejected packets as sequence mismatches: envelope, long-read, length, inner,
empty-cache, session and kind counters were zero in the observed summaries.
No P4 receive timeout appeared in this bounded run. Sequence direction and the
cause of the earlier failures are not yet established; this is not evidence
of an electrical CRC failure or a reason to replay arbitrary commands.

On the same `6ca89fcab`/`a707c5635` pair, the read suite passed 31 checks
(`/tmp/highboy-webui-6ca8-read.log`) and safe actions passed 18 checks
(`/tmp/highboy-webui-6ca8-safe.log`). A second screen suite passed three rounds
with 6/6/6 complete frames (`/tmp/highboy-webui-6ca8-screen-repeat2.log`). The
previously failing peripheral sequence passed all eight checks again
(`/tmp/highboy-webui-6ca8-peripherals.log`). These are bounded lifecycle tests;
they do not establish physical decoding or sustained transport reliability.

Actual Chrome verified Dev refresh and configuration save feedback. UI sounds
and vibration were disabled, confirmed saved, restored to their original enabled
values, and read back after navigating away and returning. Other preferences,
including the 600 mA charge ceiling, were preserved. One navigation attempt while
a request was pending displayed the wait message; a subsequent attempt succeeded.
The browser was explicitly disconnected afterward. Failed-save persistence and
failed Dev refresh remain host-test coverage, not forced hardware fault tests.

The current-pair Wi-Fi survey completed three passes with 16/15/14 results in
108660 ms, retaining authenticated device-state access after each pass
(`/tmp/highboy-webui-6ca8-survey.log`). The final close was intentional. This
does not cover connecting to another AP, WPA3 authentication or Ethernet routing.

Another safe-action run passed 18/18 after the survey
(`/tmp/highboy-webui-6ca8-safe-repeat2.log`), including both IR reception modes
and repeated cleanup. No new reboot or Web session loss was observed in this
batch. The delayed TX-to-RX promotion host model also passed ASAN/UBSAN
(`/tmp/highboy-webui-transition-tests.log`); its simulated loss is a possible
explanation, not measured hardware timing. Production retry policy is unchanged.

The current pair also passed `error-actions` (five checks) including malformed
scanner requests, missing-directory rejection, Lua/JS syntax failure, recovery,
active-loop cancellation and recovery after stop
(`/tmp/highboy-webui-6ca8-errors-cancel.log`). UART confirmed interpreter results
1 (error), 2 (stopped) and 0 (completed) in the intended order. The `file-lifecycle`
suite passed a 131072-byte roundtrip, upload/download cancellation after 3072
confirmed bytes, partial-content verification and shorter/empty truncation
(`/tmp/highboy-webui-6ca8-files.log`). Scratch files and their directory were
removed by checked cleanup. These runs test the production client/protocol;
they do not independently validate all corresponding browser dialogs.

After the file tests, UART `free` reported 169943 bytes internal free (minimum
145452) and 32419636 bytes PSRAM free (minimum 31842160). This snapshot does not
establish a leak-free long-duration workload. Runner host regressions passed
12/12 (`/tmp/highboy-webui-runner-tests.log`). No firmware changes or flash were
needed for these additional acceptance cases.

Chrome then exercised the port scanner with no station IPv4 uplink: the native
service returned invalid state, Configure another scan restored setup, and Close
returned to Wi-Fi without disconnect. Two presentation issues were observed:
the connected survey retained its disconnected invitation until results arrived,
and polling overwrote the requested-stop text. The scanner also claimed earlier
results existed despite zero records. These messages were corrected with host
regressions; 1366 browser tests passed. The canonical paired build passed
(`/tmp/highboy-webui-survey-feedback-build.log`), preserving the P4 ELF hash.
Only C5 changed to
`67717add5f57dcb2a2a3018d9c066c88d8109f4eaab6a55d3acecd2af8931cff`.
Its inactive-slot write/verification succeeded; the initial confirmation timed
out while physical boot was held. After reset, UART confirmed the new ELF and
bridge acceptance at 4991 ms. Chrome subsequently confirmed the first-results
placeholder, persistent Finishing this pass state, 16 completed survey results,
and the empty failed-scan message without disconnecting the session.

The user then supplied the WXT-5G uplink. UART confirmed association on channel
161 and DHCP IPv4 192.168.0.155/gateway 192.168.0.1; Chrome confirmed the same.
The AP channel change interrupted the WebUI session and a new login recovered it.
A gateway/common TCP scan still failed immediately with 0x103. Code review found
that the coordinator acquired exclusive RES_WIFI while WebUI already held it.
The adapter now passes the existing WebUI lease to the coordinator, which validates
it before scheduling and worker execution without releasing it. Native/BLE/USB
calls still acquire their own lease. ASan/UBSan service and adapter tests cover
borrowed success, cancellation, stale lease, and overlapping start rejection.
The canonical P4 build passed and app-only flash installed image
`89ef08c923b2ed99466b632f5234735c059365f1e27cfae7bc36f7c0391eff95`
with inactive-slot verification. Chrome then confirmed station 192.168.0.155 and
completed the gateway TCP/common scan: 104 checks, one OPEN result at
192.168.0.1:53, one saved record in `scan_c0a80001_c0a80001.csv`. Close returned to
the connected Wi-Fi page. UART confirmed the scan at uptime 166601–167905 ms.
The SD common-ports override was absent; the checked assets fallback supplied 104
ports. This is not a claim of exhaustive service discovery.

A later UART sample at uptime 189624 ms recorded a 500 ms SPI command 0x0001
receive timeout with raw-zero polls (253). The completed scan/session did not
restart during the observed browser test. Broader transport stability therefore
remains open; do not describe this isolated success as complete validation.


The next hardware runs on P4 `89ef08c9` / C5 `67717add` expanded coverage:
UDP/common against the gateway failed in the C5 UDP engine with ESP_FAIL before
any result. Local-network TCP/common with ping enabled resolved 254 addresses;
discovery reached the block starting 192.168.0.33 before SPI status command 0x0150
timed out (2000 ms, 1003 raw-zero polls). C5 reported increasing sequence drops.
Neither run qualifies as successful network-wide/UDP acceptance. The browser
remained responsive and displayed each failure. The ping error revealed a UI
accounting bug: skipped hosts were included in the numerator but the denominator
used only responding hosts, showing 31/1. The UI now retains discovery counters
after failure and uses the complete selected range for port-phase host progress.
Five dialog regressions pass, including this reproduced snapshot. UDP diagnostics
now retain the failure stage, port and errno before socket cleanup; existing UDP
ASan/UBSan tests pass. The changes were subsequently built and deployed: C5 ELF
`20d5240ea6de0637f5f308bc87aa7e7eaf007d22adcabec385a8c37227cc558c`,
P4 ELF `31e998c477625d43a26255efa79c96393b9b62f96462b60b84ec6e4817c5242e`.
The P4 adds the existing bounded exact-request retry to read-only scan status
0x0150; host transport regressions pass. All 1367 WebUI host tests pass.

A repeat through the embedded WebUI protocol on the real device completed the
entire 192.168.0.1–254 range with ping enabled. After reconnecting the saved
WXT-5G uplink (channel migration briefly interrupted the AP client before the
scan), all 254 pings finished before TCP scanning began. Four hosts responded;
250 were skipped. The 104 common TCP ports were checked on responding hosts.
UART uptime 197505–235732 ms records completion in approximately 38 seconds:
gateway ports 53/80 and host 192.168.0.160 ports 22/5000, including OpenSSH and
AirTunes banners. Four results were saved to
`/sdcard/wifi/port_scans/scan_c0a80001_c0a800fe.csv`; status and storage errors
were zero. No reboot or session loss occurred during this scan. Evidence:
`/tmp/highboy-lan-ping-hardware.log` and the dual UART session logs. This repeat
validates network-wide TCP/ping, not UDP or exhaustive transport stability.
The revised progress presentation still needs a repeat visual inspection.


UDP revalidation used C5 ELF
`e670a6bd4cba7adb038ee733ac335fbff81396ebfdba7d53bc13e8d186de3ee2`
(BIN `5ef94dcffcd32bc36b80d3947f9166db2cd066b4575c306c84e4c1f7a18c07e4`).
The flash tool timed out waiting for C5 confirmation while physical boot was
held; after reset UART confirmed this exact ELF and firmware acceptance by P4.
The preceding diagnostic run localized the UDP failure to `send`, port 69,
errno 12. Bounded send-pressure retries now preserve the full reply deadline
and successful-attempt count; ASan/UBSan tests include transient pressure,
persistent pressure, late replies and cancellation. A new whole-LAN UDP/common
run with ping completed 254/254 addresses, four responding hosts, 19 ports per
host, one OPEN and 21 OPEN|FILTERED records. All 22 records were saved; scanner
and storage errors were zero. Evidence: `/tmp/highboy-lan-udp-ping-retest.log`.

The subsequent combined TCP+UDP/common run also completed the entire range with
ping enabled: 254 addresses, four responding hosts, 123 checks per host, five
confirmed OPEN results and 20 OPEN|FILTERED results, all 25 saved with zero
scanner/storage errors. SSH/22 and AirTunes/5000 were both identified on the Mac.
Evidence: `/tmp/highboy-lan-both-ping-hardware.log`, dual UART logs. This tests
the real embedded WebUI transport and scanner lifecycle; it does not replace
visual acceptance of all dialogs or acceptance of unrelated firmware features.


## BLE discovery command collision and passive-monitor retest

On P4 ELF `31e998c47` / C5 ELF `e670a6bd4`, BLE discovery starts and finishes
in the C5 UART, but its next status request returns INVALID_ARG while the
WebUI connection remains alive. Source inspection confirmed that C5 scan status
and P4-local deferred preset status both occupied 0x027F. Deferred preset status
moves to 0x0280 in both headers and the WebUI client; local dispatch uses explicit
command membership so 0x027F continues to relay. The offline build gate now
rejects duplicate category/op assignments even when both headers match. The
reproduced collision fixture, preset adapter ASan/UBSan tests and eleven targeted
client tests pass. Both canonical builds and all 1367 client tests then passed.
The pair was deployed app-only: P4 build ELF
`586fb6baecaac9ff9830228540368e53222f00d61745a676618d836342e150e0`,
C5 ELF `0a575a1fe49a4bb69099971375f2acd86f806db0a0e18cf3c5357d2e97109888`.
P4 flash verification/selection succeeded; C5's initial confirmation timeout
was resolved with physical reset and UART confirmation of this ELF and acceptance.

Hardware discovery/monitor alternation then passed twice: 8/10 discovered BLE
devices, 88/63 valid advertisement records, zero invalid records, STOP confirmed
and a successful device-status command after each STOP. Session stayed connected.
`/tmp/highboy-ble-lifecycle-retest.log` records the counters. A separate same-value
preset save completed through opcode 0x0280; readback matched the original values
and the live radio identity/state was unchanged, as recorded in
`/tmp/highboy-ble-preset-hardware.log`. This confirms save-ticket completion and
readback, not changed-value persistence across reboot. The preserved settings
were not replaced with test names. Isolated 0x0006 SPI timeouts remain visible
in UART during these passing rounds; complete SPI stability is still unproven.

The passive advertisement monitor was tested independently on that installed
pair: two ten-poll rounds received 57 and 64 valid records, zero malformed frames,
confirmed STOP and successful status commands after each stop. No session loss
or reboot occurred. UART recorded an isolated 0x0006 timeout between rounds,
so this is not a claim of an entirely error-free SPI link. Evidence:
`/tmp/highboy-ble-monitor-hardware.log` and dual UART session logs. GATT, HID,
tracker and matching exposure-beacon fixtures remain unvalidated physically.

### Scanner completion, cancellation and archive acceptance on this pair

The installed pair above completed another TCP+UDP/common scan of
192.168.0.1–254 with ping enabled. All 254 discovery probes preceded port checks;
four hosts responded, five ports were confirmed OPEN and 22 were OPEN|FILTERED.
All 27 records were saved with zero scanner/storage errors. Evidence:
`/tmp/highboy-lan-whole-ping-current.log`. The initial uplink connection attempt
timed out before the scan; the subsequent session ran with a valid uplink. This
does not establish uninterrupted AP connectivity during station channel changes.

Two archive traversals of the preceding 25-record scan passed network, host and
port pagination, including SSH and AirTunes banners, followed by successful
device-status commands after Close (`/tmp/highboy-archive-hardware.log`). Chrome
also displayed its four hosts and 25-record count. This is not full visual
acceptance of every port row or responsive layout.

Cancellation was then exercised during discovery (after eight probes) and during
the port phase (after all 254 probes and two saved results). Both returned
Cancelled, busy=false, owned=false and error=0, and device status remained
available. The second start followed the first cancellation without restarting
the Highboy. The two partial results remained available in live results and in
two independent archive traversals after closing/reopening the connection.
Evidence: `/tmp/highboy-scan-cancel-hardware.log` and
`/tmp/highboy-archive-partial-hardware.log`. As specified, this cancelled scan
replaced the prior archive for the same address range; the archive then held
the two partial results; the later complete run below replaced them.

The tracked `webui_acceptance.mjs --suite error-actions` runner passed all five
checks on this pair: invalid scanner request, invalid cursor, missing directory,
Lua syntax failure/recovery and JavaScript syntax failure/recovery. The session
remained connected (`/tmp/highboy-current-error-actions.log`). These checks do not
establish BLE/USB transport parity or the remaining physical peripheral matrix.


### Current C5 WebUI asset validation and full-network repeat

With P4 ELF `586fb6baecaac9ff9830228540368e53222f00d61745a676618d836342e150e0`
and C5 ELF `5a0e98395b30cb5b65477b596c93ed6e72e8aa7eaa88d5c91835b4c689dc7eee`,
the real Chrome panel displayed the Wi-Fi command-gate busy notice. Native login
succeeded on retry; the earlier blank/pending browser attempt is not explained.
At 320 CSS pixels the saved-scan hierarchy and two gateway port/banner records
were legible, with reachable Close/Refresh controls. Console reported no messages
during that inspection. This is limited responsive coverage, not all dialogs.

After closing the browser session, the production client repeated the whole LAN
scan through the embedded HTTP transport: 192.168.0.1–254, ping enabled, common
TCP+UDP ports. All 254 discovery probes preceded port scanning, four hosts
responded, 250 were skipped, and all 123 port checks per responding host finished.
The final state was complete, busy=false, owned=false, with zero scanner/storage
errors; five OPEN and 22 OPEN|FILTERED records were saved and fetched in pages.
SSH and AirTunes banners were present. The 27-record archive replaced the earlier
partial archive for this range. Evidence: `/tmp/highboy-lan-whole-ping-retest.log`.


On the same installed pair, remote-screen reentry passed three more rounds with
six complete 240x320 frames per round over 10.8/10.6/10.9 seconds. Each STOP
completed and subsequent device status succeeded. Evidence:
`/tmp/highboy-screen-current.log`; UART confirms three starts/stops and minimum
stack headroom of 10960–11064 bytes. This does not cover landscape rendering.

The native 1 MiB microSD benchmark was exercised through the same authenticated
HTTP protocol: completion, cancellation during writing, then completion again
without restarting the Highboy. Completed rounds reached 100%, error=0; cancellation
finished at 18% with cancelled=true, error=0x103 (the defined cancellation result).
A device-status command succeeded after each round and the connection stayed open.
The two measured read/write pairs were 6.20/4.77 and 6.33/5.92 MB/s; these are
short card/filesystem tests, not USB throughput benchmarks. A successful rerun
also verifies the exclusive temporary filename was released after cancellation.
Evidence: `/tmp/highboy-storage-lifecycle.log` and P4 UART. Rendered benchmark
controls were subsequently exercised in native Chrome as described below;
removal/full-card failure scenarios remain separate acceptance work.


Native Chrome then exercised Configuration on this pair. Brightness was changed
from 100% to 80%; the panel reported a checked save, navigation away/back reread
80%, and the original 100% was restored with another successful save. P4 UART
records both screen.conf writes at uptime 1347068 and 1409745 ms. This verifies
readback across navigation, not reboot persistence or physical brightness measurement.
The settings page disabled unread controls until their values arrived.

The rendered microSD test showed writing progress, then 100% completion with
6.64 MB/s read and 5.64 MB/s write. A second start followed immediately by Close
showed “Cancelling before closing…” and returned to Configuration after cleanup.
Reopening and starting again completed at 6.52/5.93 MB/s. Desktop inspection found
readable values, progress and reachable actions. The wallpaper dialog loaded its
current Octobit selection and limits and closed without applying changes; media
selection/decode is not established by that inspection. Explicit Disconnect
changed the header to Not connected, disabled editable settings and reported that
queued changes were discarded. No device restart or involuntary session loss was
observed in this sequence. Evidence: native Chrome accessibility/screenshot tool
results and `/tmp/highboy-webui-p4-session.log`.


The tracked `--suite storage-test` runner passed on the same installed pair:
completed 1 MiB verification, confirmed cancellation at 28%, then completed
another verification; each was followed by valid device status and the session
stayed connected. Evidence: `/tmp/highboy-storage-tracked.log`. All five runner
regression fixtures passed (`node --test tools/host_link/test_webui_storage_test.mjs`).

The Lua and JavaScript consent lifecycle was tested with UUID-named temporary
scripts requesting only microSD read permission and printing a marker (no file
reads or other ABI calls). For both interpreters, Deny and Stop while waiting
produced no marker; a fresh Allow completed and produced it. A previous run's
generation was rejected during each later consent prompt. Device status remained
available after every case, and the scratch scripts were removed after confirmed
interpreter stop. Evidence: `/tmp/highboy-script-consent.log` (six passing cases).
This verifies the real shared protocol over HTTP; visual consent controls, BLE/USB
transport repetitions and capability-dependent peripheral calls remain distinct.


Native Chrome consent inspection displayed the script filename, “Read microSD
files” permission, Deny/Allow and blank output while consent was pending. It also
exposed a presentation defect: automatic status polls hid the consent block and
disabled controls while awaiting each reply; a click could meet a disappearing
button or the silent command gate. Background reads now preserve the last
acknowledged presentation until the reply, while explicit Refresh and failed reads
still invalidate consent. Script actions use explicit busy feedback without queued
execution. Forty-three targeted tests and all 1371 browser tests pass, including pending
background snapshots and failure invalidation. After regenerating the stale browser
bundle, the canonical C5 build passed at 0x23f920 bytes (25% slot free), ELF
`6455682eb8ba1c0f70de619cc23bfc8b1f1c770703b0984f14cb0f754c216f16`.
The application was written and verified in the inactive C5 slot. The flash tool
initially timed out awaiting boot confirmation; a physical reset through P4 then
produced “Bridge confirmed by P4; firmware update accepted” in
`/tmp/highboy-webui-timing-c5-boot.log`. Native Chrome was reloaded against that
installed build. Deny immediately changed the consent prompt to Stopped with blank
output; a fresh run followed by Stop did the same. Leaving for Dashboard and
returning showed Stopped, with the session still connected. A subsequent protocol
read confirmed running=false, consent=false and empty output; the temporary
`hb_ui_consent_20261211.lua` was then removed. Allow was not repeated visually;
the separate six-case protocol evidence above remains its validation. The current
read-only acceptance suite also passed 31 checks, including terminal `battery`
(32 assembled lines), invalid-command recovery and subsequent device state,
with the connection retained (`/tmp/highboy-webui-current-read.log`).

The same installed pair completed another whole-LAN common TCP/UDP scan with ping:
192.168.0.1–254, all 254 discovery probes before port scanning, three responders,
251 skipped hosts, five OPEN and twelve OPEN|FILTERED results. All 17 records were
saved and retrieved through paginated results; scanner/storage errors were zero
and ownership was released. SSH 22 and AirTunes 5000 were identified on
192.168.0.160. Evidence: `/tmp/highboy-lan-whole-ping-latest.log`.
Connecting the uplink first caused the AP channel to change and the Mac client to
reassociate, aborting that initial HTTP request; the scan itself ran only after
reconnection. This does not establish seamless AP continuity during a channel change.


Rendered text-editor testing on C5 ELF `6455682e…` exposed a session loss after
accepting the native browser save confirmation. UART remained responsive (P4
internal free 170887 bytes, minimum 155864), HTTP still returned 200, and an
independent download confirmed the scratch file remained unchanged at 696 bytes.
The cause is not yet conclusively isolated. Text saves now use an asynchronous
in-page confirmation rather than a blocking browser `confirm`, preserving receive
polling while the decision is open. Twenty-four focused confirmation/editor tests
pass, including event-loop availability, cancellation/disconnect, upload drain
and rejection of a late confirmation after the editor closes. The full suite
passed 1378 tests before those two additional late-confirmation cases. The C5
build passed at 0x23fa50 bytes (25% slot free), ELF
`497e3bddf77cc4952fc7b72fcd4d01b7fd24e5f02408e9f6c8f212e3d4f9f462`.
The C5 app-only write and verification completed; automatic boot confirmation
timed out, then a physical reset through P4 booted ELF `497e3bddf…` and logged
“Bridge confirmed by P4; firmware update accepted” at uptime 4990 ms
(`/tmp/highboy-confirmation-c5-boot.log`). The rendered repeat passed: the themed confirmation stayed responsive, Save
reported completion, and reopening retained the edited UTF-8 content. Closing an
unsaved edit and cancelling a later save did not alter the stored content. An
independent download verified 709 bytes ending in the exact text displayed by the
editor, with neither unsaved sentinel present. The scratch file was removed after
verification. No involuntary session loss occurred in this repeat.
Upload overwrite and file deletion now use the same nonblocking confirmation;
their current-view checks are repeated after the decision. These newer call
sites and the new-folder text prompt are not yet installed. The latter also
rejects late answers after navigation, reconnect, disconnect or folder changes.
The remaining native confirmations and name-entry prompts have now been
migrated: IR rename/save/overwrite, Sub-GHz save/delete, LoRa channel naming and
disable, OTA install, forgetting Wi-Fi credentials, open-hotspot settings,
DuckyScript execution, session-tag removal, saved-scan deletion and recorder
replacement. Tests reject late decisions after navigation, session retirement,
selection changes and list refresh where applicable. Recorder polling continues
while replacement confirmation is open. The complete Node suite passes 1431
tests; the C5 build is 0x23fd50 bytes with 25% slot free. C5 ELF `be1daa36736d4232f4710ac40f2a8e3fa819a2e2b8533fc7084f3610d79de7f7`
was written and verified in the inactive OTA slot. Automatic boot confirmation
timed out, but a reset through P4 booted this exact ELF and logged bridge
acceptance at 4975 ms (`/tmp/highboy-all-dialog-c5-boot.log`). Rendered acceptance
of this complete batch remains pending. After reopening Web Companion and
rejoining its AP, HTTP returned 200 and the default hardware read suite passed
31/31, including terminal `battery`, invalid-command recovery and subsequent
device-state access (`/tmp/highboy-all-dialog-hardware-read.log`). The host tests,
read checks and accepted boot do not establish complete UI or peripheral acceptance.

Rendered new-folder acceptance on C5 `be1daa367…` passed in Chrome over the AP:
the themed name dialog was legible with visible focus and actions, cancel returned
to the connected Files page, and reentry created `hb_dialog_check_20261211`.
Opening that directory showed the empty-folder state. After intentionally
disconnecting the browser, an independent authenticated client confirmed the
cancelled name was absent and listed the created directory as an empty array.
It removed only the test directory and verified absence. UART remained responsive
with P4 internal free 171051 bytes and minimum 155864. This validates this dialog
workflow, not every migrated confirmation or mobile layout.

Post-deployment regression on C5 `be1daa367…` and unchanged P4 `586fb6bae…`:

- `safe-actions`: 18/18 pass across two rounds of file roundtrip, print-only Lua/JS,
  IR receive modes 1/2, Sub-GHz receive modes 0/1/2, and spectrum start/status/stop.
  No external waveform was supplied; these are lifecycle checks, not decoding
  accuracy. Evidence: `/tmp/highboy-all-dialog-safe-hardware.log`.
- `file-lifecycle`: the 131072-byte transfer matched byte-for-byte. Download and
  upload cancellation each stopped after 3072 bytes; shorter overwrite, partial
  contents, truncation to empty and scratch cleanup passed. Evidence:
  `/tmp/highboy-all-dialog-file-hardware.log`.
- `error-actions`: 5/5 pass for malformed scanner requests/cursors, missing
  directory, Lua/JS syntax failure followed by valid execution, and interpreter
  cancellation/reentry inside those cases. Evidence:
  `/tmp/highboy-all-dialog-error-hardware.log`.

Each suite remained connected through its last assertion and intentionally closed
its session in cleanup. UART remained responsive; a P4 snapshot between suites
reported internal free 163391 bytes, minimum 149092 bytes. This snapshot is not a
long-duration memory-leak test, and these protocol checks do not substitute for
rendered acceptance of every screen.

Player WAV hardware acceptance on the same installed pair passed two rounds
using a temporary four-second 16 kHz mono PCM file at low amplitude. Status
confirmed active playback with exact duration/rate and advancing position; pause
held position across two polls; seek while paused reached exactly 2000 ms; resume
advanced to 2512 ms and explicit Stop returned inactive, all with error=0.
The fixture was removed after Stop, and the connection remained available.
Evidence: `/tmp/highboy-player-hardware-check.log` and its adjacent test script.
This is on-device decoder/control/protocol evidence, not an audible-quality
judgment. MP3, natural completion/automatic next track, rendered Player controls
and volume persistence remain distinct acceptance cases.

Player MP3 follow-up on C5 `be1daa367…`: two rounds of a synthetic low-amplitude,
two-second mono 44.1 kHz MP3 reported active playback followed by natural
completion, reaching 2063 ms with error=0. The temporary file was removed.
Evidence: `/tmp/highboy-player-mp3-check.log`.

Automatic-next verification executed the production `readPlayerStatus` function,
`PlayerSequence`, and queue helpers against the physical authenticated link,
with DOM stand-ins (not a rendered browser). Two temporary MP3 tracks were used.
Natural completion of A sent exactly one start for B and selected its path;
cancelling the sequence and stopping did not start another track. Both fixtures
were removed, and the session remained connected. Evidence:
`/tmp/highboy-player-auto-check.log`. This proves the exercised client decision
path plus actual device playback, not browser timer cadence, audible quality or
visual controls. Those rendered/timing cases remain separate.

Whole-LAN follow-up on the same installed pair completed against
192.168.0.1–192.168.0.254 with ping enabled and common TCP/UDP ports. All 254
ping probes completed before port scanning; three hosts responded and 251 were
skipped. Final status reported 254 hosts done, 123/123 port checks for the last
host, five open results and twelve UDP open-or-filtered results, with 17 saved
records and zero scan/storage errors. Results were retrieved across five pages;
the Mac's TCP 22 SSH and TCP 5000 AirTunes entries were present. The session
released ownership and closed normally. Evidence:
`/tmp/highboy-lan-whole-ping-request-retry.log` (process exit 0). The initial
connection attempt timed out before starting a scan; HTTP availability was
checked before retrying. This is protocol/device evidence, not a rendered UI
acceptance or a claim that UDP open-or-filtered ports are definitely open.

Rendered archive follow-up on installed C5 `05353ad668e…`: Chrome opened
Saved scans → 192.168.0.0/24 → hosts → ports. All three hosts and 17 stored
records were available. The Mac showed TCP 22/5000 as open with SSH/AirTunes
banners and UDP entries as open-or-filtered. Gateway pagination moved from
eight records to the remaining three and back, then Close returned to Wi-Fi
and navigation returned to Dashboard while connected. No archive was deleted
and no new scan was started during this check. Files also listed the microSD
and internal assets; the assets view disabled upload/new-folder and omitted
row deletion controls. This is desktop rendered navigation evidence, not a
mobile-layout or destructive-action test.

The subsequent UART window included a heartbeat (`0x0001`) receive timeout
at P4 uptime 29279596 ms, after the earlier clean diagnostics window. The
browser remained usable for the archive and Files checks. Transport reliability
therefore remains an open investigation; the clean short window does not
establish absence of intermittent SPI failures. Later `c5 diagnostics` at
P4 uptime 29929405 ms retained exactly one group-2 receive failure for `0x0001`
since clear, with elapsed command time 524220 microseconds; groups 0/1 remained
zero. This supports targeting the liveness request's missing exact-retry policy,
but does not prove the electrical or scheduling cause of the lost request.

Retry-policy deployment follow-up: app-only P4 write verified successfully;
a subsequent boot reported ELF `2507ad8c7…`, `ota_0`, and no pending OTA
verification. C5 app-only write/digest verification succeeded, but the script's
P4 health-confirmation stage timed out with physical BOOT asserted. After P4
reset, C5 UART reported ELF `9bfdd4a35…` and `firmware update accepted`.
Evidence: `/tmp/highboy-heartbeat-retry-flash.log`,
`/tmp/highboy-heartbeat-retry-boot.log`, `/tmp/highboy-archive-label-flash.log`
and `/tmp/highboy-webui-timing-c5-boot.log`.

Chrome authenticated again and the HTTP JavaScript matched the built bundle
SHA-256 `c27aef16abdb2422533888f2e2f3da2a165545a197a2fcef5ff706465c3cbae5`.
The saved archive visibly showed the network label on the host list and
`192.168.0.0/24 → 192.168.0.160` on its port list. Close and Dashboard navigation
retained the connection. Survey Stop after this pass also completed with 17
results. After diagnostics clear at P4 uptime 159957 ms, all three failure groups
were zero at 261540 ms (~102 seconds); C5 still counted one rejected sequence.
This short window does not prove the intermittent SPI fault eliminated. Longer
traffic and the other outstanding acceptance cases remain required.


Player volume persistence passed on the same physical pair: the production
`volumePayload` and `saveSettings` helpers applied a temporary five-point change,
read it back, closed and reauthenticated the Web session, and read the same
value again. The vibration flag was preserved. Cleanup restored the value read
at the start of this test and verified it by readback. Evidence:
`/tmp/highboy-volume-check.log` (exit 0); this proves session-reconnection
persistence, not a power-cycle test or rendered slider interaction.

The pending BadUSB view-lifecycle guards were bundled and compiled successfully
for C5 after the 1460-test JavaScript suite passed. Paired offline contracts and
generated configurations passed in `/tmp/highboy-hid-lifecycle-build.log`.
That build has not yet been flashed; the hardware results above still apply to
the previously installed C5 `be1daa367…`.

Microphone recorder protocol acceptance passed on that installed pair. A full
capture produced 80000 samples with error=0; Save returned a newly allocated
recording path, and reading its WAV header confirmed RIFF/WAVE, 16 kHz mono and
160000 PCM bytes. Close released the session; immediate reentry followed by Stop
retained a partial 10752-sample capture. Final Close succeeded and the test's
newly created recording was removed. The connection stayed available throughout.
Evidence: `/tmp/highboy-recorder-hardware.log` (exit 0) and UART microphone/store
events. No audio contents were printed or retained on the Mac. This verifies
capture/save/header/stop/reentry/close, not audible playback quality, rendered
dialog interaction or a power-loss durability test.

The BadUSB view-lifecycle build was subsequently installed using guarded C5
app-only flash. The inactive image passed verification and selection; the flash
script itself exited 2 because its automatic boot-confirmation window expired.
After the physical boot hold was cleared through a P4 restart, UART showed C5
ELF `05353ad668e52f85d2e72faf43e8841874352feb281213595a2bec458f25d7b6`
and `Bridge confirmed by P4; firmware update accepted`. P4 remained on
`586fb6bae…`. Evidence: `/tmp/highboy-hid-lifecycle-flash.log` and
`/tmp/highboy-hid-lifecycle-c5-boot.log`.
The embedded HTTP server responded after Web Companion was reopened; downloaded
JavaScript matched the generated bundle exactly. Browser loading eventually
reached the login screen without a console error, but native browser interaction
stopped responding during login. Rendered acceptance remains unproven until
that interaction issue is resolved; server availability alone does not establish
successful browser authentication.

Follow-up browser observation resolved that login uncertainty: Chrome displayed
its password-manager breach advisory over an authenticated Dashboard. Dismissing
the advisory exposed the connected panel. Configuration read back the device's
saved values; the microphone dialog progressed from Preparing to Ready and Close
returned to Configuration with the session still connected. The earlier blank
and pending snapshots must not be treated as proof of a firmware authentication
failure. On the installed C5 `05353ad668…`, a subsequent rendered test captured the full
5.00 seconds / 80000 samples, displayed peak/RMS, and enabled Play and Save.
Close returned to Configuration; Terminal navigation and `battery` completed
without disconnect. Immediate recorder reentry showed Ready with no retained
clip; Close returned to Configuration again. No recording was saved in this
browser test. The earlier busy-navigation warning was observed once but was not
reproduced after reload; its cause remains unproven, not fixed by this test.
Replacement confirmation, audible playback and mobile recorder layout remain
unverified in the rendered browser.

The same browser session then opened Audio spectrum after releasing the recorder.
Start produced live levels (frames 401 and 510, peak approximately -49 dBFS);
Stop followed by Close returned to Configuration connected. P4 UART recorded
`HOST_AUDIO_SPECTRUM: Audio spectrum stopped` at uptime 29105285 ms. A subsequent
`free` reported 171059 internal bytes and 32398876 PSRAM bytes free, with minimum
internal 155868 bytes. These are bounded observations, not a long-running leak
proof. UART evidence is in `/tmp/highboy-webui-p4-session.log`; no panic or reboot
occurred during this capture/reentry/spectrum sequence. Earlier SPI sequence
rejections and one timeout are still present in the session logs and require
separate investigation; successful audio tests do not establish a clean transport.
A later isolated window cleared the P4 retained failure counters at uptime
29226578 ms and read them at 29270753 ms: all three groups stayed at zero.
C5 sequence-drop counts are cumulative and the logged `last` opcode identifies
the last accepted request, not the rejected packet; 0x06a8/0x06a9 are Web relay
TX/RX. This short clean window does not explain the earlier timeout or prove
long-term transport reliability.

Motion/IMU rendered acceptance on that same session reached Live with roughly
109 Hz sampling, 2366 samples, acceleration/gyro/bias values and sensor-die
temperature displayed. The stationary Highboy completed its automatic zero;
Recenter was exercised without a disconnect, followed by Stop and Close.
UART confirmed `HOST_MOTION: Motion session stopped` at uptime 29246905 ms;
the browser returned connected to Configuration. Controlled rotation accuracy,
manual recalibration and mobile layout are not established by this stationary
test. The temporary capture sessions were closed; no persistent preferences were
changed in this sequence.

On the later installed pair (P4 `2507ad8c77…`, C5 `9bfdd4a35d…`), Chrome
remained responsive. Terminal `battery` displayed “Command completed” and
navigation stayed connected. The Scripts picker opened `/sdcard/scripts` and
reported no matching files; interpreter execution was not tested in this pass.
Remote screen reached `240 × 320 · Live`, then Stop returned `Stopped`.
UART confirmed screen sharing started at uptime 443120 ms and stopped at
453930 ms, with 11064 bytes minimum worker stack free. After stopping, internal
heap was 170819 bytes free (minimum 153444), and PSRAM was 32421728 bytes free.
At uptime 473327–473337 ms, all three retained P4 SPI failure groups remained
zero since their earlier clear. C5 nevertheless reported nine cumulative
sequence rejections with zero CRC failures; this is not a transport-clean claim.
No reboot occurred during this bounded terminal/picker/screen-share test.

The same installed pair subsequently passed rendered Files → Scripts execution
for both project examples. The initially empty `/sdcard/scripts` received
`tools/scripts/examples/hello.lua` (158 bytes) and `hello.js` (202 bytes) through
the browser upload control; each transfer reached 100% and appeared in the list.
The shared script picker selected each file. Lua displayed all five square values
and `LUA FINISHED`; JavaScript displayed all five values and
`{"language":"JavaScript","finished":true}`. Each transitioned from Running to
Completed, reenabled Run and disabled Stop, while the panel stayed connected.
P4 UART confirmed result 0 at uptimes 578050 and 624613 ms respectively.
Afterward, internal heap was 170783 bytes free (minimum 153444), and PSRAM was
32421728 bytes free (minimum 31880048). No reboot occurred during these runs.
The examples remain on the SD card. This verifies basic upload/selection/output
and interpreter execution, not cancellation, privileged ABI access or long-run
memory stability. C5 cumulative sequence rejections rose to 26 with zero CRC
failures during the window; their cause remains under investigation.

The diagnostic C5 ELF `38f7cce8b7ae69a31b2addd250378199d77d7ad7237ef2c3c20e9bd423232b3e`
was installed app-only with verified image/fallback digests. Automatic P4 boot
confirmation timed out; after a P4 reset released physical BOOT, the C5 UART
reported this ELF and `OTA_SVC: Bridge confirmed by P4; firmware update accepted`.
Logs: `/tmp/highboy-sequence-detail-flash.log` and
`/tmp/highboy-webui-timing-c5-boot.log`. The first 31-operation read/terminal suite
and three consecutive repeats all passed (124 assertions across four sessions),
including `battery` output and rejected unknown commands without session loss.
Evidence: `/tmp/highboy-sequence-detail-read.log` and
`/tmp/highboy-sequence-detail-repeat-{1,2,3}.log`. These exercise the production
Web transport/client parsers, not rendered browser interaction.
C5 classified all 24 cumulative sequence rejections in this window as FETCH-ahead;
other sequence classes and CRC rejection remained zero. P4 failure diagnostics,
cleared at uptime 95955 ms, were all zero at 142472–142482 ms. This supports
recovery of the observed delivery misses, not a claim that they no longer occur
or that their physical/timing cause is established. No reboot occurred during
the read suites. Shared Host Link script and native runner regressions also pass,
including cancellation, deadline, task failure and bounded output; these remain
host tests rather than physical cancellation acceptance.

Follow-up on the same installed pair exercised physical cancellation through the
production client: `error-actions` passed all five grouped checks, including a
syntax failure, successful rerun, confirmed stop of an active loop, and successful
post-stop execution for both Lua and JavaScript. Its scratch files were removed.
`screen-soak` passed three Start/frames/Stop/reentry rounds of 10.77, 10.61 and
10.96 seconds, assembling 6, 6 and 7 complete 240×320 frames. The final disconnect
was deliberate suite cleanup. `file-lifecycle` passed a 131072-byte exact roundtrip,
download/upload cancellation after 3072 bytes, partial-file verification,
truncating overwrite and cleanup of its own UUID directory. Logs:
`/tmp/highboy-sequence-error-actions.log`, `/tmp/highboy-sequence-screen-soak.log`
and `/tmp/highboy-sequence-file-lifecycle.log`.
P4 diagnostics remained zero at uptime 254420–254430 ms. C5 cumulative rejections
now included two invalid envelopes and 65 FETCH-ahead cases, without inner CRC
failures. Thus the successful tests establish bounded recovery/lifecycle behavior,
not elimination of transport loss. These tests did not exercise rendered Stop
buttons, landscape frame geometry or physical RF reception/transmission.

`safe-actions` subsequently passed 18 checks across two rounds: scratch file
roundtrip, Lua/JS execution, both IR receive modes, three Sub-GHz receive modes,
and spectrum start/status/stop. The spectrum status reported polling with no
error. UART recorded the expected receive workers; no signal source was applied,
so these checks establish start/stop/reentry only, not decoding accuracy or RF
sensitivity. No radio transmission was requested, and no reboot or session loss
occurred. Evidence: `/tmp/highboy-sequence-safe-actions.log` plus both UART logs.

### Page-state deployment acceptance (2026-12-11)

The paired build passed at P4 `0x494070` and C5 `0x23ff40` bytes. P4 ELF
`cd9cf614a13f1bb203ef37f8fa1325b052817a609dff71709766761891c5be78`
booted normally from `ota_1`. C5 ELF
`e1c3b9cea0dd7f07d0545e90546d00d02ce32c161befd2c49bcd2dcf807242fa`
logged `Bridge confirmed by P4; firmware update accepted`. Its guarded flash
verified both candidate and fallback but initially timed out waiting for boot;
a subsequent P4 reset released the physical C5 BOOT state and enabled the
observed confirmation. Evidence: `/tmp/highboy-file-page-{p4,c5}-flash.log` and
`/tmp/highboy-file-page-c5-boot.log`.

The hardware read suite passed 33 checks without disconnect, including both
legacy directory requests and state-aware traversal through the final empty
page. Evidence: `/tmp/highboy-file-page-device-read.log`. Chrome then loaded the
embedded panel afresh and showed Next disabled at `/sdcard`, at
`/sdcard/scripts` (two files), and in the shared Scripts picker. The terminal
`battery` action visibly completed with separate readable lines and an enabled
Run button. The same authenticated session remained connected.

P4 free internal heap afterward was 171051 bytes, minimum 155864; PSRAM free
32423472, minimum 32388280. No reboot was observed during this window. C5 still
reported 14 FETCH-ahead rejections, zero other rejection reasons and zero CRC
failures in this boot's observed interval. This does not establish absence of
SPI loss or full feature acceptance. Large-directory continuation and filtered
empty-page controls have host tests but were not exercised in rendered hardware
navigation in this checkpoint. BLE/USB clients were not exercised with the new
optional FILE_LIST request form.

### Configuration and landscape screen acceptance (2026-12-11)

On the same `cd9cf614a…` / `e1c3b9cea…` pair, Chrome read brightness 100%,
portrait orientation, 300-second timeout and enabled dimming. Brightness was
changed to 80%, the interface reported a successful save, and leaving/reopening
Configuration read back 80%. It was then restored to 100%. Landscape was applied
through the same control; Remote screen received a complete visible 320×240
image of the native locked Companion screen. Navigating directly from live view
to Configuration stopped the worker, as recorded at P4 uptime 383225 ms (minimum
stack free 11076 bytes). Portrait was restored and saved at 390969–390971 ms.
No disconnect or reboot was observed during these operations. This validates
readback across page reentry, not reboot persistence or every display setting.

One navigation click was rejected with the current-operation message while
periodic telemetry was active; a second click succeeded. The follow-up source
change queues only navigation behind that refresh and has 1496 passing browser
tests.

The follow-up C5 ELF `a93c7b029…` (app `0x23ffa0`, 25% slot free) was installed
app-only with P4 unchanged. The flash helper timed out awaiting boot confirmation;
after releasing the physical boot condition through a P4 restart, C5 logged
`Bridge confirmed by P4; firmware update accepted`. Evidence:
`/tmp/highboy-navigation-refresh-c5-flash.log` and
`/tmp/highboy-navigation-refresh-c5-boot.log`.

The updated pair passed 33/33 read checks, including the terminal battery action,
without session loss (`/tmp/highboy-navigation-refresh-device-read.log`). Chrome
then reloaded the embedded bundle and navigated Configuration → Dashboard →
Files → Scripts → Configuration without another click or a busy notification.
Configuration read back 100% brightness and portrait, now also confirming their
reboot persistence. The deterministic telemetry overlap remains a host-test
result, not a timing claim inferred from these rendered clicks.

Afterward P4 internal heap was 171051 bytes free, minimum 155864; PSRAM was
32423476 bytes free, minimum 32388820. The observed C5 UART window contained one
FETCH-ahead rejection and zero CRC failures, with no observed reboot or visible
disconnect. This does not resolve the broader SPI sequencing investigation or
complete the physical feature matrix.
