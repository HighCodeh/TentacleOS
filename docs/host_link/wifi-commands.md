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

# WiFi command reference (host link)

Byte-level request/response contract for **every WiFi command** the companion
app can issue over the host link (USB CDC or BLE). Pair this with:

- [`app-guide.md`](./app-guide.md) - transports, the frame envelope, the security
  handshake, sessions/streams, the generic data pipe. Read it first.
- [`protocol.md`](./protocol.md) - the formal wire contract.
- `firmware_*/components/Service/spi_bridge/include/spi_protocol.h` - the source
  of truth for ids and payload structs.

All multi-byte integers are **little-endian**; structs are `__attribute__((packed))`.
Every command is a `CMD` frame with `category = 0x01` (`SPI_CAT_WIFI`) and the
`op` listed below. Every response is a `RESP` whose payload is
`[status u8][data...]`; `status` is `0` OK, `1` BUSY, `2` ERROR, `3` UNSUPPORTED,
`4` INVALID_ARG. "resp: none" means the data section is empty (just the status).

The device relays these to the C5 radio coprocessor exactly as its own firmware
does, so the ids and payloads here are identical to the internal SPI contract.

---

## 1. Result delivery patterns

Three shapes recur; each command below says which one it uses.

- **Immediate** - the `RESP` data carries the whole answer (e.g. a MAC, a flag).
- **List via data pipe** - the command starts/returns work, then you pull the
  rows with the generic data pipe: `CMD category=0x00 op=0x05`
  (`SPI_ID_SYSTEM_DATA`), payload `[index u16]`.
  - `index = 0xFFFF` -> `RESP` data `[count u16]`.
  - `index = 0 .. count-1` -> `RESP` data = one fixed-size record (layouts in §5).
- **Session + stream** - the `RESP` data is `[session_id u32]`; the device then
  pushes `STREAM` frames until you stop it. Heartbeat every ~2 s with
  `SESSION_HEARTBEAT` and end with `SESSION_STOP` (see [`app-guide.md`](./app-guide.md) §7).

### Scans are asynchronous (non-blocking)

`SCAN` (`0x10`), `APP_SCAN_AP` (`0x20`), `APP_SCAN_AP_DETAIL` (`0x2A`),
`APP_SCAN_CLIENT` (`0x21`) and all
`PORT_SCAN_*` (`0x49`-`0x4C`) run on the C5's async scan runner so the link is
never blocked while they run. They return `OK` (or `BUSY` if a scan is already
running) **immediately**. Poll **`SCAN_STATUS` (`0x50`)** - `RESP` data
`[busy u8]`, `1` while any scan is in flight - and once it reads `0`, fetch the
rows from the data pipe. Only one scan (AP, client, or port) runs at a time.

---

## 2. STA / AP / radio control

While the embedded WebUI HTTP server owns the Highboy AP, commands that stop
Wi-Fi or reconfigure that AP (`0x14`, `0x16`–`0x1B`) return BUSY. This includes
SET_ENABLED(true): the native setter reapplies the AP configuration and can
restart it. Close WebUI on the device before changing the hotspot. Station
connect/disconnect and network identity queries remain available. Connecting a
station can move the AP to the uplink channel; reconnect to the same Highboy AP
address if the browser briefly loses the connection. The guard also covers a
server whose teardown has failed, while its resources are retained.

The browser survey performs one command per polling step, appending results as
they arrive. Wi-Fi repeats by default with a three-second pause; BLE discovery
uses a single five-second pass. “Stop after this pass” prevents the next scan;
it does not pretend to cancel an already-running C5 scan. Leaving the page or
disconnecting drops the browser job and ignores its pending response; the current
bounded native pass may finish on the C5. The next scan still passes the existing
async-runner admission gate. Opening network details pauses result polling, so
selection remains stable while entering credentials.

The Connection panel shows station and hotspot IP, MAC, mask and gateway from
GET_IP_INFO. Disconnect uplink only disconnects STA, keeping the local AP usable.


| op | name | request payload | response | pattern |
|----|------|-----------------|----------|---------|
| `0x10` | `WIFI_SCAN` | none | none (async) | poll `0x50`, then data pipe -> `wifi_ap_record_t` (raw IDF struct; prefer `0x20`) |
| `0x50` | `WIFI_SCAN_STATUS` | none | `[busy u8]` | immediate |
| `0x11` | `WIFI_CONNECT` | `ssid[32]` alone for saved credentials, or `ssid[32] + password[64]` for explicit credentials (zero-pad both fields; an empty password selects an open network) | none | immediate |
| `0x12` | `WIFI_DISCONNECT` | none | none | immediate |
| `0x13` | `WIFI_GET_STA_INFO` | none | `ssid[32]` (connected SSID; `ERROR` if not connected) | immediate |
| `0x14` | `WIFI_SET_AP` | `ssid` (1..32 bytes, not padded) | none | immediate |
| `0x15` | `WIFI_START` | none | none | immediate |
| `0x16` | `WIFI_STOP` | none | none | immediate |
| `0x17` | `WIFI_SAVE_AP_CONFIG` | `spi_wifi_ap_config_t` (§5) | none | immediate |
| `0x18` | `WIFI_SET_ENABLED` | `[enabled u8]` | none | immediate |
| `0x19` | `WIFI_SET_AP_PASSWORD` | `password` (0..64 bytes) | none | immediate |
| `0x1A` | `WIFI_SET_AP_MAX_CONN` | `[max_conn u8]` | none | immediate |
| `0x1B` | `WIFI_SET_AP_IP` | `ip` string (0..15 bytes, e.g. `"172.0.0.1"`) | none | immediate |
| `0x1C` | `WIFI_PROMISC_START` | none | none | immediate |
| `0x1D` | `WIFI_PROMISC_STOP` | none | none | immediate |
| `0x1E` | `WIFI_CH_HOP_START` | none | none | immediate |
| `0x1F` | `WIFI_CH_HOP_STOP` | none | none | immediate |
| `0x4E` | `WIFI_GET_MAC` | optional `[iface u8]` (`0`=STA default, `1`=AP) | `mac[6]` | immediate |
| `0x4F` | `WIFI_GET_IP_INFO` | optional `[iface u8]` (`0`=STA default, `1`=AP) | `spi_wifi_ip_info_t` (§5) | immediate |
| `0x66` | `WIFI_GET_AP_CLIENT_COUNT` | none | `[count u8]` | immediate |
| `0x67` | `WIFI_GET_AP_CLIENTS` | none | `[count u8][spi_wifi_ap_client_t[count]]` | immediate |
| `0x68` | `WIFI_REGION_GET` | none | region v1, 10 bytes | immediate |
| `0x69` | `WIFI_REGION_SET` | country code, exactly 2 ASCII bytes | confirmed region v1, 10 bytes | immediate |
| `0x6A` | `WIFI_REGION_LIST` | catalog offset u8 | catalog page | immediate |

`WIFI_CONNECT`: the firmware requires at least 32 bytes (the SSID field). Send exactly 32 bytes to request saved credentials, or exactly 96 bytes with a
zero-padded 64-byte password field. To explicitly connect to an open network,
send the 96-byte form with an empty password. The dispatcher rejects other sizes.

An accepted `WIFI_CONNECT` request does not confirm association or DHCP. The
WebUI shows this distinction before submission and after acknowledgement. A
channel change can interrupt the HTTP session: the network dialog reports an
unconfirmed outcome, keeps Close available, and offers the existing panel login
flow. It never automatically resubmits credentials. Check uplink reads `0x4F`
with STA interface zero; its IPv4 address describes the current interface, not
proof that the selected SSID was joined. BLE/USB clients use the same commands
and may query `0x13` for the connected SSID. Pending dialog work is retired on
close/disconnect; a later response cannot report success in a different session.

---

### Wi-Fi region (0x68–0x6A)

These authenticated commands use category `0x01` through the shared C5 service
on WebUI, BLE and USB. GET and successful SET return exactly:

| Offset | Type | Meaning |
| --- | --- | --- |
| 0 | u8 | version = 1 |
| 1 | ASCII[2] | country code (`BR`, `US`, `01`, etc.), no NUL |
| 3 | u8 | policy: 0 automatic, 1 selected/manual |
| 4 | u8 | first 2.4 GHz channel |
| 5 | u8 | number of 2.4 GHz channels |
| 6 | u32 LE | SDK 5 GHz channel bitmap |

Bits 1–28 map to channels `36,40,44,48,52,56,60,64,100,104,108,112,116,120,
124,128,132,136,140,144,149,153,157,161,165,169,173,177`; other bits are zero.
The domain mask describes availability, not permission for every operation;
SoftAP/DFS restrictions still apply. `01` is the conservative world domain.

LIST returns `[version=1, total, count]` followed by up to six entries
`[code ASCII[2], name_length u8, name UTF-8[name_length]]`. Names contain 1–24
bytes. Start at offset zero and advance by count until total; an offset equal to or greater than
total is INVALID_ARG.
The catalog is the pinned SDK's 45 supported codes; do not invent masks.

SET persists the validated code in C5 SDK NVS with automatic country adoption
disabled, then returns confirmed readback. It does not modify P4 SD preferences
or restart the AP. BUSY means an active scan/session/capture/hopper/temporary
hotspot, connected uplink, or active channel outside the common 20 MHz 1–11
range; failure to acquire the C5 service lock also returns BUSY. Malformed payloads or unsupported codes return INVALID_ARG; SDK/readback failure returns ERROR; a transport timeout remains an uncertain outcome. Failure attempts rollback, but clients must
query again after an uncertain outcome instead of automatically repeating SET.

The Companion form reads the catalog and current country, applies once, and
requires matching manual-policy readback before showing success. Close or
transport loss drains its pending request and suppresses late rendering.
Native settings use the same backend via the settings worker; UART uses
`wifi region [list|CC]`. Both P4 and C5 applications must be updated; the browser
bundle is embedded in the C5 app. Existing operations and session formats remain
unchanged. An older peer may return UNSUPPORTED, which clients display as an error.

---

## 3. App scans, attacks, monitors

| op | name | request payload | response | pattern |
|----|------|-----------------|----------|---------|
| `0x20` | `WIFI_APP_SCAN_AP` | none | none (async) | poll `0x50`, data pipe -> `spi_wifi_scan_record_t` (§5) |
| `0x2A` | `WIFI_APP_SCAN_AP_DETAIL` | none | none (async) | poll `0x50`, data pipe -> `spi_wifi_scan_record_ex_t` (§5) |
| `0x21` | `WIFI_APP_SCAN_CLIENT` | none | none (async) | poll `0x50`, data pipe -> `client_scanner_record_t` (§5) |
| `0x22` | `WIFI_APP_BEACON_SPAM` | optional SSID-list file `path` string (empty = random SSIDs) | `[session_id u32]` | session |
| `0x23` | `WIFI_APP_DEAUTHER` | `bssid[6]` + `client[6]` + `[type u8]` + optional `[channel u8]` (13 bytes min, 14 with channel) | `[session_id u32]` | session |
| `0x24` | `WIFI_APP_FLOOD` | `[type u8]`(`0`=auth,`1`=assoc,`2`=probe) + `bssid[6]` + optional `[channel u8]` (7 min, 8 with channel) | `[session_id u32]` | session |
| `0x25` | `WIFI_APP_SNIFFER` | optional `[type u8][channel u8][monitor u8]` (0 args = RAW, hop all channels) | `[session_id u32]` | session + stream (§4) |
| `0x26` | `WIFI_APP_EVIL_TWIN` | legacy `ssid` (1..32 bytes), or `[version u8][ssid_len u8][ssid][bssid 6 bytes][channel u8]` | `[session_id u32]` | session |
| `0x27` | `WIFI_APP_DEAUTH_DET` | none | `[session_id u32]` | session + stream |
| `0x28` | `WIFI_APP_PROBE_MON` | none | `[session_id u32]` | session; rows via data pipe -> `probe_monitor_record_t` (§5) |
| `0x29` | `WIFI_APP_SIGNAL_MON` | `bssid[6]` + `[target_channel u8]` (7 bytes) | `[session_id u32]` | session + stream |

`type` for deauth/sniffer frame kinds is the firmware's
`wifi_deauther_frame_type_t` / `wifi_sniffer_type_t`; `0` is the safe default.
For deauth, `WIFI_DEAUTHER_TYPE_AUTO` cycles through every concrete deauth
reason on successive packets, starting with `WIFI_DEAUTHER_TYPE_INVALID_AUTH`.

The Evil Twin versioned payload accepts the legacy form without `channel` for
compatibility. New clients should include the selected AP channel and send the
original selected BSSID. C5 derives the portal AP MAC by keeping the first five
bytes and subtracting one from the last byte (`…:49` → `…:48`); `00` becomes
`01` instead. This applies to native and Companion requests without changing
the payload. SSID-only requests retain the configured AP MAC. The C5
serves the portal on that channel and periodically sends broadcast deauth
frames for the selected BSSID while the portal session is active, nominally
every 100 ms. Deauth task creation/allocation failure rejects the portal start;
stop waits for the worker to retire before hotspot restoration. Channel-driver
errors stop the worker instead of retrying in a tight loop.

---

## 4. Sniffer control, deauth frames, targets

| op | name | request payload | response |
|----|------|-----------------|----------|
| `0x2B` | `WIFI_SNIFFER_SET_SNAPLEN` | `[snaplen u16]` | none |
| `0x2C` | `WIFI_SNIFFER_SET_VERBOSE` | `[verbose u8]` | none |
| `0x2D` | `WIFI_SNIFFER_SAVE_FLASH` | `filename` (<= 95 bytes) | none |
| `0x2E` | `WIFI_SNIFFER_SAVE_SD` | `filename` (<= 95 bytes) | none |
| `0x2F` | `WIFI_SNIFFER_FREE_BUFFER` | none | none |
| `0x30` | `WIFI_SNIFFER_STREAM_SD` | `[type u8][channel u8]` + `filename` | none |
| `0x31` | `WIFI_SNIFFER_CLEAR_PMKID` | none | none |
| `0x32` | `WIFI_SNIFFER_GET_PMKID_BSSID` | none | `bssid[6]` |
| `0x33` | `WIFI_SNIFFER_CLEAR_HANDSHAKE` | none | none |
| `0x34` | `WIFI_SNIFFER_GET_HANDSHAKE_BSSID` | none | `bssid[6]` |
| `0x35` | `WIFI_DEAUTH_STATUS` | none | `[running u8]` |
| `0x36` | `WIFI_DEAUTH_SEND_RAW` | raw 802.11 frame bytes | none |
| `0x37` | `WIFI_ASSOC_REQUEST` | `bssid[6]` + `[channel u8]` + `[ssid_len u8]` + `ssid[ssid_len]` | none |
| `0x38` | `WIFI_DEAUTH_SEND_FRAME` | `bssid[6]` + `[type u8]` + `[channel u8]` | none |
| `0x39` | `WIFI_DEAUTH_SEND_BROADCAST` | `bssid[6]` + `[type u8]` + `[channel u8]` | none |
| `0x3A` | `WIFI_TARGET_SCAN_START` | `bssid[6]` + `[channel u8]` | none; rows via data pipe -> `target_scanner_record_t` (§5) |
| `0x3B` | `WIFI_TARGET_SCAN_STATUS` | none | `[scanning u8][count u16]` |
| `0x3C` | `WIFI_TARGET_SAVE_FLASH` | none | none |
| `0x3D` | `WIFI_TARGET_SAVE_SD` | none | none |
| `0x3E` | `WIFI_TARGET_FREE` | none | none |
| `0x3F` | `WIFI_PROBE_SAVE_FLASH` | none | none |
| `0x40` | `WIFI_PROBE_SAVE_SD` | none | none |
| `0x45` | `WIFI_CLIENT_SAVE_FLASH` | none | none |
| `0x46` | `WIFI_CLIENT_SAVE_SD` | none | none |
| `0x47` | `WIFI_AP_SAVE_FLASH` | none | none |
| `0x48` | `WIFI_AP_SAVE_SD` | none | none |

### Sniffer stream records (`0x25`)

On SPI, a record contains `spi_stream_meta_t` `[session_id u32][seq u32]`
followed by a fragment. The P4 session layer strips that metadata before forwarding
the Host Link `STREAM`: its payload starts directly with `spi_wifi_sniffer_frame_t`:

```
[rssi i8][channel u8][total_len u16][frag_off u16][frag_len u8][flags u8][data frag_len]
```

A frame larger than one transfer is split into ordered fragments (same
`total_len`, advancing `frag_off`); `flags & 0x01` (`FRAG_MORE`) is set on every
fragment except the last. Reassemble by `frag_off` up to `total_len`, then build
your pcap/pcapng from the 802.11 `data` (use `rssi`/`channel` for the radiotap
header).

## Evil-twin portal template upload

| op | name | request payload | response |
|----|------|-----------------|----------|
| `0x41` | `WIFI_EVIL_TWIN_TEMPLATE` | `[ssid_len u8]` + `ssid[ssid_len]` + `[template_len u8]` + `template_path[template_len]` | none |
| `0x42` | `WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT` | none | `[count u8]` temporary submissions in C5 PSRAM |
| `0x43` | `WIFI_EVIL_TWIN_GET_SUBMISSION` | `[index u8][offset u16]` | `[total_len u16][chunk_len u8][chunk bytes]` |
| `0x44` | `WIFI_EVIL_TWIN_RESET_SUBMISSIONS` | none | none |
| `0xA0` | `WIFI_EVIL_TWIN_TMPL_BEGIN` | `[total_size u16]` or `[total_size u16][slot u8]` (`0` = login/index, `1` = thank-you; max `65535` bytes) | none |
| `0xA1` | `WIFI_EVIL_TWIN_TMPL_CHUNK` | raw HTML chunk bytes appended to the slot selected by the last `TMPL_BEGIN` | none |
| `0xA2` | `WIFI_EVIL_TWIN_TMPL_CLEAR` | optional `[slot u8]` (`0` = login/index, `1` = thank-you, `2`/omitted = both) | none |

To push a custom portal from the app: call `TMPL_CLEAR` (optional, resets to
C5 flash defaults), then `TMPL_BEGIN` with the total size and optional slot
(`0` for the password/login page, `1` for the thank-you page), then a sequence
of `TMPL_CHUNK` frames whose bytes concatenate to that size, then start the
attack with `WIFI_APP_EVIL_TWIN` (`0x26`). Omitting `slot` in `TMPL_BEGIN`
defaults to `0` for backwards compatibility. Uploaded templates live in C5
PSRAM and are freed on `TMPL_CLEAR` or when the portal stops. C5 validates the
complete upload as strict RFC 3629 UTF-8 without embedded NUL bytes before
making the slot available; an invalid final upload is rejected and the slot is
discarded.

Custom templates on the P4 microSD go under
`/sdcard/wifi/captive_portal/templates/<template>/`. Each template must contain
a non-empty strict UTF-8 (RFC 3629) `index.html` (<= 64 KiB, no NUL bytes); a
valid `thank_you.html` in the same folder is optional. The picker lists the
alphabetically sorted folder name, not the individual files. Hidden/path-like
folders and invalid files are ignored. The P4 catalog retains up to 1024
alphabetically first valid folders in PSRAM and exposes truncation/skipped counts
to the native paginated picker. Folder names may use up to 127 UTF-8 bytes (the
UI ellipsizes long display labels). Only the login and thank-you pages are
customizable; the embedded default login still submits a field named
`password`, but custom pages may submit any number of named controls. The C5
HTTP server always serves HTML with `Content-Type: text/html; charset=utf-8`,
decodes all named fields from `application/x-www-form-urlencoded` `POST /submit`
(including `+` and `%XX` UTF-8 escapes), and stores their values as strings in
the JSON object. It exposes the temporary `GET /subs` JSON endpoint
(`application/json; charset=utf-8`, loopback-only, RAM-only on C5). P4 persists
each JSON object by appending it to
`/sdcard/wifi/loot/captive_portal/subs.json`.

Example custom form:

```html
<form action="/submit" method="post" accept-charset="UTF-8">
  <input name="first_name" type="text">
  <input name="birth_date" type="date">
  <input name="password" type="password">
  <button type="submit">Enviar</button>
</form>
```

The submitted values are stored as one JSON object, for example
`{"first_name":"Ana","birth_date":"1990-01-01","password":"exemplo"}`;
subsequent submissions are appended to the array in `subs.json`.

While the embedded WebUI owns the Highboy AP, `0x26`, `0x41` and `0xA0`–`0xA2`
return `BUSY` because starting a captive portal replaces that AP.

---

## Native P4 scanner adapter (`0x70`–`0x73`)

These authenticated Wi-Fi-category operations run the P4 `Service/port_scanner`
workflow rather than the legacy C5 result-limited scan below. P4 retains ownership
until the native worker stops; Companion disconnect requests cancellation and the
operation participates in the session retirement barrier. It never stops a scan
that this adapter did not start. The worker retains its existing PSRAM bounds,
Wi-Fi/no-sleep leases, two-phase ping discovery, TCP/UDP semantics and SD archive.

- `0x70` start: `[target_mode][port_mode][protocol][ping bool][target_len][ports_len]`
  followed by target and ports UTF-8 bytes without NUL. Modes match the native enums:
  target Gateway/Host/Local/Range/CIDR (0–4), ports Common/Custom/All (0–2),
  protocol TCP/UDP/Both (0–2). Target is at most 47 bytes and ports at most 191.
  Native validation handles actual IP/range/CIDR/port syntax. Start does not imply
  completed connectivity, storage or scanning; poll status for asynchronous errors.
- `0x71` stop: empty, idempotent cancellation of the owned scan. Acceptance does
  not mean the worker has stopped.
- `0x72` status: empty request, 171-byte response. Offsets: version=1 (0), native
  state (1), flags (2: busy/probing/ping/discovery-complete/owned bits 0–4), active
  protocol (3), probe count (4), stored u16 (5), error i32 (7), storage error i32
  (11), eleven u32 counters (15), current IP char[16] (59), archive path char[96]
  (75). Counters: hosts probed/done/total/skipped/responded, ports done/total,
  confirmed open/uncertain/filtered, saved. Integers are little endian.
- `0x73` results: `[offset u16]`, response `[total u16][offset u16][count u8]` and
  up to four 84-byte records: IP char[16], port u16, protocol u8, status u8,
  banner char[64]. Protocol is TCP/UDP (0/1), status OPEN/OPEN|FILTERED/FILTERED
  (0/1/2). Strings are zero-padded; native buffer padding is not exposed.

The result window is the most recent 128 rows, independent of the full SD archive.
Each row is a synchronized copy; a page can shift as new rows arrive during a
scan, so this is a live preview, not an archival cursor. The archive retains partial
results after cancellation. The browser scanner dialog exposes these target/port/protocol choices, ping-first,
phase/host/port counters, four-row result pages, follow-latest and the archive path.
Opening it starts no scan. A running Wi-Fi survey must finish its pass first.
Stop retains partial results on screen; Configure another scan returns to setup.
Close/Escape waits for confirmed worker retirement; failed stop stays retryable.
Transport loss closes the browser view and P4 retires its owned scan independently.

Host fixtures cover malformed input, owner-gated cancellation, pending stop,
bounded records and lost acknowledgement. Dialog tests cover closing during
pending start, partial UDP results, untrusted banners rendered as text and failed
stop/disconnection. The archive adapter and browser dialog below are implemented; visual/hardware
validation remains pending. The live preview is not a replacement for the complete archive.

## 5. Port scanner (`0x49`-`0x4D`)

The scan runs on the async runner (non-blocking): the command returns `OK`
immediately (or `BUSY`), you poll `SCAN_STATUS` (`0x50`) until `0`, then pull the
results from the data pipe as `spi_port_scan_result_t` (§6). Result count is
capped at **32**; port lists at **64** entries. Requested `max_results` of `0` or
`> 32` is clamped to 32.

| op | name | request payload |
|----|------|-----------------|
| `0x49` | `WIFI_PORT_SCAN_TARGET_RANGE` | `spi_port_scan_range_req_t` (§6) |
| `0x4A` | `WIFI_PORT_SCAN_TARGET_LIST` | `ip[16]` + `[max_results u16][count u16]` + `ports[u16 * count]` |
| `0x4B` | `WIFI_PORT_SCAN_NETWORK` | **range:** `spi_port_scan_network_req_t` (§6). **list:** `start_ip[16]` + `end_ip[16]` + `[max_results u16][count u16]` + `ports[u16 * count]` |
| `0x4C` | `WIFI_PORT_SCAN_CIDR` | **range:** `spi_port_scan_cidr_req_t` (§6). **list:** `base_ip[16]` + `[cidr u8]` + `[max_results u16][count u16]` + `ports[u16 * count]` |
| `0x4D` | `WIFI_PORT_SCAN_STOP` | none (best-effort abort at the next port boundary) |

For `0x4B`/`0x4C` the range vs list variant is chosen by **payload length**: a
payload exactly the size of the range struct (`spi_port_scan_network_req_t` = 40
bytes, `spi_port_scan_cidr_req_t` = 24 bytes) is the range form; any other length
is the packed list form. Avoid sending a network **list** with exactly 2 ports
(that lands on 40 bytes and is read as a range); pad it or use the range form.

Port scanning needs the device joined to a network (STA connected) so it has a
route to the targets. IP range span is capped at 256 hosts per network scan.

---

## Hotspot status

`WIFI_AP_STATUS` (`0x65`) takes no payload and returns 38 bytes:
`[version=1 u8][ssid_length u8][configured_channel u8][authmode u8]`
`[max_clients u8][hidden u8][ssid bytes[32]]`. SSID length is bounded at 32;
the unused suffix is zero-filled. Auth mode uses the same ESP-IDF values as the
survey. The password is never included. This reads the current C5 AP configuration,
not a cached browser preset; the configured channel is not a spectrum measurement.

The adapter allocates its SDK configuration snapshot in PSRAM and releases it
before returning. Allocation/driver failures return ERROR instead of fabricated
settings. WebUI shows these values with the existing AP IPv4/MAC information.
`WIFI_GET_AP_CLIENT_COUNT` (`0x66`) returns the current station count for the
active AP as one byte; failures return ERROR rather than a fabricated count.
It does not restart Wi-Fi. Changes to AP credentials, enabled state or address
remain blocked while the WebUI owns the AP because the native save path stops
and restarts the shared radio. A deferred, acknowledged apply workflow remains
necessary for remote editing.

`WIFI_GET_AP_CLIENTS` (`0x67`) returns up to eight current AP stations. Each
`spi_wifi_ap_client_t` is packed as `mac[6]` followed by signed RSSI in dBm.
The first byte is the number of records; the response contains no password or
other station payload. It does not restart Wi-Fi.

`tools/host_link/test_hotspot_status.py` exercises the actual C adapter with
ASan/UBSan, including full-length SSIDs, credential exclusion, output bounds and
allocation/SDK failures. Browser tests check the version, lengths and field mapping.
Hardware readback remains unverified.

## 6. Struct layouts

```c
// SPI_ID_WIFI_SAVE_AP_CONFIG request
typedef struct {
  char ssid[32];
  char password[64];
  uint8_t max_conn;
  char ip_addr[16];
  uint8_t enabled;
} spi_wifi_ap_config_t;                 // packed, 114 bytes

// SPI_ID_WIFI_GET_IP_INFO response
typedef struct {
  uint8_t interface;   // 0 = STA, 1 = AP
  uint8_t mac[6];
  uint32_t ip;         // network byte order (as stored by lwIP)
  uint32_t netmask;
  uint32_t gw;
} spi_wifi_ip_info_t;                    // packed, 15 bytes

// APP_SCAN_AP data-pipe record
typedef struct {
  uint8_t bssid[6];
  int8_t rssi;
  uint8_t channel;
  uint8_t authmode;    // wifi_auth_mode_t (0=open, 3=wpa2, 6=wpa3, ...)
  uint8_t ssid[33];    // NUL-terminated, sanitized ASCII ('' = hidden)
} spi_wifi_scan_record_t;                // packed, 43 bytes

// APP_SCAN_AP_DETAIL data-pipe record (superset of spi_wifi_scan_record_t)
typedef struct {
  uint8_t bssid[6];
  int8_t rssi;
  uint8_t channel;         // primary channel
  uint8_t second;          // wifi_second_chan_t (0 none, 1 above, 2 below)
  uint8_t authmode;        // wifi_auth_mode_t
  uint8_t pairwise_cipher; // wifi_cipher_type_t
  uint8_t group_cipher;    // wifi_cipher_type_t
  uint8_t phy;             // bit0 11b, 1 11g, 2 11n, 3 11ax, 4 LR, 5 WPS
  uint8_t country[3];      // country code (cc), NUL-padded
  uint8_t ssid[33];        // NUL-terminated, sanitized ASCII ('' = hidden)
} spi_wifi_scan_record_ex_t;             // packed, 49 bytes

// APP_SCAN_CLIENT data-pipe record
typedef struct {
  uint8_t bssid[6];
  uint8_t client_mac[6];
  int8_t rssi;
  uint8_t channel;
} client_scanner_record_t;               // 14 bytes

// APP_PROBE_MON data-pipe record
typedef struct {
  uint8_t mac[6];
  int8_t rssi;
  char ssid[33];
  uint32_t last_seen_timestamp;
} probe_monitor_record_t;

// TARGET_SCAN data-pipe record
typedef struct {
  uint8_t client_mac[6];
  int8_t rssi;
} target_scanner_record_t;               // 7 bytes

// Port scan requests
typedef struct {
  char ip[16];
  uint16_t start_port;
  uint16_t end_port;
  uint16_t max_results;
  uint8_t reserved[2];
} spi_port_scan_range_req_t;             // packed, 24 bytes

typedef struct {
  char start_ip[16];
  char end_ip[16];
  uint16_t start_port;
  uint16_t end_port;
  uint16_t max_results;
  uint8_t scan_type;   // 0 = port range
  uint8_t reserved;
} spi_port_scan_network_req_t;           // packed, 40 bytes

typedef struct {
  char base_ip[16];
  uint8_t cidr;
  uint8_t scan_type;   // 0 = port range
  uint16_t start_port;
  uint16_t end_port;
  uint16_t max_results;
} spi_port_scan_cidr_req_t;              // packed, 24 bytes

// Port scan data-pipe record
typedef struct {
  char ip_str[16];
  uint16_t port;
  uint8_t protocol;    // 0 = TCP, 1 = UDP
  uint8_t status;      // 0 = OPEN, 1 = OPEN_FILTERED
  char banner[64];
} spi_port_scan_result_t;                // packed, 84 bytes
```

---

## 7. Worked examples

Frames below show only the `BODY` (`[type][cat][op][payload]`); wrap each in the
envelope + MAC per [`app-guide.md`](./app-guide.md) §2, §5.

**AP scan, then read results**
```
CMD  01 20                        # WIFI_APP_SCAN_AP, no args -> RESP status OK
CMD  01 50                        # WIFI_SCAN_STATUS -> RESP [OK][busy]; repeat until busy==0
CMD  00 05  FF FF                 # SYSTEM_DATA index 0xFFFF -> RESP [OK][count u16]
CMD  00 05  00 00                 # SYSTEM_DATA index 0 -> RESP [OK][spi_wifi_scan_record_t]
...                               # indices 1..count-1
```

**Get station MAC / IP**
```
CMD  01 4E                        # WIFI_GET_MAC (STA) -> RESP [OK][mac 6]
CMD  01 4F  00                    # WIFI_GET_IP_INFO iface=STA -> RESP [OK][spi_wifi_ip_info_t]
```

**Port scan 192.168.1.1, ports 1..1024**
```
# spi_port_scan_range_req_t: ip="192.168.1.1"\0.. , start=1, end=1024, max=32, rsv=0
CMD  01 49  <24-byte spi_port_scan_range_req_t>   -> RESP status OK (async)
CMD  01 50                        # poll until busy==0
CMD  00 05  FF FF                 # count
CMD  00 05  <i>                   # each spi_port_scan_result_t
```

**Sniffer session**
```
CMD  01 25  04 00 00              # RAW, hop all, monitor off -> RESP [OK][session_id u32]
<- STREAM 01 25 [sniffer fragment] ...        # pushed
CMD  FF F0  <session_id u32><last_acked_seq u32>    # heartbeat every ~2 s
CMD  FF F2  <session_id u32>                         # SESSION_STOP to end
```

---

## 8. Implementation status

All commands in this document are handled end-to-end on the current firmware
(P4 relay -> C5 dispatcher). The port scanner (`0x49`-`0x4D`), `WIFI_GET_MAC`
(`0x4E`) and `WIFI_GET_IP_INFO` (`0x4F`) were the last to be wired and are now
non-blocking. Verify against `spi_protocol.h` and the C5
`Service/spi_bridge/wifi_dispatcher.c` if in doubt - those are authoritative.


## Saved credential names

`WIFI_SAVED_LIST` (`category 0x01`, op `0x62`) accepts a little-endian `offset u16`.
Its inline response data is `[more u8][count u8][ssid char[33] × count]`, at most
six rows (200 bytes). SSIDs are NUL-terminated; passwords are never returned.
The offset counts valid, nonempty SSIDs of at most 32 bytes. Missing/empty storage
returns an empty page. Read, parse or allocation failures return ERROR, not an
empty successful list. The browser modal pauses further survey polling until closed.

The C5 reads at most 32 KiB into explicitly allocated PSRAM. It validates the shallow
array/object/scalar structure before parsing one object at a time, at most 1 KiB
per object. Only bounded cJSON metadata for that object uses the existing allocator;
the whole credential tree is never built in internal RAM. Malformed or oversized
files are not rewritten. A concurrent saved-network change can invalidate a page;
Refresh restarts pagination. Listing is read-only. Deletion uses the deferred credential writer as described below.

`WIFI_SAVED_FORGET` (op `0x63`) accepts 1–32 SSID bytes without a terminator and
returns a nonzero little-endian ticket `u32`. It queues deletion behind previous
credential saves; acceptance is not persistence confirmation. Only one deletion
may be pending. Queue saturation/start failure returns ERROR without accepting work.
`WIFI_SAVED_FORGET_STATUS` (op `0x64`) accepts that ticket and returns
`[pending u8][result i32]`; inspect result only after pending becomes zero. A ticket
superseded by a newer request returns NOT_FOUND. A missing name is an idempotent
success; duplicate matching entries are all removed. Other records and credentials
are retained. Malformed input storage is not rewritten; write failure is reported.

WebUI asks for confirmation, polls completion and refreshes names only after
success. A polling timeout does not reissue deletion. Closing the modal does not
cancel accepted persistent work. Forgetting stored credentials does not disconnect
the current station, erase its live driver configuration or change the hotspot.
A later successful connection can save the network again, including a connection
that completes after deletion was queued. The guarantee is FIFO ordering with
saves already accepted by the credential writer, not suppression of future saves.

### Saved archive transport (`0x74`–`0x76`)

The P4 delegates to the native asynchronous `port_scanner_browse` worker. It does
not load an entire CSV or start a radio. Requests use a 34-byte header followed
by up to 95 path bytes without a terminator: kind u8 (networks=0, hosts=1,
ports=2, records=3, delete=4), previous u8, page u32 at offset 2, cursor u32 at 6,
host first-record u32 at 10, host count u32 at 14 and NUL-terminated host IP[16]
at 18. Networks requires an empty path; other kinds require a path. Native storage
validation restricts archive names and locations.

`0x74` accepts that request; `0x75` takes no payload and returns a versioned
26-byte page header: version=1, kind, busy, partial, has-next, count (one byte
each), error i32 at 6, page u32 at 10, total u32 at 14, cursor u32 at 18 and
next-cursor u32 at 22. All integers are little-endian. At most eight rows follow:

- Networks: filename[48] and label[48].
- Hosts: IP[16], first-record u32 and count u32.
- Ports/records: IP[16], port u16, protocol u8, state u8 and banner[64].

Strings are NUL-terminated and zero-padded. Busy/error/delete pages carry no rows.
The response snapshot is explicitly allocated in PSRAM and freed after packing;
allocation failure is returned without consuming internal RAM as fallback.
`0x76` requests cancellation and returns one byte: 1 while the owned worker is
retiring, 0 after it stops. Companion cleanup includes this retirement barrier.
Closing an unowned archive does not cancel another reader.

`port_archive.mjs` bounds requests and responses and serializes requests/cleanup.
It never automatically retries a deletion after a lost acknowledgement. Close
waits for an outstanding command and can be retried after transport errors.
`tools/host_link/test_port_archive.py` exercises the production C adapter with
host stubs, including allocation failure, row padding and owned cancellation.
`tests/port_archive.test.mjs` checks malformed pages, pending requests and cleanup
retry. These are host tests; hardware and visual validation remain pending.

Wi-Fi → Saved scans opens `port_archive_dialog.mjs`: network/interval → hosts →
ports, with native cursors, eight-row pages, partial-file notice and confirmed
deletion. Back preserves the parent page; closing cancels pending reads and waits
for cleanup. Stored banners and labels are rendered as text, never HTML.
`tests/port_archive_dialog.test.mjs` covers navigation, deletion confirmation,
pending-open close, cleanup failures and disconnect.

### Deferred hotspot preferences (`0x77`–`0x79`)

These authenticated operations execute on P4 and persist the master preset,
which config-sync sends to C5 after restart. They do not reconfigure the active
AP, restart Wi-Fi or expose saved passwords. The WebUI Wi-Fi category provides
Hotspot preferences separately from the live AP identity/status.

`GET 0x77` takes no payload and returns 53 bytes: version=1, SSID length,
maximum clients, has-password, saved Wi-Fi enabled (five u8 fields); NUL-terminated
IPv4[16] at offset 5 and SSID[32] at offset 21. This is the saved preset, not a
claim about current AP identity. No AP/client password is returned.

`SAVE 0x78` takes five u8 fields (password mode, maximum clients, SSID length,
password length, IP length), followed by SSID, password and IP bytes without
terminators. Password mode 0 keeps the saved value; 1 replaces it with 8–63 bytes;
2 makes the network open. Modes 0/2 require zero password bytes. SSID is 1–32
bytes, clients 1–8; IP is an IPv4 string of at most 15 bytes, or empty to retain
it. Existing uplink credentials and saved Wi-Fi enabled state are preserved.
The response is a nonzero u32 ticket; it confirms acceptance, not persistence.

`STATUS 0x79` takes the ticket and returns pending u8, applied u8 (always 0 for
a deferred save), result i32 LE. Inspect the result only after pending becomes
zero. Superseded tickets return NOT_FOUND. The browser does not retry a save
on transport failure or polling timeout. Closing stops polling without cancelling
an accepted write. Successful saves explicitly request a restart before use.

Host tests cover wire bounds, credentials retained/removed/replaced, failures and
stale tickets. Browser tests cover byte limits, pending persistence and closing
during a save. Physical AP reconnection and visual validation remain pending.

### WebUI capture channel preservation

`APP_SNIFFER` accepts a fifth byte `preserve_channel` (0/1). When it is 1,
channel must be 0 and band must be dual (0); these are placeholders, not a request
to hop or switch bands. Capture observes the current AP/STA channel and neither
start nor stop retunes it. While the embedded WebUI owns its AP, ordinary sniffer
starts return BUSY, so older clients cannot accidentally retune that connection.
The existing session/stream and heartbeat contracts remain unchanged. The browser Packet monitor starts RAW + monitor mode with this flag and polls
`SYSTEM_DATA` index `0xEEEE` after each successful session heartbeat. It displays
packet/type/band/AP counters, last channel and RSSI. Selecting browser PCAP recording
sets monitor mode to 0, enabling fragments while retaining the same channel policy.
The browser reconstructs complete frames (maximum 2346 bytes) and exports PCAP with
radiotap channel, RSSI and FCS metadata. Timestamps are browser receipt times because
the transport does not carry radio timestamps. The buffer is bounded to 8 MiB and
32,768 records, after which capture stop is requested. Gaps, invalid lengths and
changed fragment metadata discard the partial frame. No per-frame identifier is
available, so this remains a best-effort capture and does not guarantee losslessness.
Start/stop/status queries are serialized. Disconnect drains pending requests and
retains complete records in the open dialog for download without sending offline
commands. Closing the dialog releases the browser capture. Native recording to the microSD uses the separate commands below; browser export
does not substitute for that feature.
This contract does not promise all-channel monitoring alongside an uninterrupted AP.

The P4 stream proxy validates the documented control payloads: heartbeat is eight
bytes (session ID and last sequence), stop is four bytes (session ID). A stale
nonzero ID cannot refresh or stop the current capture. Stop with zero ID is the
explicit recovery path after losing the start acknowledgement, scoped to the
current Companion stream. The liveness watchdog must be allocated before any C5
start request; allocation failure leaves the radio untouched. Host fault-injection
tests exercise these guards and retry behavior.

The Companion idle gate includes the Host Link stream proxy. It stays active while
local session teardown is in flight, even after its session ID has been cleared,
so a handoff cannot treat the pending cleanup as idle. This is local retirement,
not proof that a failed C5 STOP reached the radio; the existing C5 session watchdog
remains the fallback when that transport fails.

### Native capture to microSD

P4-local Wi-Fi operations `0xB0` START (optional filter u8, returns nonzero u32 ticket),
`0xB1` STATUS (u32 ticket) and `0xB2` STOP (u32 ticket, or empty for lost-START
recovery) use the native PCAP writer. Filters are 0 RAW (also the empty-payload
default), 1 beacons, 2 probes, 3 EAPOL and 4 PMKID. Values outside this list
are rejected before starting a worker. EAPOL/PMKID preserve native per-AP files
and report their capture directory and aggregate written bytes. Both protocol headers reserve these IDs.
The current AP/STA channel is preserved. It does not buffer packets in the browser.
A PSRAM-stack worker opens the capture, monitors its status, and closes it on Stop
or Companion teardown. It remains active through closing. A browser-stream capture
and native SD capture cannot run concurrently through this adapter.

STATUS and STOP return 273 bytes: ticket u32, state u8, error i32, bytes u64,
then a NUL-terminated 256-byte path. Integers are little-endian. States: 0 idle,
1 starting, 2 recording, 3 closing, 4 done, 5 error. STOP requests cancellation;
clients must poll until the terminal state before claiming save completion.
The snapshot retains the path and byte count after close, and reports write,
flush and close errors. No file is claimed as saved when cancelled before opening.

WebUI → Wi-Fi → Capture to microSD exposes start, size/path, stop-and-save and
close. After recording has retired, Browse saved captures opens the shared
file manager at the returned file parent or per-AP directory; it does not guess
a filename from the truncated recent-file display. The action is disabled while
start/stop or capture remains unresolved. Closing during START waits for its acknowledgement then cancels; transport
loss drains the outstanding request without issuing offline commands, while the
Companion retirement path cancels the native worker. Host fault-injection and
browser lifecycle tests cover these cases; hardware throughput and visual checks
remain pending. Passive EAPOL/PMKID capture also queries the existing read-only
monitor statistics while recording: channel, total packets, observed EAPOL pair
and PMKID flags. Observation failures are shown separately and do not stop the
SD writer or disable Stop. Results are retained when recording ends, cleared on
a new run and discarded after disconnect. These flags do not establish that a
credential capture is usable. The richer native hopping/active handshake workflow
remains separate parity work; this mode preserves the WebUI AP channel.

`0xB3` DETAILS takes the same u32 capture ticket and is available for EAPOL/PMKID.
It returns a cached native snapshot: ticket u32, count u8 (0–8), then five u32
counters (saved frames, pending, queue peak, dropped, discarded). Each 75-byte
entry contains BSSID[6], has-SSID u8, frames u32 and filename[64] NUL-terminated.
Only the populated entries are returned, for a total of `25 + count * 75` bytes.
The worker refreshes the bounded snapshot while recording and after closing;
request dispatch does not wait for a file write to produce these details. The
bulk cached snapshot lives in P4 PSRAM. The browser renders filenames as literal
text and labels the eight-entry recent window; it is not a complete archive list.
Detail-query errors leave Stop available and do not discard the main file status.
The BSSID in each entry identifies that saved AP file; it does not identify the
AP of the observed EAPOL pair or PMKID. Exact observation BSSIDs shown by the
native handshake screen are not part of this response. While recording, the
browser queries the existing read-only `0x34` (EAPOL pair) and `0x32` (PMKID)
commands only when the corresponding monitor flag is set. Queries are sequential
and stop scheduling when Stop or disconnect is requested; the native SD writer
is unchanged. Each reply must be a six-byte nonzero unicast address. Query errors
show “Address unavailable” without losing capture status or disabling Stop.
The final observations remain visible after stopping and reset on a new run.
If Stop is requested before an address read, the row says “Observed · address
not queried”, not “Not observed”. A failed monitor query marks both observation
rows unavailable. The capture dialog has one scrolling surface and a compact
sticky two-column action area; long paths, filenames and errors wrap within the
panel. The 320 px synthetic browser review covered a valid EAPOL address, a
PMKID read timeout, a saved filename and closing while recording. It is not
physical capture acceptance.
The browser must not infer these addresses from file order or use observation
flags as proof of a usable capture.
