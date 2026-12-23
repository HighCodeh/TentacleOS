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

# Host Link Protocol - Companion App ↔ TentacleOS

**Status: frame envelope v1, PSK/X25519 handshake v2 (firmware-owned).**
The **firmware is the source of truth** for the wire protocol; the desktop/web
companion app only follows it. This document is the agreed contract - the
`[FW]` decisions from the original proposal are resolved below. A few hardware
identifiers (USB VID/PID, BLE UUIDs) are marked **TBD** and assigned during
implementation; they don't affect the protocol shape.

Related docs:
- Authentication / vault contract (`0x16`): [authenticator](../authenticator/README.md#companion-wire-contract-category-0x16)
- Regional clock / NTP contract (`0x17`): [system time](../sys_time/README.md#shared-time-protocol-0x17)
- [`README.md`](./README.md) - unified host-link overview
- [`../spi_bridge/README.md`](../spi_bridge/README.md) - P4 ↔ C5 architecture overview
- `firmware_*/components/Service/spi_bridge/README.md` - command reference, session lifecycle, stream transport
- `firmware_*/components/Service/spi_bridge/spi_protocol.h` - shared command table (`spi_id_t`)

---

## 1. Goal

Let the companion app drive the device over **USB and BLE** using the **same
command set the firmware speaks internally** (`spi_id_t` = `Category`+`Op`). We
do not invent a parallel command protocol - the app reuses the existing
commands, stream format, and session lifecycle. The host link only adds what an
external, untrusted connection needs that the internal SPI trace does not:
framing, authentication, push delivery, file transfer, and log/console access.

---

## 2. Architecture - Model A (P4 is the single hub) - CONFIRMED

```
                USB  ┌─────────────┐  SPI (existing bridge)  ┌─────────────┐
 Companion app ─────►│  ESP32-P4   │◄───────────────────────►│  ESP32-C5   │
 (desktop / web)     │  brain/OS   │                         │   radios    │
                BLE  │  SD · USB   │                         │ WiFi·BT·LoRa│
        ┌────────────│  SPI master │                         │  SPI slave  │
        │   (relay)  └─────────────┘                         └─────────────┘
        │                   ▲
        └───────────────────┘  BLE terminates on the C5 (it owns the radio);
                               the C5 RELAYS framed host bytes to the P4.
```

- **USB** terminates on the **P4** (P4 owns USB).
- **BLE** terminates on the **C5** (C5 owns the BLE radio); the C5 is a
  **transparent byte relay** that ferries companion frames to/from the P4 over
  the existing SPI bridge.
- **The P4 is the one brain:** it terminates the security envelope, dispatches
  commands (locally or to the C5 over SPI, exactly as today), owns SD storage
  and device state. Identical behavior on both transports; one place for crypto.

**C5 ⇄ P4 relay mechanism:** reuses the **proven Meshtastic/MeshCore phone-bridge
pattern** (BLE-on-C5 → SPI → P4 already ships today). Two SPI ops carry opaque
host bytes: `SPI_ID_HOST_RX` (C5→P4, inbound from app; C5 buffers, raises IRQ,
P4 pulls via the stream path) and `SPI_ID_HOST_TX` (P4→C5, outbound to app; C5
notifies over BLE). Host frames larger than one SPI frame are chunked by the
firmware. The C5 never parses companion payloads - it only moves bytes; **all
crypto/auth is on the P4.** The app never sees this internal hop.

---

## 3. Transports

### 3.1 USB - CDC-ACM (dedicated)
- The P4 exposes **Highboy Companion** on native USB. The developer console
  has a separate serial connection. DTR requests ownership of the CDC session.
- For [USB discovery](./app-guide.md#11-usb-cdc-acm) use VID `0xCAFE` and
  PID `0x4004`, `0x4001`, `0x4002` or `0x4006`. Exclude Storage (`0x4005`).
- Authenticated requests carry `CMD` and replies carry `RESP`, `STREAM` or `LOG`.

### 3.2 BLE - GATT companion service (on the C5)
- A GATT service with a **write** characteristic (app→device) and a **notify**
  characteristic (device→app). Frames larger than the MTU span multiple
  notifications and are reassembled by `LEN`.
- Match the [Companion service UUID](./app-guide.md#12-ble-gatt) in the
  scan response. The advertised name is `Tentacle-XXXX`. Enable notifications
  before starting [pairing v2](./pairing.md).

### WebUI relay on the C5

The local browser uses HTTP polling with the same authenticated frame envelope.
The HTTP API, expiry and bounded memory policy are described in the
[Host Link overview](README.md#browser-companion).
P4/C5 share these additional `SPI_CAT_HOST` operations:

| Op | Request | Response |
|---|---|---|
| `0xA5` WEB_START | empty | status |
| `0xA6` WEB_STOP | empty | status |
| `0xA7` WEB_STATUS | session u32, authenticated u8 | session u32, running u8, connected u8, authenticated u8, reserved u8, address char[16] |
| `0xA8` WEB_TX | session u32, offset u16, total u16, frame bytes | status |
| `0xA9` WEB_RX | session u32 | empty or session u32, offset u16, total u16, ingress bytes |

All fields are packed and little-endian. Session IDs change on browser open;
stale TX/RX requests cannot move bytes into another connection. TX reassembly
accepts contiguous offsets only and is bounded to 4096 bytes. RX splits each
HTTP input (maximum 512 bytes) into SPI payloads. P4 keeps the existing Host Link
stream parser, so an HTTP input need not align with a complete frame. The C5
never parses or authenticates the Host Link payload.

### 3.3 Single companion session
Only **one** companion connection is active at a time. While one app is
connected (and authenticated), the device **rejects** a second connection on
either transport.

---

## 4. What we REUSE from the SPI bridge (unchanged)

- **Command identity:** `Category` + `Op` → `spi_id_t` (`SPI_CMD(cat, op)`). Same
  IDs as `spi_protocol.h`.
- **Message types:** `CMD 0x01`, `RESP 0x02`, `STREAM 0x03` (host link adds `LOG`).
- **Response status:** `RESP` payload byte 0 = `spi_status_t` (`OK 0`, `BUSY 1`,
  `ERROR 2`, `UNSUPPORTED 3`, `INVALID_ARG 4`).
- **Stream record layout:** `[u16 batch_len]` then records `[u16 op][u8 len][payload]`,
  payload carrying `spi_stream_meta_t { session_id, seq }` + op data.
- **Generic data pipe** for list results: `SPI_ID_SYSTEM_DATA` (`0xFFFF` count,
  `0..N-1` item, `0xEEEE` stats, `0xDDDD` deauth counter).
- **Session lifecycle:** random 32-bit `session_id`, heartbeat (2 s) + watchdog
  (5 s) → `SPI_ID_SESSION_LOST`, backpressure window (64), `SPI_ID_SESSION_STOP`.
- **Version check:** `SPI_ID_SYSTEM_VERSION`.

**NOT reused:** SPI physical artifacts - fixed 264 B / 2048 B frames, 4-byte DMA
alignment, master-poll. The host link uses variable length-prefixed frames and
**push** delivery.

---

## 5. Host frame format (the envelope)

Every byte on the USB/BLE link is one host frame. **Little-endian.**

| Offset | Size | Field | Notes |
|-------:|-----:|-------|-------|
| 0 | 2 | `MAGIC` | `0x48 0x42` ("HB") - frame sync / resync anchor |
| 2 | 1 | `VER` | host-link protocol version (separate from firmware version) |
| 3 | 1 | `FLAGS` | bit0 = authenticated; rest reserved |
| 4 | 4 | `COUNTER` | u32, per-direction monotonic - replay protection |
| 8 | 2 | `LEN` | u16, length of `BODY` |
| 10 | `LEN` | `BODY` | see below |
| 10+LEN | 16 | `MAC` | HMAC-SHA256(`K_dir`, bytes `[2 .. 10+LEN)`) truncated to 128 bits |

`MAC` is **fixed 16 B**. The P4 **verifies the MAC and checks the counter before
parsing `BODY`**; on failure it drops the frame and logs a security event. The
P4 has hardware SHA acceleration, so per-frame HMAC is cheap even on pcap streams.

```
BODY = | type (1B) | category (1B) | op (1B) | payload (...) |
  CMD    (0x01)  payload = command args
  RESP   (0x02)  payload = [status u8][data...]
  STREAM (0x03)  payload = [u16 batch_len][record]...  (record = [u16 op][u8 len][meta+data])
  LOG    (0x04)  payload = [source u8][level u8][utf-8 text]   (see §7)
```

Pre-auth handshake frames (`HELLO` / `HELLO_ACK`, §6) travel with
`FLAGS.authenticated = 0` and are the only frames accepted before keys exist.

**Reassembly:** sync on `MAGIC`, read the 10-byte header for `LEN`, accumulate
`LEN + 16` more bytes.

---

## 6. Authentication and ephemeral key confirmation

The legacy HELLO format is superseded by **handshake v2**. The frame
header remains version 1. Fresh X25519 keys, PSK-authenticated transcript proofs,
and HKDF direction keys are required for every connection. The PSK is the only
user credential; no PIN, physical OK or pairing window is required.
HELLO/ACK remain unauthenticated envelopes; signed FINISH and READY complete the
exchange. Only then are commands and application output authorized.

The complete fixed-size payloads, proof/derivation labels, counter rules,
handshake expiry and limits are in [pairing.md](pairing.md). Legacy HELLO
payloads are rejected, and the updated CLI and file-transfer tool implement v2.
The command categories and P4/C5 relay framing remain unchanged.

---

## 7. Logs & console (two separate consoles)

Both chips emit their own `ESP_LOGx`. Each tees its output via
`esp_log_set_vprintf` (without losing the local dev console). The P4 forwards
both streams to the app as `LOG` frames tagged with a **`source`** byte so the
app can render **two consoles** (P4 / C5):

```
LOG payload = [source u8: 0=P4, 1=C5][level u8: E=0,W=1,I=2,D=3,V=4][utf-8 text]
```

LOG text is a UTF-8 stream per source, not one displayed line per frame. Console
output may split a word or UTF-8 sequence at a frame boundary. The P4 relay adds
an explicit LF after a complete background log event when its tee stripped the
terminator, but never adds one to console chunks. The existing 240-byte text cap
is preserved: a full event frame sends its LF in a separate LOG frame. Clients
must assemble until newline and must not infer boundaries from text resembling
an ESP log prefix. This applies equally to WebUI, BLE and USB clients.


- **P4 logs:** teed locally on the P4.
- **C5 logs:** teed on the C5 → pushed to the P4 over SPI via `SPI_ID_SYSTEM_LOG`
  (same mechanism as the existing `SPI_ID_MESH_LOG_PUSH`) → relayed out as `LOG`
  with `source=C5`.
- ANSI color codes are stripped; the app colorizes/filters by `level` and `source`.
- Each log channel has a small **ring + drop-oldest** buffer; only the boot burst
  is heavy (runtime logging is low-rate), so drops are rare and counted.

**Console command execution:** the app may send a raw console line; the P4 runs it
through `esp_console` and the output flows back through the `LOG` channel.
The final response reports actual dispatch, exit and capture status, rather than
acceptance alone. The bounded capture and retry rules are specified in
[the app guide](./app-guide.md#8-logs-and-the-two-consoles).

### Toggles (device settings)
| Setting | Default | Effect when off |
|---------|---------|-----------------|
| **Console exec** (app→device) | on, BLE + USB | app cannot run raw console lines (structured `CMD`s still work) |
| **Log over BLE** (global) | on | **no** logs (P4 or C5) are sent over BLE; USB always carries logs |

Structured commands (scan, capture, file ops, …) and log *reading* over USB are
always available; the toggles only gate raw console exec and BLE log delivery.

---

## 8. Command / response flow

```
app → CMD  (category, op, args)        authenticated, counter++
P4  → RESP (status, data)              authenticated, counter++
```
- Reliable + ordered (USB CDC / BLE ACL) → no app-level retransmit; the counter
  detects gaps/replays.
- The P4 dispatches by `category`/`op` exactly as it dispatches its own commands
  today (local handler or relay to C5 over SPI).
- List results pulled via the generic data pipe (`SPI_ID_SYSTEM_DATA`).
- **Full command set on both transports** (no USB-only restriction), gated only
  by the console-exec toggle above.

---

## 9. Streaming & sessions (push-based)

Long-running ops (sniffers, monitors) reuse the firmware session model; the
device **pushes** `STREAM` frames instead of the host polling:

```
app → CMD    SPI_ID_WIFI_APP_SNIFFER { params }
P4  → RESP   status OK + spi_session_resp_t { session_id }
P4  → STREAM batched records { session_id, seq, payload } …   (pushed)
app → CMD    SPI_ID_SESSION_HEARTBEAT { session_id, last_acked_seq }   (every 2 s)
app → CMD    SPI_ID_SESSION_STOP { session_id }
```
- **Liveness is two-level:** the app heartbeats the P4 over the host link; the P4
  keeps heartbeating the C5 over SPI (existing). If the app disappears, the P4
  tears down and stops heartbeating the C5 → the C5 watchdog kills the session.
- **Backpressure / anti-zombie** unchanged (window 64; 5 s watchdog →
  `SPI_ID_SESSION_LOST`). Matters more on BLE/USB (links drop/unplug).
- The app builds a real pcap/pcapng from the raw 802.11 bytes in the stream
  records → full Wireshark-level dissection in real time.

---

## 10. File transfer (download + edit)

The app has a file viewer/editor, so it can **download and write** files over
both transports. The P4 exposes **two separate filesystems, both physically on
the P4** - the app browses/edits each independently:

- **Internal flash** - the `assets` / `littlefs` partitions (config, defaults,
  captures saved to flash, …).
- **micro-SD** - via SDMMC (`/sdcard`), the larger removable storage.

The **path root selects the filesystem** (e.g. `/assets/…`, `/littlefs/…`,
`/sdcard/…`); ops are sandboxed to the mounted roots (no escaping them). Large
files (pcap, MBs) are transferred in **chunks with offsets**; big reads reuse the
batched stream transport.

Proposed `SYSTEM`-category ops (final ids assigned in `spi_protocol.h`):
- `FILE_LIST { path }` → directory entries (name, size, is_dir) via the data pipe.
- `FILE_STAT { path }` → size, flags.
- `FILE_READ { path, offset, len }` → chunk (streamed for large files).
- `FILE_WRITE { path, offset, data }` → write/edit a chunk (create/truncate flags).
- `FILE_DELETE { path }`, `FILE_MKDIR { path }`.

Writes are bounded/validated by the P4 (path sandbox to the storage mount; no
escaping it). All file ops require an authenticated session.

---

## 11. Device state (pushed)

The device pushes a status frame on connect, on change, and periodically:
```
DeviceStatus = { battery_pct u8, charging u8, app_connected u8,
                 fw_version_p4[..], fw_version_c5[..] }
```
Carried as a `SYSTEM` op (`SPI_ID_SYSTEM_STATUS` extended, or a dedicated
`SPI_ID_SYSTEM_DEVICE_STATE`). Battery comes from the BQ25896 gauge; versions
reuse the existing version contract.

---

## 12. Versioning & compatibility

- Host-link `VER` is exchanged in the handshake; mismatch → app refuses to
  proceed with a clear message.
- The app also reads `SPI_ID_SYSTEM_VERSION` on connect and checks the firmware
  version. **Min firmware version:** the first build that ships host-link support
  (TBD once it lands; bump from the current `1.3.0`).

---

## 13. Firmware components to build

- **P4 host-link core:** frame envelope + HMAC/HKDF + counter + handshake + PSK
  store (NVS) + dispatch (reuses SPI dispatch) + push.
- **P4 CDC-ACM** interface (TinyUSB composite) + auto-detect VID/PID.
- **C5 BLE companion GATT** service + `SPI_ID_HOST_RX`/`HOST_TX` relay (mesh
  bridge pattern).
- **Log tee** on both chips + `SPI_ID_SYSTEM_LOG` forward (C5→P4) + `LOG` frames
  with `source`.
- **Console-exec** command + the two settings toggles.
- **File ops** (`FILE_*`) over both P4 filesystems (internal flash + micro-SD),
  path-rooted and sandboxed, chunked.
- **Device-state** push (battery + versions + connection).

---

## 14. Open hardware identifiers (TBD - don't block the protocol)
- USB VID/PID.
- BLE service/characteristic UUIDs, advertised name, target MTU, bonding policy.
- Final `SPI_ID_*` op numbers for the new commands (`HOST_RX/TX`, `SYSTEM_LOG`,
  `FILE_*`, `DEVICE_STATE`).
- Minimum firmware version once host-link ships.

---

## 15. Implementation plan (phased build order)

Built in small, independently testable phases. **All 8 phases are implemented and
build-validated on both firmwares.** They have **not** been exercised on hardware
yet (the dev board's native USB pads are unsoldered and BLE is untested), so each
phase still lists its concrete on-device check for when that's possible.

Status legend: ✅ implemented (build-validated).

1. ✅ **P4 host-link core + CDC-ACM (no crypto).** Frame envelope encode/decode +
   dispatch reusing the existing SPI dispatcher, over USB CDC.
   (`host_link.c`, `host_link_cdc.c`.) *Test:* a serial tool sends
   `PING`/`VERSION`, gets `RESP`. - note: now requires a handshake first (phase 3).
2. ✅ **Log tee on P4 + `LOG` frames** (`source=P4`). vprintf hook → ANSI strip →
   drop-oldest ring → worker. (`host_link_log.c`.) *Test:* app sees P4 logs.
3. ✅ **Security envelope** - HMAC-SHA256/HKDF (mbedTLS), per-direction keys,
   monotonic counter, `HELLO`/`HELLO_ACK` handshake, PSK in NVS, QR/hex on the P4
   display. (`host_link_sec.c`; UI `companion_pairing`; `cmd_hostlink`.) *Test:*
   unauthenticated frames rejected; paired app works; replay rejected.
4. ✅ **BLE companion (C5 GATT) + relay** `SPI_ID_HOST_RX`/`HOST_TX` (mesh-bridge
   pattern, NimBLE NUS-style, "just works" SC). C5 `host_link_gatt.c` +
   `host_transport.c`; P4 `host_link_ble.c`; single-session arbitration in the
   core. *Test:* same command set over BLE; single-app enforcement.
5. ✅ **C5 log forward** `SPI_ID_SYSTEM_LOG` (C5→P4 stream) → `LOG` frames with
   `source=C5`. C5 `c5_log.c`; P4 `host_link_c5log.c`. *Test:* both consoles
   populate.
6. ✅ **File ops** `FILE_*` over both filesystems (flash + micro-SD), chunked,
   path-sandboxed; BLE notify split by MTU. (`host_link_files.c`.) *Test:*
   download a pcap, edit + write back a config file.
7. ✅ **Device state** (battery/charging/versions) + the two settings toggles
   (console-exec, log-over-BLE) + raw console exec (captures stdout → console
   LOG frames). (`host_link_state.c`.) *Test:* state read; toggles persist.
8. ✅ **Streaming push + heartbeat proxy** (reuses the existing `spi_session`).
   Sniffer records → `STREAM` frames; app heartbeat refreshes liveness; app
   silence / link loss tears the session down. (`host_link_stream.c`.) *Test:*
   live sniffer pcap streams to the app; pulling the link triggers
   `SPI_ID_SESSION_LOST`.

Each new command (`HOST_RX/TX`, `SYSTEM_LOG`, `FILE_*`, `DEVICE_STATE`,
settings, console-exec) lives in `spi_protocol.h` so it stays part of the
single-source-of-truth HAL. Component-level docs: `firmware_p4/components/
Service/host_link/README.md` and `firmware_c5/components/Service/host_link/README.md`.

## 16. What the app implements

- A transport-agnostic backend with two implementations (**USB serial** / **BLE**)
  behind one interface.
- Host-frame encode/decode + HMAC envelope + counter + handshake.
- Reuse of `spi_id_t` IDs derived from `spi_protocol.h` (single source of truth).
- Mapping device→app messages onto app state (commands, streams, the two log
  consoles, file viewer/editor, device-status indicators).

The backend is the trust boundary; the UI layer only ever sees validated state.

## Native NFC/RFID categories (integrated v8)

Muse RPC retains category `0x11`. NFC `0x12` and LF RFID `0x13` expose bounded
READ, STATUS and RECOVER operations, intercepted by the P4 after normal
authentication and generation validation. LF also exposes START, POLL, STOP,
CATALOG, ADJUST, SUGGEST and TIMER at `0x20`–`0x26` on all three transports.
START supports fixed-mode reads, record details, signal statistics, memory
plans, public EM4305 settings, passive detection, active tuning and file
management. Version 2 START addresses library subfolders. Version 3
selects an [archive](../rfid/README.md#archive-on-microsd) report.
POLL defaults to version 1 and includes the applicable folder mask, live
reader flags or sample data. A Read POLL can append `02` to the ticket for
a v2 status with an eight-byte summary after any record. It preserves
phase, signal and candidate counts through timeout and cancellation.
The same suffix for Tune inserts LEDC frequency and duty after the
measurement and before the report length. For a short format description,
Read or Load can instead append `03` to the ticket. This returns a v3
status with a length byte after the Read activity block or the Load record.
The description is present only on Done. For Read, suffix `04` selects v4
and appends a four-byte event count and the last eight or fewer ordered
event codes after the description. For Read or Load, suffix `05` returns
a v5 display summary, including the animal ID for FDX-A and animal-marked
FDX-B. Suffix `07` for Read or Load requests a v7 summary. It also shows
the ISO number for FDX-B records with the animal flag clear. Both versions
preserve the trailing `?` on an unconfirmed FDX-B temperature. Their
responses follow Read v4 or Load v3 field order. Tune alone supports
suffix `06`. Its v6 reply uses the v2 length with a little-endian u16 at
byte 42 for the first sample eligible to confirm the last adjustment.
A zero means no adjustment has been accepted. RawAnalyze and RawPair
accept suffix `08`. Their [v8 replies](rf-commands.md#asynchronous-native-lf-rfid)
add file size and byte position as little-endian u32 values and a u8
issue code. RawPair adds one more byte identifying the current part
before the report length. Load and Edit accept suffix `09`. Both append
a [file issue and line](rf-commands.md#asynchronous-native-lf-rfid) to
every response. Load retains the v7 summary ahead of those three bytes.
Edit places them directly after the header. Other operations use v1.
Info, Signal, Layout, Config, RawAnalyze, RawPair, FileInfo, Field and Tune return length-prefixed reports.
Locate, RawList, RawAnalyze, FileInfo, Search, CreateFolder, Move, Favorites,
RawRename, RawDelete, RawLocate and RawPair use START v2 for the library, including
its root, and support POLL v1. RawAnalyze, RawPair, FileInfo and Search also support
START v3 with byte 11 set to 1 for `/sdcard/lfrfid`. Keep the selected
root with the ticket and every search cursor. Other operations reject v3.
CreateFolder, Move, RawRename and RawDelete return a
header only. Favorites returns the selected position, total and ordered
paths after a successful list or change. Confirm the final status before updating local file lists.
Search returns up to four relative paths, each split into folder and filename.
RawList uses the folder-aware List response with a separate `.raw` filter.
RawLocate applies that filter to the Locate response. Both lookup operations
return the position of the exact name and the page's preceding cursor.
CATALOG can include display labels. ADJUST accepts only the owner's live Tune
ticket. SUGGEST v1 proposes a filename with a random token. Its v2 form
accepts a date or word style. Neither version reserves the name.
TIMER previews a frequency and duty or a divider and high time. The counts
in its 24-byte reply supply the four-decimal model display. The calculation
does not request a ticket or change the active carrier.
See [rf-commands.md](./rf-commands.md#asynchronous-native-lf-rfid).
No host envelope version or existing command identity changes.

### Browser file transfers

Directory filenames are decoded as strict UTF-8 and preserve an initial U+FEFF
character as part of the filename. Invalid byte sequences reject the listing
instead of silently replacing bytes and selecting a different path. Valid accents,
non-Latin names and literal replacement characters round-trip on UTF-8 volumes.

Under `/sdcard/rfid` and `/sdcard/lfrfid`, the P4 converts between the
configured FatFS code page and UTF-8 for all six FILE operations. On CP437
media, for example, `Café` occupies four bytes on the card and five on
the wire. A path that cannot round-trip returns INVALID_ARG before I/O.
The list counts UTF-8 bytes when deciding whether an entry fits. An entry
that cannot fit in the one-byte name length returns UNSUPPORTED for the
page. Other directory trees keep their existing encoding.

`FILE_LIST` retains path-only and legacy paged requests
`[0][skip:u32 LE][path bytes]`, returning `[count:u16 LE][entries...]`.
The state-aware form `[1][skip:u32 LE][path bytes]` returns
`[has_more:u8][count:u16 LE][entries...]`, with `has_more` strictly 0 or 1.
Entry encoding is unchanged. `skip` counts non-dot directory entries; advance by
the returned count, not the number visible after extension filtering. The flag
is set only when another entry could not fit the bounded response. A response
buffer too small for even one remaining entry is INVALID_ARG in the state-aware
form, never an empty page with `has_more=1`. Legacy clients remain compatible.
WebUI Files and the shared picker use the state-aware form so Next is disabled
on the final nonempty page without making an extra empty-page request. Older
firmware that does not implement this form returns an explicit listing error;
updating only C5 assets is insufficient. BLE and USB clients can use the same
shared handler/contract. Directory changes between requests can change ordering,
so refresh restarts enumeration; this is not an immutable directory snapshot.

Web transfers use 3072-byte data chunks. Download buffering is on the browser,
limited to 64 MiB; larger files should use USB Storage. Uploads acknowledge only
checked writes and closes. Cancelling an upload leaves the partial file visible
for deletion or replacement. Existing files require a browser confirmation before
truncation. Filesystem I/O failures are errors, not successful short reads.
`FILE_STAT` returns `exists=0` only for POSIX `ENOENT`. Other failures, including
I/O, access, memory and invalid parent-directory errors, return ERROR with no
payload. A client must not treat that error as permission to create or overwrite
a file. This behavior is shared by the P4 handler across WebUI, BLE and USB;
the six-byte successful reply and paired wire definitions are unchanged.

During an exclusive Companion session, remote screen-key injection returns BUSY.
Screen capture remains available; physical BACK ends the session. Navigation to
any local screen is withheld until the session worker confirms resource release.

### Remote online updater (P4-local)

The SYSTEM operations `0x5A` START, `0x5B` STATUS and `0x5C` CANCEL use the same
`ota_online` workflow as the local OTA screen. START is
`[action:u8][ethernet:u8][server UTF-8 bytes]`, where actions 0/1/2 mean check,
download and install. The route is 0 for Wi-Fi or 1 for USB Ethernet. Embedded
NUL, unsupported actions and overlong hosts are rejected. Existing manifest,
version, SHA-256, power and partition migration gates still apply. An invalid
workflow transition or busy updater returns BUSY.

STATUS takes no payload and returns `[state:u8][flags:u8][percent:u8]`
`[received:u32][total:u32][version_len:u8][message_len:u8][version][message]`.
Flags are busy=1, local HTTP=2, migration=4; integers are little-endian and state
values are `ota_online_state_t`. CANCEL takes no payload and requests cancellation
through the updater; it does not bypass stages that cannot safely be interrupted.
Installing C5 may disconnect the browser before P4 installation finishes. The
updater continues independently; wait for reboot and reconnect instead of
resubmitting the install command.

### Web transport flow control and live display

The Web status byte previously reserved after `authenticated` is `tx_credits`:
free complete-frame slots in the C5 HTTP output queue. Before sending a frame,
the P4 waits for a credit, polling every 10 ms with a three-second deadline.
The writer remains serialized by the HostLink core; HTTP reads return credits.
Generation changes or session closure abort the wait. This prevents a screen
stream from overflowing the bounded eight-frame queue when a browser is slower
than the producer. Protocol and asset updates must be installed on both chips.

Screen strips keep the existing RGB565 little-endian layout. Capture reads the
active geometry, supports both 240×320 and 320×240, and bounds every strip to
3840 pixel bytes. The browser only presents complete, sequential frames and
drops an interrupted frame. Leaving Live display stops capture and releases the
snapshot PSRAM buffer; disconnect also invokes the firmware cleanup hook.

### NFC APDU workbench (category `0x12`)

Commands `0x30`–`0x35` are start, status, stop, submit, history and clear.
Start has an empty payload and returns a nonzero little-endian uint32 session
identifier. Subsequent requests start with that identifier. Stop also accepts
an empty payload to recover a lost start acknowledgement. A disconnected
Companion invalidates the identifier and requests native cancellation; antenna
ownership remains active until native cleanup finishes. Ten seconds without an
APDU request also requests cancellation. Browser polling is 700 ms while active.

Status and stop return 68 bytes: ticket u32 at 0, active at 4, native state at 5,
protocol at 6, flags at 7 (trace/manual regulator/current limit), error i32 at 8,
latest sequence u32 at 12, history count at 16, identifier length at 17, ATS length
at 18, FWI at 19, frame size u16 at 20, regulator mV u16 at 22, amplitude at 24,
identifier capacity 10 at 25, ATS capacity 32 at 35, reserved zero at 67. Native
states are stopped, starting, searching, activating, ready, exchanging, error,
and stopping. Active and state are separate snapshots during cleanup.

Submit appends one boolean confirmation byte and 1–256 command bytes to the
ticket. The native APDU parser validates command structure and risk; browser
input requires at least four bytes. Authentication, mutation and unknown commands
retain the native explicit-confirmation requirement. Success is an empty reply.
History appends a newest-first index (0–11). Its reply has ticket u32, sequence
u32, error i32, elapsed microseconds u32, TX length u16, RX length u16, SW u16,
risk byte, flags byte (Le corrected/truncated/session recovered), exchanges byte,
reserved zero byte, then TX and RX. Limits are 256 TX and 768 RX bytes; total
reply length must match exactly. Clear takes only the ticket and returns empty;
it clears in-memory history, not `/sdcard/nfc/apdu_trace.log`.

The WebUI workbench is embedded in the C5 bundle. It uses the P4 native APDU
service through the authenticated Companion transport, not a browser USB driver.
The browser prepares a SELECT-by-name command from a 1–16 byte custom AID;
preparation never transmits. Reconnect waits for native cleanup before starting
a new session, and a failed stop leaves the session available for retry.
Host tests validate protocol bounds, ownership, session retirement, lost-start
recovery and command-buffer cleanup. These tests do not establish physical card
compatibility or visual acceptance of the dialog.

APDU and EMV browser controllers permanently retire on transport disconnect.
They reject late replies and queued commands even if the link reconnects before
the request finishes; cleanup never targets that replacement connection. Dialogs
dispose old connection listeners when replacing sessions or closing. Temporary
APDU command buffers still clear on rejected requests.

### EMV inspector (NFC `0x38`–`0x3B`)

Start (`0x38`) accepts either no payload for a card scan or 1–109 UTF-8 basename
bytes for a saved profile under `/sdcard/nfc/dumps`. It returns a nonzero u32
session ticket. Status (`0x39`) and Stop (`0x3A`) take that ticket; Stop also
accepts an empty payload for recovery after a lost start reply. Disconnect requests
cancellation and invalidates old tickets while retaining the active marker until
RF/power cleanup finishes. Other NFC/LF requests are rejected while it runs.

Status is 32 bytes: ticket u32 at 0; active/cancelled/stage/failed-stage bytes at
4–7; error i32 at 8; PPSE SW u16 at 12; application count at 14; UID length at 15;
UID capacity 10 at 16; remaining bytes zero. Stages follow the native service:
idle, initializing, searching, activating, PPSE, reading applications, done.

Application (`0x3B`) takes ticket plus a zero-based application index. It is
available only after completion, including partial results. Its 84-byte header
contains ticket u32 at 0, index/complete/AID-length/log-count at 4–7, error i32 at 8,
SW u16 at 12, record count u16 at 14, priority at 16, NUL-terminated label[17] at 17,
AID[16] at 34, NUL-terminated saved filename/status[32] at 50, PDOL size u16 at 82.
All integers are little-endian. The header is followed by 14 native metadata
fields in `emv_field_t` order, each encoded as length u8 then 0–27 value bytes.
Then each log contains six fields, each length u8 plus 0–6 value bytes. There are
at most 16 logs, making the full reply at most 1148 bytes. Fields may contain
binary or textual data; missing values have length zero. No raw C struct is sent.
The browser must check the exact payload length after decoding all fields/logs.
Snapshots are temporary PSRAM allocations and wiped before release. Card metadata
is not printed to serial logs. No payment or emulation operations are introduced.

The embedded browser inspector groups fields by application, preserves partial
results and save-status text, and shows transaction logs separately. Saved profiles
use the shared file picker; raw filenames are not entered in the inspector.
The browser does not cache card metadata in local storage and removes its rendered
results on close. Host DOM tests do not replace responsive visual acceptance.
