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

# Quartermaster Host Link contract

SYSTEM category `0`, P4-local operations `0x8B` (control) and `0x8C`
(snapshot). Both protocol headers reserve these values under stock SPI v2.
They use the existing authenticated Host Link route, framing and responses
across USB, BLE and the embedded WebUI. No new authentication mechanism is added.

## Requests and results

Existing drive controls and snapshots remain one byte. Credential writes use
the bounded form below. Invalid length/value returns INVALID_ARG;
unknown operations return UNSUPPORTED. Resource/owner conflicts return BUSY;
allocation and serialization failures return ERROR. Successful replies are UTF-8
JSON objects, at most 1023 bytes excluding the transport's own response header.

| Control byte | Action |
| --- | --- |
| 0 | Start a Companion-owned drive |
| 1 | Save and stop |
| 2 | Toggle pause |
| 3 | Toggle ten-minute Quiet |
| 4 | Cycle GPS baud while idle |
| 5, field, value bytes | Replace a credential; an empty value removes it |
| 6, after:u32 LE | List four finalized logs after this session ID; zero starts the first page |
| 7, site:u8, id:u32 LE | Start a Companion-owned upload of the selected session |
| 8 | Cancel the Companion-owned upload |
| 9, action:u8 | Receiver control: 0 LoRa start, 1 LoRa stop, 2 next preset, 3 SDR start, 4 SDR stop, 5 next mode, 6 next preset, 7 tune down, 8 tune up, 9 next step, 10 next gain |
| 10 | Cancel both Companion-owned receivers; native owners are untouched |
| 11, theme:u8 | Save app theme: 0 system, 1 Dark, 2 Light, 3 BWM, 4 WDGWars; returns page 41 |
| 12, action:u8, value:u8 | Node: action 0 starts kind value (0 JCMK, 1 Biscuit Ultra/Pro plain-text Wi-Fi); 1 stops (value 0); 2 pairs candidate index 0–3; returns page 42 |
| 13, paused:u8 | Explicit pause (1) or resume (0); exactly two bytes; returns summary |
| 14, quiet:u8 | Enable ten-minute Quiet (1) or clear Quiet (0); exactly two bytes; returns summary |

A drive-control reply is the summary below; credential writes return page 17. Start/stop are asynchronous: success
confirms the request, not successful recording or saving. Poll `active`,
`running`, `finishing`, `storage_errors` and `message` until the transition ends.
During an active drive only its owner can mutate it. Native-owned sessions are
read-only to Companion. Before enabling a new drive, wait for `active=0`.

| Snapshot byte | Object |
| --- | --- |
| 0 | Summary, schema version 1 |
| 1–8 | Recent alert at index `byte-1`; absent entries are `{}` |
| 9–16 | Recent device at index `byte-9`; absent entries are `{}` |
| 17 | Credential presence and upload capability, schema version 1 |
| 18 | Saved-log page and live upload snapshot, schema version 1 |
| 19 | LoRa receiver status |
| 20 | RTL-SDR receiver status and 64 spectrum bins |
| 21–24 | LoRa packet at index `byte-21` |
| 25–40 | Aircraft at index `byte-25` |
| 41 | Saved theme: version 1, theme 0–4, name |
| 42 | Dedicated node status and discovered cores |

Summary boolean fields are numeric 0/1: `active`, `running`, `finishing`,
`paused`, `quiet`, `gps`, `gps_online`, `storage`, `wifi`, `ble`, `saturated`.
`owner` is 0 for the device, 1 for Companion, 3 for console and meaningful for active sessions.
Nonnegative counters are `wifi_unique`, `ble_unique`, `rows`, `observations`,
`unlocated`, `alerts`, `storage_errors`, `dropped`, `invalid`, `elapsed_s`,
`baud`, `recent_count` (0–8), `alert_pages` (0–8), `quiet_s`, `gps_errors` and
`alert_suppressed`. `message` is bounded to 95 bytes in the firmware snapshot.
When `gps=1`, `latitude`, `longitude`, `satellites`, `hdop`, `speed_kmh` and
`gps_age_ms` describe the current validated fix. Coordinates are absent when
no fresh fix exists; clients must not retain them as current.

Device objects contain `name`, `address` (canonical six-byte MAC), `source`
(1 Wi-Fi, 2 BLE, 3 LoRa evidence), signed `rssi`, `channel` and monotonic `received_ms`.
Alert objects also contain `id`, `category`, `reason`, `confidence` (0–2) and
`located` (0/1); located alerts include observation-time coordinates. Names and
reasons are received evidence and must be rendered as text, never markup.
The current UI retains at most eight alerts and eight device rows. Paging reads
live snapshots, not a frozen transaction; preserve selection by alert `id`,
discard duplicates and tolerate new arrivals during a multi-page refresh.

## Credential settings

CONTROL byte 5 is followed by a field byte and 0–256 visible ASCII bytes, without
a terminating NUL. Fields: 0 WiGLE API Name, 1 WiGLE API Token, 2 WDGWars key,
3 Wardrift key. Zero value bytes means explicit removal. Control bytes, embedded
NULs, oversized values, unknown fields and a colon in the WiGLE name are rejected
before storage. Blank replacement forms must not accidentally send removal.

The successful response and STATUS page 17 contain only `version:1`, `present`
(four-bit mask), `available` (0/1), `sites` (0–3; WiGLE requires both bits) and
`upload_supported:true`. Saved keys are never returned, even partially. A saved
key means configured, not online-validated. Failure returns ERROR, not a success
placeholder. Key changes use the same service as the native editor and do not
pause or stop capture. They do not start an upload or change drive ownership.

Host Link authentication and existing transport access checks still apply. No
new authentication or encryption is introduced. Prefer native/USB key entry;
Web/BLE payload confidentiality is not provided by this contract. The embedded
client uses password fields, clears drafts on navigation/close and clears its
request byte buffer after completion. No key values belong in logs, telemetry,
screenshots or session exports.

## Saved-log upload contract

Upload controls return page 18. Start/list are asynchronous: an OK response
acknowledges the request only. Poll until `busy=0`; page 18 does not contain keys.
It includes numeric 0/1 `busy`, `listing`, `more`; `owner` (0 native, 1 Companion, 3 console),
`cursor`, `list_error`, `file_id`, `total`, `site`, `state`, `error`, `sent`, `http`,
`receipt` (at most 63 alphanumeric/hyphen/underscore characters), and `logs`.
At most four log objects contain `id`, `bytes`, `modified` (UTC epoch seconds).
Request the next page with the final row's ID when `more=1`. An empty page is valid.

Sites are 0 WiGLE, 1 WDGWars, 2 Wardrift. States are 0 ready, 1 preparing,
2 connecting, 3 sending, 4 awaiting receipt, 5 accepted, 6 already received,
7 failed and 8 cancelled. Errors are 0 none, 1 network, 2 clock (reserved),
3 secure connection, 4 credentials rejected, 5 rate limit, 6 size limit,
7 service rejection, 8 invalid reply, 9 timeout, 10 storage, 11 missing keys,
12 busy and 13 receipt uncertain. `sent` is CSV bytes written to the HTTP client,
not multipart overhead or server processing progress. A completed send is not an
acceptance until state 5/6. An accepted result can retain storage error 10 if the
local receipt could not be saved. `busy` may remain set briefly during cleanup.

Upload ownership is independent of drive ownership. A view may read either
owner's progress but can cancel only its own active operation. Back/Home does
not cancel. Closing an owning client cancels its upload and waits for cleanup;
disconnect or the 30-second client lease requests cancellation. A lost response
does not trigger automatic resubmission. Clients must allow inspection of errors.

P4/C5 SYSTEM opcodes `0x1c`–`0x21` provide BEGIN, KEY, OPEN, DATA, STATUS, CANCEL.
The packed structures live in `common/quartermaster/qm_upload.h`. BEGIN binds a
nonzero token, file ID, size and site. KEY and DATA carry token, offset, length,
field and at most 224 data bytes; exact retries are idempotent and gaps rejected.
Only one queued chunk is retained, with BUSY backpressure. STATUS distinguishes
bytes accepted by C5 from bytes written to HTTP. Every operation validates the
token. CANCEL is idempotent; active remains true until the network worker exits.
OTA download/migration/flash and uploads exclude one another. Both processors
must use the matching build; these are additions to the existing SPI v2 contract.

## Receiver contract

Control 9 is exactly two bytes; control 10 is exactly one. Values outside 0–10
are INVALID_ARG. Control 9 replies with page 19 for actions 0–2, or page 20 for
3–10; control 10 returns page 19. Start acknowledges an asynchronous request,
not successful reception. Stop is idempotent when idle. Configuration changes
require an idle receiver. Actions 6–8 return BUSY in ADS-B mode (fixed 1090 MHz).
Spectrum tuning saturates at 24 and 1700 MHz, rather than wrapping. Gain cycles
automatic then nominal 0.0/8.7/19.7/29.7/38.6/49.6 dB. Settings persist across
receiver restarts during this firmware session; they are not saved across reboot.
An active receiver may be stopped only by its owner.
Start while owned (even by the same client) returns BUSY; status polling is safe.

All receiver pages have `version:1`. Pages 19/20 use numeric `state` (0 off,
1 starting/stopping, 2 receiving, 3 error) and `owner` (0 native, 1 Companion,
2 idle, 3 console). **Owner, not state, determines whether cleanup is complete**. Error
state may retain ownership while hardware drains. Both include `message`
(up to 63 bytes), `frequency_hz`, `dropped` and bounded history `count`.

Page 19 adds `profile` (0–4), `preset`, `bandwidth_khz`, `sf`, `packets`,
`errors`, `malformed`; count is 0–4. Page 20 adds `mode` (0 spectrum, 1 ADS-B),
`sample_rate`, `blocks`, `crc_errors`, `messages`, `peak_dbfs`,
`peak_offset_hz`, `tune_step_hz` (10000/100000/1000000/10000000),
`manual_gain` (0/1), `gain_tenth_db` (0–496 requested nominal gain), and `spectrum` (exactly 64 integers, 0–100); count is 0–16.
LoRa dropped means capture-queue loss; SDR dropped means IQ transport/ring loss.
The drive summary separately counts capture-queue losses for both sources.

Packet/aircraft pages include numeric `present` (0/1). Present packets contain
`received_ms`, `frequency_hz`, `source`, `destination`, `packet_id`, `length`
(1–255), signed `rssi`/`snr`, `protocol` (0 raw, 1 LoRaWAN, 2 mesh), `type`,
`header_valid` (0/1), and `bytes` (exactly length × 2 hex characters). Present
aircraft contain `icao` (24-bit), `callsign` (up to eight characters), `messages`,
`has_altitude` (0/1), `altitude_ft`, `seen_age_ms`, and `has_position` (0/1).
When `has_position` is 1, `latitude` (−90…90), `longitude` (−180…180) and
`position_age_ms` (0…15000) are present. Expired coordinates are omitted.
Position is airborne global CPR from compatible even/odd pairs within 10000 ms;
software receive time is monotonic and includes gaps in USB delivery. These
additive version-1 fields describe the aircraft, independently of receiver GPS.
Packet headers are unauthenticated;
CRC-valid aircraft broadcasts do not authenticate identity. Render received
strings as text. Histories are live bounded snapshots, not frozen paginations.

Receiver ownership is independent of drive/upload ownership. Valid requests
renew the 30-second Companion lease; disconnect, expiry or control 10 requests
receiver cleanup. Back/Home keeps reception running; explicit close waits for
its owned receivers. Native app exit cancels only native receivers. Receiver
errors do not stop a drive. USB SDR excludes USB Companion and other USB host
owners; an accepted start can subsequently fail on USB ownership. Native or BLE
control is required for SDR (BLE control may occupy BLE survey). The same
handlers serve all Host Link transports; no dedicated external-client source
was available to update outside the embedded adapter.

## Ownership and cancellation

The shared dispatcher accepts a trusted service owner, not an owner supplied by
the request payload. Host Link always supplies Companion (1); the registered
`quartermaster` console command supplies console (3). Console-owned work has no
Companion lease and remains read-only to native/Companion views. Console reads
never renew Companion leases. Only explicit console stop/cancel requests end
console-owned work. The idle receiver/node sentinel remains 2. Controls 13/14
are idempotent and reject values other than 0/1. See the
[console guide](../../quartermaster/docs/CONSOLE.md) for the text command mapping.

Valid requests renew a 30-second Companion service lease. Host Link disconnect
or lease expiry requests save/stop only for a Companion-owned drive. Cleanup
waits for stock capture and BLE-session shutdown before releasing queues and SD.
If a shutdown acknowledgement fails, `finishing` remains visible while retrying.
A client closing its own active view sends stop and waits for `active=0`;
closing a native-owned read-only view sends no stop command.
If saving reports storage errors, the native and embedded Companion views keep
the result visible until the user explicitly leaves. Idle status clears live
GPS flags; observation-time coordinates remain in saved alerts.

Transport resources remain owned: Wi-Fi WebUI can block Wi-Fi survey and BLE
Companion can block BLE survey. USB Companion is the intended simultaneous
Wi-Fi/BLE control path. A partial receiver state remains visible; no placeholder
claims a receiver started when it is busy.

## Clients and validation

The embedded `quartermaster.mjs` adapter exposes the eight home selections,
keeps polling during navigation, and uses the shared `link.command` contract
for Web/BLE/USB, exposes all native drive controls, GPS quality, error counters,
recent devices and alert details, and dismisses stale UI on disconnect. The
host C test compiles the real handler against cJSON; JavaScript tests cover
parsing/routing and dialog save/read-only/disconnect behavior with fixtures.
These tests do not prove device transport throughput, RF coexistence or SD
durability. Separate external Companion app source was not present, so its
dedicated screen and real BLE/USB/Web sessions still need integration/acceptance.

## Themes and dedicated nodes

Controls 11 and 12 are exactly two and three bytes respectively. Invalid lengths,
IDs, indices and nonzero stop values return INVALID_ARG. A native-owned node
returns BUSY to a different owner. Both kinds start asynchronously: Biscuit uses
[12, 0, 1] and reports manager compatibility or role errors through status.
Theme changes persist only after an NVS commit succeeds.

Node page 42 has version 1; `kind` 0 JCMK / 1 Biscuit; state 0 off, 1 searching,
2 choose core, 3 waiting assignment, 4 scanning, 5 stopping, 6 error, 7 unsupported;
`active` 0/1; `owner` 0 native / 1 Companion / 2 idle / 3 console; `channel`, `pending` (0–8),
`observed`, `sent`, `persisted`, `rejected`, `dropped`, `invalid`, `radio_errors`,
`message` (at most 63 bytes), and `cores` (at most four objects with `address` and
signed `rssi`). Counters are unsigned 32-bit. `sent` counts completed radio sends,
including retries; `persisted` requires a core persistence receipt. Biscuit legacy
receipts cannot establish persistence, so that counter stays zero and clients
display "Storage: check Biscuit log". Its Wi-Fi scan requires role 1 plus a valid
channel plan from the selected manager. Encrypted sessions and other roles are
unsupported; stop/release and role/link expiry end scanning.

Node start is asynchronous. A successful control response is not RF acceptance.
Pair only a displayed candidate; an expired candidate cannot start scanning.
Polling renews the Companion lease. Explicit stop, disconnect or 30-second lease
expiry requests cleanup. Native drive, Wi-Fi upload and the embedded Wi-Fi server
conflict with this exclusive radio mode; USB/BLE use the same service contract.

Paired private SPI Wi-Fi IDs 0x6B/0x6C carry node control/status. Control has two
bytes `[action,value]`; status has no payload. Both return the packed 134-byte
`qm_node_view_t` version 1 from `common/quartermaster/qm_node.h`. All counters are
little-endian, and both chips are built from the same header. Status renews the
five-second P4 lease. Stop/status remain callable during busy radio cleanup.
