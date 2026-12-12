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

# NFC and native LF RFID companion commands

Authenticated USB CDC and BLE sessions can identify NFC-A/B/F/V cards and read
EM4100/EM4102 LF tags through the P4's native drivers. These commands do not
modify cards, start emulation or synthesize results. Haptics remains deferred.

The integrated Muse RPC already occupies category `0x11`. NFC uses `0x12` and
LF RFID uses `0x13`; both are reserved in the identical P4/C5 SPI v2 headers.
The P4 intercepts them after authentication and session-generation checks. They
are never forwarded to the C5, including unknown operations in these categories.
The host envelope remains version 1. Payloads below exclude the usual RESP
status byte (`OK=0`, `BUSY=1`, `ERROR=2`, `UNSUPPORTED=3`, `INVALID_ARG=4`).

| Category | Operation | Request | Successful response |
| --- | --- | --- | --- |
| NFC `0x12` | READ `0x01` | `[technology u8]`: A=0, B=1, F=2, V=3 | `[found u8]`, followed by the NFC record below when found |
| NFC `0x12` | READ_IDENTIFIED `0x06` | Same technology byte as READ | Same 17-byte found record plus `[capture_ticket u32 LE]`; no-card remains one zero byte |
| RFID `0x13` | READ `0x01` | `[timeout_ms u16 LE]`, 40–500 inclusive | `[found u8]`, followed by the LF record below when found |
| Either | RECOVER `0x02` | empty | empty; retry cleanup retained by this companion operation |
| Either | STATUS `0x03` | empty | `[cleanup_pending u8][active_stage u8]`: idle=0, LF=1, NFC=2 |

Requests require the exact payload length; trailing or missing bytes are rejected
before driving hardware. Unknown operations return UNSUPPORTED. No discovery
result is represented by the single byte `00`, not a fabricated card. Successful
found records are fixed-size and zero-padded. Setup, driver and cleanup failures
return ERROR; unavailable ownership returns BUSY. Discovery timeout/no-card is
normal absence; a startup timeout remains an error.

## NFC found record (17 bytes total)

| Offset | Bytes | Meaning |
| ---: | ---: | --- |
| 0 | 1 | `found=1` |
| 1 | 1 | Requested technology: A=0, B=1, F=2, V=3 |
| 2 | 1 | Native `highboy_nfc_protocol_t`; activation evidence, not a product guess |
| 3 | 1 | Identifier length, 1–10 |
| 4 | 10 | Identifier in native byte order, padded with zeroes |
| 14 | 2 | Type-A ATQA; zero for other technologies |
| 16 | 1 | Type-A SAK; zero for other technologies |

The identifier is the Type-A UID (normally 4/7/10 bytes), Type-B PUPI (4),
FeliCa IDm (8), or ISO15693 UID (8). Type-B PUPI can change between activations;
it is not a permanent card identifier. Protocol values are defined in
`Drivers/st25r3916/include/highboy_nfc_types.h` and keep the native distinction
between an ISO-DEP activation and a verified card product. The command performs
one native probe; repeat it or change technology to scan again.

## Identified capture lifetime

READ_IDENTIFIED retains a copy of the full native identification in the P4 host
worker and returns a nonzero session capture ticket at offset 17. The ticket is
published only after successful field and power cleanup. A new identification
attempt invalidates the previous capture even if it finds no card, is busy or
fails. Disconnect/host RF stop clears the retained identification. Legacy READ
keeps its existing 17-byte response. Tickets are not card identifiers and must
not be reused across connections. This is identification metadata, not a block dump.

The internal `host_rf_identified_snapshot()` returns a copy and is restricted to
the serialized host worker. It zeroes outputs when no valid capture exists.
A background persistence worker must receive its own copy during admission;
it must not access this snapshot concurrently. The WebUI uses READ_IDENTIFIED and offers an explicit Save identification dialog.
`IDENTIFIED_SAVE` (`0x17`) takes `[capture_ticket u32 LE][name_length u8][name bytes]`,
with a nonempty name of at most 31 bytes and no slashes or control bytes. It returns
an asynchronous mutation ticket (`u32 LE`), polled/cancelled through existing
mutation selectors `0x12`/`0x13`. The retained snapshot is copied at admission;
client-supplied UID/protocol data is never accepted as a capture. A stale capture
ticket is rejected before starting the worker.

The existing internal-stack mutation worker saves identification to the native
NVS card library. A matching name/UID/protocol is accepted without rewriting its
payload; a name belonging to another card fails. NVS count/read errors abort the
operation, not masquerade as an empty library. This path calls the store writer
directly and never invokes NFC device initialization or its NVS erase recovery. Cancellation before saving avoids
the write; a completed save remains saved. This does not create a microSD memory
dump. The mutation worker keeps the normal SD lease until completion to preserve
exclusive storage lifecycle. Host tests cover tickets, invalid names, name
collisions, existing payload preservation, failures and cancellation; browser
tests cover explicit confirmation, status, cleanup and disconnection.

## LF found record (9 bytes total)

| Offset | Bytes | Meaning |
| ---: | ---: | --- |
| 0 | 1 | `found=1` |
| 1 | 5 | Raw, parity-checked EM4100 identifier |
| 6 | 1 | Inverted signal flag, 0/1 |
| 7 | 2 | Samples used, unsigned little-endian |

The native 125 kHz field runs only for the bounded capture and cleanup. The
command has no write/clone operation.

## Embedded WebUI

The C5-served NFC/RFID pages render identifiers as spaced hexadecimal bytes,
preserving leading zeros. NFC shows the native protocol name, technology and
identifier size; ATQA/SAK are displayed only for Type A. Type B labels its
identifier as a PUPI and explains that it can change between activations. LF
shows the 40-bit EM4100 identifier, signal polarity and sample count.

Both pages expose STATUS and RECOVER for the selected RF stage. Recovery retries
the native retained cleanup; it does not force an unrelated owner's field off.
Read errors remain visible and direct users to check cleanup status. No LF
write/emulation button is advertised: the native screen also reports those RF
operations unavailable. Its saved cards reside in the shared `rfid_store` session library in PSRAM,
not on microSD. The browser can refresh, save a capture, add manual tag metadata
and delete a confirmed stable record ID; native RFID sees the same library.

Browser fixtures check wire lengths, byte order, leading zeros, technology
metadata and actual recovery/read command routing. These tests do not prove RF
reception or physical antenna shutdown.

## Session library commands

RFID category `0x13` also provides LIST `0x10` (empty request), ADD `0x11`
and DELETE `0x12`. These authenticated commands are handled locally by P4
without acquiring the antenna or forwarding to C5. LIST returns a one-byte count
(0–16), followed by records of `[id u32 LE][name 24][protocol 16][UID 24][bits 28]`.
Text fields are nonempty NUL-terminated byte strings with zero padding. The
browser encodes and validates UTF-8; native storage validates string bounds.
ADD takes the same four text fields without an ID (92 bytes), returning its new
nonzero ID as four little-endian bytes. DELETE takes only that four-byte ID.
Trailing bytes, missing terminators and empty fields are rejected. A full store
or deletion of an absent ID fails without changing other records. IDs are not
reused until reboot; library entries are not persistent files or proof that a
manually selected tag technology can be transmitted by this firmware.

`test_rfid_store.py` validates the production storage and wire handler with
ASan/UBSan, including concurrent snapshots, capacity failures and stale IDs.
Browser fixtures validate fixed fields, leading zeros, UTF-8 limits, malformed
records and duplicate IDs. Physical navigation and rendering remain unverified.

## Antenna ownership and cleanup

The host-link worker reserves the shared RF frontend for its task before touching
hardware and holds a no-sleep reference while operating. This excludes a second
reader in the same mode as well as the other RF stage. LF public control methods,
NFC field lifecycle and NFC SPI transfers reject access from a different task
while reserved. The NFC transfer path rechecks permission after taking the
shared SPI lock. Existing native UI activity that already holds the field causes
BUSY; the companion does not forcibly stop that field.


Every accepted READ attempts field shutdown and reservation release before
responding. A failed NFC OFF keeps the antenna reservation and no-sleep lock;
results are withheld until cleanup succeeds. STATUS exposes retained cleanup and
RECOVER retries it. A retained no-sleep release failure is also recoverable.
RECOVER for the other stage returns BUSY and never turns off a UI-owned field.

Disconnect, reset and a new HELLO trigger another cleanup attempt through the
core worker. Reads execute synchronously on that worker: invalidation can happen
immediately, while hardware cleanup waits for the in-progress native call to
return. RFID's sampling window is at most 500 ms; NFC probes use native protocol
timeouts. There is no asynchronous result producer or new task. Existing
session-generation checks suppress a response to a replaced/disconnected session.

## CLI and validation

```sh
python3 tools/host_link/cli.py nfc read a
python3 tools/host_link/cli.py nfc read v
python3 tools/host_link/cli.py rfid read 500
python3 tools/host_link/cli.py nfc status
python3 tools/host_link/cli.py nfc recover
```

The reference CLI validates record sizes and rejects malformed responses.
`python3 tools/host_link/test_rf.py` exercises production handlers, RF arbitration
and authentication/generation routing with explicit hardware/crypto fakes.
`python3 tools/host_link/test_rf_cli.py` verifies the CLI without a serial port.
`python3 tools/highboy/test_rf_ownership.py` covers concurrent reservations and
retained failed-OFF behavior. Hardware card capture and live USB/BLE transport
remain physical acceptance work; these tests do not certify electrical shutdown.


## Classic 1K block access

Protocol v8 reserves NFC operation `04` for block read and `05` for verified data
write in both chip headers. They terminate on P4 after the existing authenticated
MAC/replay/session checks; no SPI relay or unauthenticated shortcut is added.

- READ_BLOCK request: block u8 + six Key A bytes (7 bytes); success: 16 block bytes.
- WRITE_BLOCK request: block u8 + six Key A bytes + 16 data bytes (23 bytes); success: empty.

Both support only Classic 1K/four-byte UID, SAK 08/88 and blocks 0..63. Writes
reject block 0 and every sector trailer, then read back and compare the data.
Unsupported geometry maps to UNSUPPORTED, malformed/protected blocks to
INVALID_ARG, contention to BUSY and native/verification/cleanup failure to ERROR.
The worker owns the complete bounded operation and retains failed field/power
cleanup; STATUS/RECOVER and disconnect cleanup use that same state.

The embedded WebUI NFC page exposes a Classic 1K block inspector. Opening it
is passive; selecting Read block submits the selected sector/block and a supplied
Key A. All 16 bytes are displayed as hexadecimal and printable ASCII using text
nodes. The key is not persisted, its request buffer is cleared after completion,
and the input is cleared when the dialog closes. Close waits for an outstanding
read and retries retained antenna cleanup; a disconnect dismisses the dialog and
leaves cleanup to the firmware session retirement. Browser tests cover invalid
keys/geometry, lost replies, close during a read, cleanup retry, duplicate submits
and detached-dialog responses. These are host tests, not physical card validation.
Card writing is not exposed by this inspector.

CLI commands after automatic PSK authentication:

```text
nfc read-block 4 FFFFFFFFFFFF
nfc write-block 4 FFFFFFFFFFFF CACACACACACACACACACACACACACACACA
```

ABI 1.17 and JS/Lua call this same backend with per-operation RX/TX capability
checks. No card write was exercised on hardware during host validation.


## NFC archive inspection in WebUI

The NFC page uses the shared picker rooted at `/sdcard/nfc/dumps` for `.nfc`
files. The read-only inspector displays Filetype, Version, Device type, UID,
ATQA and SAK when present, plus the original text behind an expandable view.
It accepts the Flipper NFC device and Highboy NFC capture text headers, rejects
duplicate identity fields, invalid UTF-8 and binary data, and bounds previews to
64 KiB. Larger files remain downloadable through Files. This is file inspection,
not validation of a protocol payload, a claim of complete capture, or emulation.
Unknown bytes remain visible as stored. Cancellation/disconnection discards late
results; no RF operation or file write is performed. Browser tests use mocked
transport/DOM and do not establish physical-card or visual acceptance.

The native NVS card library is separate and appears under Saved card library.
It lists identity metadata only; it does not expose emulation keys or payload bytes.

## Native NFC card library

Authenticated NFC `0x10` (`NFC_STORE_LIST`) takes an empty request and returns
`[version=1 u8][count u8]` plus up to 16 fixed 50-byte records:
`[logical index u8][name 32][protocol u8][UID length u8][UID 10][ATQA 2]`
`[SAK u8][payload length u16 LE]`. Names are NUL-terminated UTF-8. Protocol IDs
follow `highboy_nfc_protocol_t`; unknown IDs are labeled explicitly by the browser.
UID padding is zero. The response is bounded to 802 bytes in the existing PSRAM
host-worker staging buffer. One lightweight metadata entry is read at a time.

Count/read errors or malformed entries fail the command with no response payload,
rather than returning a partial list or claiming an empty library. This is an
indexed view of native NVS storage, not a mutation token or immutable snapshot.
The browser clears old rows before refreshing, allows retry, uses text nodes for
card fields and discards late replies after close/disconnect. No radio is enabled.
`tools/host_link/test_nfc_store_wire.py` checks production encoding, bounds and
NVS failures with fakes; browser tests cover parser bounds, retry and disconnect.
Confirmed deletion uses `0x11` with the selected 50-byte record, revalidating
index/name/protocol/full UID before returning a nonzero u32 ticket. `0x12` polls
that ticket; `0x13` requests cleanup (ticket or empty current-session payload).
Both return `[pending u8][cancel requested u8][error i32 LE]`. A deletion already
started can finish despite a stop request; it is not rollback. The native
[linked-card deletion contract](../nfc/README.md#companion-library-deletion)
defines associated SD files/aliases, partial failures and the internal-stack
worker. List and other NFC commands are busy during mutation.

Archive rename uses NFC `0x14` with `[filename length u8][new stem length u8]`
followed by both UTF-8 byte strings, without NUL terminators. The filename is a
basename within the native NFC archive directory, 1–127 bytes; the new stem is
1–31 bytes. The native library validates extensions/names and refuses conflicts.
It uses the same nonzero ticket and `0x12`/`0x13` status/stop contract as deletion;
they share one worker, SD lease and disconnect retirement barrier in
`host_link_nfc_mutation`. The worker stack is internal for possible NVS writes.
The native rename moves linked companions and updates the unambiguous vault
entry; it attempts rollback on failure according to the native library contract.
A stop before execution cancels; once the operation starts it drains to completion.
Host worker tests cover shared contention, rename dispatch, malformed/path
requests, task creation failure, cancellation and lease cleanup. The browser
rename editor now validates the native directory and UTF-8 stem length, waits
for completion before reporting success, and drains cleanup on close. Physical
validation remains pending. Library writes and
emulation through this view also remain pending.
