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

# Companion app implementation guide

How a desktop/mobile companion app talks to a TentacleOS device. This is the
practical, app-side recipe: transports, the byte-level frame, the security
handshake, and how to issue commands / read streams / logs / files.

The firmware owns the protocol; the app follows it. Pair this guide with:

- [`protocol.md`](./protocol.md) - the formal wire contract.
- [`../spi_bridge/README.md`](../spi_bridge/README.md) - the full `category`/`op` command table.
- [`README.md`](./README.md) - cross-firmware overview.

All multi-byte integers are **little-endian**.

---

## 1. Transports

The app speaks the **same framed byte protocol** over either transport. Pick one
connection; the device allows **only one companion session at a time**.

### 1.1 USB (CDC-ACM)

- Use the **Highboy Companion** CDC-ACM interface. Its USB VID is `0xCAFE`.
  The default PID is `0x4004`. The HID (`0x4001`), optional voice (`0x4002`)
  and authenticator (`0x4006`) profiles also include Companion CDC.
  Storage (`0x4005`) only exposes diagnostic text over CDC.
- If more than one eligible port is present, ask the user to select one.
  Assert DTR when opening the port and verify the peer through
  [pairing v2](./pairing.md). Enumeration alone cannot identify the peer.
- On Linux it shows up as `/dev/ttyACM*`; on macOS `/dev/cu.usbmodem*`; on Windows
  a COM port. Open it **raw** (no line discipline, no echo, no newline translation):
  it is a transparent binary pipe, not a text console.
- Baud rate is irrelevant (USB CDC ignores it). Write whole frames; read a byte
  stream and reassemble (see §3).
- Note: this is the device's **native USB** port, separate from the USB-Serial-JTAG
  used for `idf.py monitor`.

### 1.2 BLE (GATT)

The C5 advertises as **`Tentacle-XXXX`** (last 4 hex of its MAC). GATT service
(NUS-style), UUIDs (current values; treat as the contract for now):

| Role | UUID | Properties |
|------|------|------------|
| Service | `6e540001-b5a3-f393-e0a9-e50e24dcca9e` | primary |
| RX (app → device) | `6e540002-b5a3-f393-e0a9-e50e24dcca9e` | write / write-no-response |
| TX (device → app) | `6e540003-b5a3-f393-e0a9-e50e24dcca9e` | notify (subscribe via CCCD) |

- Negotiate the largest MTU you can (the device prefers 512).
- **App → device:** write frames to RX. A single write must not exceed
  `min(MTU-3, 512)` bytes; split larger frames across consecutive writes (order is
  preserved, the device reassembles the byte stream).
- **Device → app:** subscribe to TX notifications. A frame larger than `MTU-3` is
  split across multiple notifications; concatenate notification payloads and
  reassemble by frame length (see §3).
- Bonding is "just works" (LE Secure Connections, no passkey). BLE encryption is
  defense-in-depth; the real auth is the host-link PSK envelope below.

---

## 2. Frame envelope

Every frame on either transport:

| Offset | Size | Field | Notes |
|-------:|-----:|-------|-------|
| 0 | 2 | `MAGIC` | `0x48 0x42` ("HB") |
| 2 | 1 | `VER` | `1` |
| 3 | 1 | `FLAGS` | bit0 = authenticated; other bits 0 |
| 4 | 4 | `COUNTER` | u32 LE, per-direction monotonic |
| 8 | 2 | `LEN` | u16 LE, length of `BODY` |
| 10 | `LEN` | `BODY` | `[type u8][category u8][op u8][payload...]` |
| 10+LEN | 16 | `MAC` | present only if `FLAGS.bit0 == 1` |

`MAC = HMAC-SHA256(K_dir, frame[2 .. 10+LEN])[:16]` - i.e. over `VER`, `FLAGS`,
`COUNTER`, `LEN`, and the whole `BODY` (everything except the 2 MAGIC bytes and
the MAC itself), truncated to the first 16 bytes.

`BODY` types:

| type | name | direction | payload |
|------|------|-----------|---------|
| `0x01` | `CMD` | app → device | command args |
| `0x02` | `RESP` | device → app | `[status u8][data...]` |
| `0x03` | `STREAM` | device → app | live data (see §6) |
| `0x04` | `LOG` | device → app | `[source u8][level u8][utf-8 text]` |
| `0x10` | `HELLO` | app → device | handshake (unauthenticated) |
| `0x11` | `HELLO_ACK` | device → app | transcript proof (unauthenticated envelope) |
| `0x12` | `HELLO_FINISH` | app → device | signed ephemeral-key confirmation using the PSK-derived session key |
| `0x13` | `HELLO_READY` | device → app | signed session activation |

`category`/`op` are the same ids the firmware uses internally
(`spi_id_t = (category << 8) | op`). Full table: [`../spi_bridge/README.md`](../spi_bridge/README.md).

---

## 3. Reassembly (RX byte stream)

Both transports deliver bytes that may split or coalesce frames. Buffer and parse:

```
loop:
  resync: drop bytes until buffer starts with 48 42
  if buffered < 10: wait for more
  LEN  = u16le(buf[8:10])
  auth = buf[3] & 1
  total = 10 + LEN + (auth ? 16 : 0)
  if buffered < total: wait for more
  handle(buf[0:total]); remove those bytes
```

---

## 4. Pairing and handshake

Use the [handshake v2 contract](pairing.md) on every USB/BLE connection. Obtain
the device PSK once from Companion, exchange fresh X25519 public keys and
PSK-authenticated transcript proofs, then immediately send signed FINISH and
verify READY. There is no PIN, physical OK or screen-controlled pairing window.
The reference Python clients implement it. Legacy HELLO payloads remain rejected;
the frame envelope remains version 1. Keys are provisional before verified FINISH;
no command may be issued before READY. Validate all reply MACs and replay counters.

## 5. Authenticated frames, counters, replay

- Set `FLAGS = 0x01`, fill `COUNTER`, build `BODY`, then append
  `MAC = HMAC-SHA256(K_dir, frame[2 .. 10+LEN])[:16]`.
- **App -> device:** sign with `K_a2d`. Use a counter that **strictly increases**
  every frame. Starting at `0` (and incrementing) is fine; the device accepts the
  first authenticated frame at any value and then requires each next one to be
  greater.
- **Device -> app:** verify with `K_d2a` and check the counter strictly increases.
  The first authenticated device frame uses `COUNTER = 1` (the `HELLO_ACK` consumed
  `0`). Drop any frame whose MAC fails or whose counter is `<=` the last accepted.
- Reconnecting (or the link dropping) invalidates the session: redo the handshake.

---

## 6. Commands and responses

```
app -> CMD  : BODY = [0x01][category][op][args...]      (authenticated)
device -> RESP: BODY = [0x02][category][op][status u8][data...]
```

`status` (`spi_status_t`): `0` OK, `1` BUSY, `2` ERROR, `3` UNSUPPORTED,
`4` INVALID_ARG. The device echoes the same `category`/`op` in the `RESP`.

Example - **WiFi scan** (`category=0x01`, `op=0x10`), no args, authenticated, app
counter `5`:

```
48 42 01 01 05 00 00 00 03 00   header: MAGIC,VER,FLAGS=auth,COUNTER=5,LEN=3
01 01 10                        body:   type=CMD, cat=0x01, op=0x10
<16-byte MAC over bytes [2..13)>
```

List results (scan tables, etc.) are pulled with the generic data pipe
`SPI_ID_SYSTEM_DATA` (`category=0x00`, `op=0x05`): index `0xFFFF` returns the
count, `0..N-1` returns one item. See [`../spi_bridge/README.md`](../spi_bridge/README.md).

The full per-command payload contract for each category - every request/response
byte layout, which commands are async scans, sessions, or use the data pipe - is
in [`wifi-commands.md`](./wifi-commands.md) (WiFi, `0x01`),
[`bluetooth-commands.md`](./bluetooth-commands.md) (Bluetooth, `0x02`) and
[`system-commands.md`](./system-commands.md) (System, `0x00`),
[`ir-commands.md`](./ir-commands.md) (IR, `0x08`),
[`subghz-commands.md`](./subghz-commands.md) (Sub-GHz, `0x09`),
[`audio-commands.md`](./audio-commands.md) (Audio, `0x0A`),
[`led-commands.md`](./led-commands.md) (LED, `0x0B`),
[`badusb-commands.md`](./badusb-commands.md) (BadUSB, `0x0C`) and
[`lora-commands.md`](./lora-commands.md) (LoRa config `0x0D` + chat `0x0E`). One
reference tester, `tools/host_link/cli.py`, drives the original groups
(`system`/`wifi`/`bt`/`ir`/`subghz`/`audio`/`led`) over USB CDC. Its
[RFID maintenance commands](./rf-commands.md#rfid-maintenance-client)
use the same authenticated session and request codec on USB and BLE.

For LF RFID (`0x13`), use the [asynchronous contract](./rf-commands.md#asynchronous-native-lf-rfid)
on USB, BLE or Web. Keep the ticket with its connection, compare the operation
on every poll and confirm write, edit and delete before admission. Read supports
fixed ASK and PSK modes. Treat signal and confirmation flags as progress only.
After the labeled catalog, request POLL v7 for Read and v9 for Load to receive the
display summary with the completed record. FDX-A and FDX-B summaries
include their displayed ID. POLL v5 omits the number on FDX-B if the
animal flag is clear. Info shows the flag in either case. Preserve a trailing `?` on an FDX-B
temperature. It denotes an unconfirmed code in a record with the additional
block flag clear. To keep the previous descriptions without IDs,
request Read v4 and Load v3. Clear the summary on local edits. Read v4,
v5 and v7 append the total event count and up to eight ordered event codes to
the v3 layout. Show their true ordinals. Check overlapping entries against
the previous poll on that ticket. Read v3 through v5 and v7 include
the v2 activity counts after the optional record.
Retain them through timeout or cancellation. The description follows those
counts on Read and follows the record directly on Load. Request v9 for
Edit as well. Read the issue and line after the Load summary or the Edit
header. On explicit initial refusal, try v7 for Load or v1 for Edit.
For Tune, request
POLL v6 for timer feedback and adjustment progress. Fallback versions are
v2 for timer feedback and v1 for the basic sample. RawAnalyze and RawPair can use v8.
Other operations use the standard four-byte ticket.
Fall back on explicit refusal as described in the contract. Never replay START.
Keep the submitted selector separately from the detected protocol. Ask before
replacing an unsaved result by retrying, loading or changing protocol.
Apply the same checks to manual input, even an incomplete byte. Keep the
draft's selector until the user approves the change. Keep the original read
counts visible when displaying a separate report or editing a local copy.
Offer Prepare (operation 15) as a separate action to check or create
`/sdcard/rfid`. Keep the editor and selection intact. Its v1 status has
no payload. Wait for Done and handle a refused START on older firmware
without resubmitting. Listing a folder is read-only. Bind the folder,
cursor and list version to the admitted ticket. Reject pages that repeat
the cursor, exceed the folder limit, expose the reserved `assets` folder
or violate the original files-only filter. Preserve the confirmed page
until a valid result arrives.

Keep RAW diagnostics separate from the record editor. Use RawList (17)
and RawAnalyze (18) with START v2 even at the root. Use POLL v1 for RawList.
For RawAnalyze, request POLL v8 for progress and failure positions. On
explicit initial refusal, keep the same ticket and use v1. Clear progress
during release or cancellation. Apply the folder-aware List rules to
`.raw` files and folders. Display the submitted
path and aggregate report after Done. Keep prior page and draft on failure,
cancellation or refusal. Never retry with a radio operation.

For a single-file result with an `.ask.raw` or `.psk.raw` suffix, offer
**Analyze ASK + PSK**. Send RawPair (27) with the same folder and name.
POLL v8 returns a part number after the issue code. Track bytes separately
for ASK and PSK. Present the combined report only on Done. If a format
or size error identifies a part, keep the submitted stem and folder,
select that part's suffix and offer FileInfo. Without the part number
the failed file is unknown.

FileInfo (19) accepts a record or RAW filename with the same scoped
request as RawAnalyze. Show the selected path, size, modification time
and format check. Keep any diagnostic lines visible, including the record
line or RAW header offset. A valid header alone does not confirm that
the RAW blocks can be read. Keep the editor untouched, including for a legacy,
malformed or unsupported file. After a confirmed format or size failure
in Load, Edit or RawAnalyze, offer FileInfo using the path submitted with
the failed ticket. A changed editor name must not redirect inspection.

For `/sdcard/lfrfid`, send [START v3](rf-commands.md#asynchronous-native-lf-rfid)
with selector 1 for Search, FileInfo, RawAnalyze or RawPair. Offer only
read-only reports for archive results. Keep that root when inspecting
a failed analysis. Show the original path on failure. If the P4 refuses
the archive, stop there. Retrying with v2 would select a different file.

Search (20) walks visible RFID folders. Store the confirmed root, search
text and last folder/name pair with each cursor. List full paths, preserve
the old page during a request and discard navigation history on a new
successful search. Use FileInfo or RawAnalyze with the selected pair.
Use Show in folder on a library result or favorite to select that row in its own
list. If the path now refers to a folder, keep the prior page and report
the change. Keep RAW statistics as a separate explicit action.

CreateFolder (21) takes a relative directory path. For Move (22) show the
source file and destination folder before confirmation. An empty destination
on the wire means the library root. Preserve the basename. Invalidate
cached file pages on success or loss of the result, keeping the editor
draft. Report conflicts without replacing a file. Never resubmit a mutation
to recover a missing response. See [Organize files](../rfid/README.md#organize-files).

Favorites (23) returns an ordered page after every successful list or
change. Keep the current page on refusal. Validate the action, selected
position, total, count and file paths before moving focus. Pin can return
a different case spelling. Use the returned basename for exact lookup.
Disable the corresponding move action at the first or last position.
Unpin affects only the shortcut. After a
lost mutation result, reload the list instead of repeating the action.

Offer Rename file and Delete file on records, RAW files, search results
and favorites. Review the selected path separately from the editor.
For records use Rename (7) or Delete (6). For RAW use RawRename (24) or
RawDelete (25) with START v2, including at the root. Require an explicit
confirmation bound to the source and proposed new name, even on a favorite.
Default to Cancel. Preserve drafts and invalidate all affected lists
after completion or loss of confirmation. Unpin leaves the file intact.

Use Locate (16) for records and RawLocate (26) for RAW archives.
Each finds an exact visible filename or child folder within the current
folder using START v2 and POLL v1. Keep the requested basename
with the ticket. Validate the position, preceding cursor, mask and all rows
before updating the page. Highlight the match without activating it. Display
one-based page and row numbers. When the preceding page's own cursor is
unknown, locate its last name using the same filter. A refusal, missing entry, stale response or
cancellation must preserve the confirmed page and any editor draft.

For Info, associate a reviewed filename only with an unchanged record and
matching folder and name. Clear that report on a name suggestion, manual
name change or edit. Info does not validate file contents on the card.
Save and Edit clear the unsaved state only on Done. Show the full selected
path before editing or deleting. If the last confirmed file is in another
folder, do not reuse its protocol label. Keep status and Stop reachable when
scrolling a form or report. On close, release any active operation first and
confirm discard. Escape on
that prompt keeps the result. A refused retry preserves the editor. A lost
connection invalidates pending choices and closes the dialog.
Use the version 2 catalog for display labels and retain canonical names for
files. Request SUGGEST v1 for a random token or v2 with a selected date
or word style. Check the entire echoed header before using the name. Keep
the editor unchanged on error. Allow review before Save.
Keep passive Field and active Tune separate. Require an explicit Start for Tune.
TIMER converts a target to divider and high ticks or fills the target from
those ticks. Verify the complete echo and estimate. Show the calculated
frequency and duty to four decimal places using the counts at offsets 20
and 22 as specified in [TIMER](rf-commands.md#asynchronous-native-lf-rfid).
Ignore obsolete replies after input changes, Stop or disconnect. Never start or adjust the carrier
as a consequence of calculating a preview.
Read the 20-byte measurement extension before either action's report.
For Tune v2 and v6, read the timer at byte 44 and report length at byte 50.
Show LEDC values separately from CL feedback. Check the frequency bound and
the duty rounded through 256 ticks as specified in the contract. An invalid
window cannot confirm a setting. Keep Stop available. Allow ADJUST only after a
valid Reading poll for the same live Tune ticket. Keep the admitted START
pair separate from edits. Verify the first sample against it. Keep checking
that pair until the first adjustment. After acknowledgement,
wait for the completed count at byte 38 to reach the nonzero first eligible
window at byte 42 in v6. Compare the requested pair with bytes 24 and 36.
A matching sample that was already in progress is insufficient. Indicate
when a job ends before sampling the latest adjustment. On v1 and v2 only
report matching values. Disable changes on uncertain status. Never repeat
ADJUST to resolve a missing acknowledgement. On a failed Field or Tune poll
or during release, clear the live sample and any pending or confirmed setting
message. A delayed Reading reply cannot restore them. Allow Stop again after
a failed release. Treat a release without a terminal result as an unknown
outcome even when the editor stays open.
Info, Signal, Layout and Config append a length-prefixed
report. Layout needs only the selected protocol. Leave the data editor untouched.
Config requires an explicit user action and queries public EM4305 settings.
Send only the fixed header for each of these last two actions, without contents
from the current record. Clear the previous report on a new operation. A failed
query leaves the tag's protection status unknown.
Use version 2 START for folder-aware List and for file operations inside
existing subfolders. Treat POLL byte 20 as a directory mask only on completed
folder-aware pages. Keep the current folder and selected file until the
new listing succeeds. Clear any association with the old file on a folder
change. Save the parent cursor stack on descent. Restore it after a
successful return and start fresh for an explicit root request. Never retry
a mutation in the root after a failed subfolder request. A delete preview
can only describe the last review of the matching path. Clear it after edits.
Do not imply that a name-based delete checks the previous contents.
Validate each filename separately for Rename and keep the submitted names
until completion. An identical Rename validates the file without changing it.
A failed Save or Rename with `0x10D` means the name is
occupied. Allow corrections without clearing the original. For `0x103`,
check availability and the name, including on older firmware. Never
automatically resubmit. Accept only strictly increasing List pages after the cursor.
On a failed List, keep the last cursor and any confirmed rows. Clear stale
empty messages and show the error. A directory lookup can fail when an
ordinary file occupies the library path. For `0x108` on List, indicate an
invalid file list. For Info or Layout, indicate an unavailable report and
keep the editor. Decode report text as UTF-8 and accept LF as its only
ASCII control byte. A malformed response never justifies replaying START.
Apply a loaded name and data together at Done. Clear old confirmations on a new
selection. UTF-8 filenames must also fit the P4 filesystem character set.
For an UNSUPPORTED refusal at START, try an ASCII filename. A failed Load
or Edit at POLL with `ESP_ERR_NOT_SUPPORTED` instead means the file version
or protocol is unsupported or the file is for archival use only. Preserve
the previous editor and show the v9 reason and any nonzero line. Edit
issue 8 means the selected protocol differs from the file's Key type.
The P4 rejects the edit before writing anything. File info
can inspect the submitted path even if the editor has changed.
The web connection exposes the authenticated reply code in `error.deviceStatus`.
Handle an explicit admission refusal separately from a missing acknowledgement.
Discard the cached library if an unconfirmed change could have modified it. A terminal response arriving during Stop must be applied once.
Screen and UART jobs leave a completed Host Link result available for polling.
Report a verified write only after submission, successful completion,
confirmed release and matching readback. A diagnostic record during
Stopping or Failed must never replace the editor. Show the mismatch,
timeout or unsupported target separately from the submission flag.
A disconnected, cancelled or unacknowledged submission can have changed
the tag. Never resend it automatically.
Check the returned operation and the selected reader on every version,
including v1 fallback. The WebUI retires the comparison buffer after
explicit refusal or missing admission, when replacing the request and
on disposal. After a ticketed Stop it retains that comparison until the
final status can be checked. If release succeeds without a confirmed write
result, keep the unverified warning visible even after a discard prompt.
The browser shows this warning before the detailed reason. A failed Stop
must leave the control available for a release retry.

---

Authentication (`0x16`) and Date & time (`0x17`) use the shared handlers over USB,
BLE and WebUI. Implement the [vault contract](../authenticator/README.md#companion-wire-contract-category-0x16)
and [clock contract](../sys_time/README.md#shared-time-protocol-0x17), including
checked completion, permanent disconnect retirement and the explicit USB/FIDO
profile conflict. Only the physical device can approve presence. The embedded
client implements these flows; this repository does not contain the separate
mobile/desktop GUI implementation.

## 7. Streaming (sniffers, monitors)

Long-running ops push data instead of being polled:

```
app -> CMD     category/op of the op (e.g. WiFi sniffer 0x01/0x25), args
device -> RESP status=OK + data = [session_id u32]
device -> STREAM (pushed)  BODY = [0x03][category][op][record bytes]   # repeated
app -> CMD     SESSION_HEARTBEAT (0xFF/0xF0) every ~2 s  -> RESP [alive u8]
app -> CMD     SESSION_STOP (0xFF/0xF2) to end
```

- Keep sending the heartbeat: if the app goes silent for ~6 s (or the link drops),
  the device tears the session down. If the device ends it first (error/timeout),
  it pushes a `STREAM` with `category=0xFF op=0xF1` (session lost) and an empty
  payload.
- For the WiFi sniffer the `STREAM` record payload is
  `[rssi i8][channel u8][len u8][802.11 frame bytes]` - build your pcap/pcapng
  from `frame` (use `rssi`/`channel` for the radiotap header).
- Backpressure is handled device-side; just drain notifications/reads promptly.

---

## 8. Logs and the two consoles

The device pushes `LOG` frames: `BODY = [0x04][cat=0][op=0][source u8][level u8][utf-8 text]`.

- `source`: `0` = P4, `1` = C5 -> render two separate consoles.
- `level`: `0` ERROR, `1` WARN, `2` INFO, `3` DEBUG, `4` VERBOSE (colorize/filter).
- ANSI codes are already stripped. Logs always flow over USB; over BLE they are
  gated by the `log_over_ble` toggle (§10).

**Run a console line:** `CMD category=0x00 op=0x47` (`SYSTEM_CONSOLE_EXEC`) with
the raw command line as the payload (1–255 bytes, no embedded NUL). The command's
stdout comes back as `LOG` frames (`source=P4`), followed by `RESP`. The shared P4
handler is used over embedded WebUI, BLE and USB and is gated by `console_exec`.
Console-result frames are delivered even when background BLE logging is disabled.

A successful response means `esp_console_run()` succeeded, the command returned
zero and capture completed without I/O errors. Unknown commands return `NOT_FOUND`,
invalid input returns `INVALID_ARG`, a disabled console returns `UNSUPPORTED`,
and dispatch/capture failures or a nonzero command exit return `ERROR`. Details
are sent as console `LOG` text before the response. No response payload was added.

Capture is bounded to 8192 bytes in P4 PSRAM (8191 text bytes plus terminator).
The handler does not execute a command if its capture stream cannot be created.
Overflow or a capture I/O failure reports incomplete output explicitly; the
command may already have executed, so clients must not automatically retry a
state-changing command on `ERROR`. Host C tests exercise real bounded stdio,
SDK/exit statuses, allocation and stream failures, cleanup and reentry. This is
not proof of UART/Companion concurrent execution or real-device output delivery.

---

## 9. File transfer (P4-local)

All file ops are `category=0x00`; they run on the P4 and never touch the C5.
Paths are sandboxed to `/assets`, `/littlefs`, `/sdcard` (no `..`). Chunk size cap
is 1024 bytes.

| op | id | request payload | response data |
|----|----|-----------------|---------------|
| `FILE_LIST` | `0x40` | `<path>` or `[0][skip u32]<path>`; state-aware `[1][skip u32]<path>` | Legacy: `[count u16]` then entries `[is_dir u8][size u32][nlen u8][name]`; state-aware prepends `[has_more u8]` (0/1) |
| `FILE_STAT` | `0x41` | `<path>` | `[exists u8][is_dir u8][size u32]` |
| `FILE_READ` | `0x42` | `[offset u32][len u16]<path>` | file bytes (0 bytes = EOF) |
| `FILE_WRITE` | `0x43` | `[offset u32][flags u8][path_len u16]<path><data>` | `[written u32]` |
| `FILE_DELETE` | `0x44` | `<path>` | (empty) |
| `FILE_MKDIR` | `0x45` | `<path>` | (empty) |

`FILE_WRITE` `flags` bit0 = create/truncate (start a fresh file); otherwise the
data is written in place at `offset` (file created if absent). Download = repeated
`FILE_READ` with advancing `offset` until a short/empty read; upload = repeated
`FILE_WRITE`.

---

## 10. Device state and settings

- **Device state:** `CMD category=0x00 op=0x46` (`SYSTEM_DEVICE_STATE`) ->
  `[battery_pct u8][charging u8][app_connected u8][p4_len u8][p4_ver][c5_len u8][c5_ver]`.
- **Read settings:** `op=0x48` (`GET_SETTINGS`) -> `[console_exec u8][log_over_ble u8]`.
- **Write settings:** `op=0x49` (`SET_SETTINGS`) with `[console_exec u8][log_over_ble u8]`.
  Both default to on. `console_exec=0` disables raw console exec (structured
  commands still work); `log_over_ble=0` stops background logs over BLE (USB always
  carries logs; console-exec output is always delivered).
- Version check: `op=0x04` (`SYSTEM_VERSION`) returns the C5 version string; the
  device-state frame carries both P4 and C5 versions.

---

## 11. Connect sequence (summary)

1. Open the transport (USB serial or BLE GATT + subscribe to TX notify).
2. Perform [v2 authentication](pairing.md) with the PSK and verify signed
   FINISH/READY before sending commands; no device confirmation is needed.
3. Read `SYSTEM_DEVICE_STATE` / `SYSTEM_VERSION`; check firmware compatibility.
4. Issue authenticated `CMD`s; handle `RESP`, `STREAM`, and `LOG` frames as they
   arrive. Heartbeat any active streaming session every ~2 s.
5. On disconnect, discard the session keys; a reconnect starts a fresh handshake.

---

## 12. Crypto checklist (must match the firmware exactly)

- HMAC-SHA256, truncated to the **first 16 bytes**.
- X25519 with fresh ephemeral keys; reject low-order/zero shared secrets.
- HKDF-SHA256: ephemeral shared secret as IKM, PSK salt and full transcript-bound
  directional labels as defined in [pairing](pairing.md), 32-byte outputs.
- Client/server proofs use distinct domain labels and the full fixed transcripts.
- Per-frame MAC input is `frame[2 .. 10+LEN]` (header-after-MAGIC plus BODY).
- Require PSK proofs plus signed FINISH/READY; reject legacy HELLO.
- Verify MACs in constant time. Never log or persist the PSK or session keys in
  plaintext.
