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

Authenticated Companion sessions use the P4 native RF stack. Legacy NFC
identification and bounded EM4100 reads retain their IDs and response layouts.
The additional asynchronous LF operations below provide the expanded catalog,
emulation, programming and microSD files through `Service/rfid`; the same worker
serves native UI and terminal. Web, BLE and USB share this contract.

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
Read errors remain visible and direct users to check cleanup status. The RFID
workbench provides the full native catalog, explicit Read/Emulate/Write, checked
Stop and microSD file actions. Write and Delete consume explicit confirmation.
The separately labelled compatibility session library retains old `rfid_store`
metadata in PSRAM and does not migrate it automatically into native files.

Browser fixtures check wire lengths, byte order, leading zeros, technology
metadata and actual recovery/read command routing. These tests do not prove RF
reception or physical antenna shutdown.

## Asynchronous native LF RFID

All operations use category `0x13` and the existing transport authentication
and admission checks. The normal RFID payload version is 1. START for
folder operations, POLL for read activity or Tune feedback and CATALOG for labels have
independent version 2 variants. Read and Load also accept version 3 of
POLL for a short format description. Version 4 adds Read history and version 5
supports animal summaries for Read and Load. Version 6 identifies the
first sample eligible to confirm an adjustment on Tune. Version 7 uses the
full FDX-B number on Read and Load. Version 8 adds RAW progress and
version 9 adds Load and Edit file diagnostics. The Host Link envelope and
SPI protocol version are unchanged. Integer fields below are little-endian.

| Op | Name | Request | Successful response |
| --- | --- | --- | --- |
| `0x20` | START | header and optional data, name and folder bytes below | nonzero `ticket u32` (admission only) |
| `0x21` | POLL | `ticket u32`, optional `02` for Read or Tune, `03`, `05` or `07` for Read or Load, `04` for Read, `06` for Tune, `08` for RawAnalyze or RawPair, or `09` for Load or Edit | status header and variable data below |
| `0x22` | STOP | `ticket u32`, or empty to recover an unacknowledged START in this session | `pending u8`, 0/1 |
| `0x23` | CATALOG | empty for v1, or `02` for v2 | `version u8`, `count=26 u8`, then entries |
| `0x24` | ADJUST | `ticket u32`, `frequency_hz u32`, `duty_permille u16` | admitted `ticket u32` |
| `0x25` | SUGGEST | `01`, `protocol u8` or `02`, `protocol u8`, `style u8` | Entire request echoed, then UTF-8 basename without NUL |
| `0x26` | TIMER | `01`, `units u8`, `first u32`, `second u16` | 24 bytes with request echo, target, estimated timer values and ticks |

The original START uses a 12-byte header with `[version=1, operation, protocol, target]`,
`timeout_ms u32`, `[data_length, name_length, reserved=0, reserved=0]`, followed
by the data and then a name without a terminator. The operations are Read=0,
Emulate=1, Write=2, Save=3, Load=4, List=5, Delete=6, Rename=7, Edit=8, Info=9,
Signal=10, Layout=11, Config=12, Field=13, Tune=14, Prepare=15, Locate=16,
RawList=17, RawAnalyze=18, FileInfo=19, Search=20, CreateFolder=21, Move=22,
Favorites=23, RawRename=24, RawDelete=25, RawLocate=26, RawPair=27,
RawCapture=28, RawEmulate=29, EM4305Read=30 and EM4305Write=31.
Library operations 16–27 require START v2. RawCapture and RawEmulate use START v3;
RawAnalyze, RawPair, FileInfo and Search also
accept START v3 for the separate archive. Protocol IDs follow the
[ordered catalog](../rfid/README.md#protocol-catalog-and-tag-targets).
Read also accepts ASK=253, PSK=254 and Auto=255. Signal and RawCapture require
ASK or PSK; RawEmulate and the EM4305 memory operations require Auto. The two
fixed mode selectors are invalid for every other operation. Target is T5577=0
or EM4305=1 for Write. Data is at most
32 bytes and must match the exact protocol size when required. Name is at most
63 bytes. A record name must be a direct `.rfid` basename. List uses the
previous page's final name as its exclusive lexical cursor, or an empty name.
Emulate, Write, Save, Edit and Info take protocol data. Save, Load, Delete,
Rename and Edit require a name. For Rename, byte 8 counts the destination
name (1–63 UTF-8 bytes), followed by the source name counted in byte 9.
Two maximum-length names use 138 request bytes including the 12-byte header.
There is no record in that request. Edit replaces a readable file of the same
protocol after client confirmation. Rename and Save reject a destination that
already exists. Signal accepts an optional new `.txt` report basename. Names
are direct UTF-8 basenames with no embedded NUL. Other operations reject names
except for List, RawList and Search cursors, Locate and RawLocate entries and the
RawAnalyze, RawPair, FileInfo, Move, Favorites, RawRename and RawDelete filenames.
The P4 converts filenames to the current
FatFS path encoding. The OEM profile returns UNSUPPORTED for names outside
CP437 before admitting a job. Keep the UTF-8 wire format and suggest an ASCII
filename on rejection. BUSY, INVALID_ARG and UNSUPPORTED responses to START
are refusals, so clients can edit the request without sending STOP.
Once the device accepts [final power-off](../rfid/README.md#architecture-and-ownership),
a valid START returns `SPI_STATUS_BUSY` until reboot, including file jobs.
An active job receives a cancellation request. While the connection remains
open, POLL can still return the ticket's final result and STOP can request
cleanup. The service preserves a result already in Stopping. Never retry a
mutation automatically after a disconnect or power-off.

Prepare uses exactly `01 0F FF 00 00 00 00 00 00 00 00 00`. It checks
`/sdcard/rfid` under the microSD lease and creates only that directory
if absent. The request rejects a folder, filename, timeout, data, selector
other than Auto, or nonzero target. Poll the four-byte ticket with v1.
The response is exactly 24 bytes with bytes 16–23 zero and no trailing
payload. Only Done confirms the directory. A conflict or unavailable
storage can return `ESP_ERR_INVALID_STATE` in the Failed result. STOP
cannot roll back a completed creation. Older P4 firmware may reject the
operation. Keep List read-only and never retry START after a lost reply.

Locate finds an exact visible basename in one folder. It does not load the
file, enter the folder or use the radio. Send `02 10 FF 00 00 00 00 00 00 N F 00`
followed by the `N` name bytes (1–63) and `F` folder bytes (0–63). The operation
uses Auto, zero timeout, zero target and no record. For example,
`02 10 FF 00 00 00 00 00 00 03 00 00 42 6F 78` finds `Box` at the root.
Name matching uses exact UTF-8 bytes including extension case, even on FAT.
RawLocate uses the same fields with OP=`1A` hex and the RawList filter.
For example, `02 1A FF 00 00 00 00 00 00 05 00 00 41 2E 72 61 77` looks up
`A.raw` at the root. Both operations accept a child folder name. Neither
returns file contents. A refused START on older firmware is final for this
request. Do not substitute RawAnalyze, Locate or a radio operation.

RawList, RawAnalyze and RawPair are read-only storage jobs. Use
`02 OP FF 00 00 00 00 00 00 N F 00`, then the UTF-8 basename (N bytes)
and folder (F bytes), each at most 63 bytes. Use F=0 for the root.
RawList (OP=`11` hex) accepts an empty name or the exclusive cursor.
It lists only folders and direct `.raw` files, case-insensitive suffix.
RawAnalyze (OP=`12` hex) requires a direct `.raw` basename with a stem
and no leading space. For example, `02 12 FF 00 00 00 00 00 00 05 00 00 41 2E 72 61 77`
requests statistics for `A.raw`. A refused operation on an older P4 ends
the request. Do not fall back to Load, Read or Signal.

RawPair (OP=`1B` hex) accepts a single `.ask.raw` or `.psk.raw` basename
with a nonempty stem. For example, `02 1B FF 00 00 00 00 00 00 09 00 00`
followed by `A.ask.raw` selects the pair at the library root. The worker
derives the second basename in the same folder. It checks ASK then PSK
regardless of the selection and returns both summaries in that order.
The client cannot supply another path. A refusal ends the request.

All three use four-byte tickets for POLL v1 and STOP. The pulse count is zero.
After Starting and Stopping, Done returns a folder-aware List page for
RawList or the [aggregate report](../rfid/README.md#raw-file-statistics)
for RawAnalyze or RawPair. Neither returns partial results. Both report
`ESP_ERR_INVALID_RESPONSE` for malformed files, `ESP_ERR_NOT_SUPPORTED` for
a version mismatch, `ESP_ERR_INVALID_SIZE` for empty or oversized files,
`ESP_ERR_NOT_FOUND` for missing files and `ESP_FAIL` on I/O failure.

RawAnalyze and RawPair accept an optional `08` after the four-byte POLL ticket.
For RawAnalyze, v8 inserts nine bytes between the status header and report length.
The normal POLL v1 response is unchanged.

| Reply offset | Type | Meaning |
| --- | --- | --- |
| 24 | u32 LE | File size in bytes, at most 4194304 |
| 28 | u32 LE | Next byte to check or zero-based error position |
| 32 | u8 | Structural issue code |
| 33 | u16 LE | Report length, nonzero only on Done |
| 35 | UTF-8 | Aggregate report on Done |

In RawPair v8, bytes 24–32 describe one file using the same layout.
Byte 33 is the part number, 0 before reading, 1 for ASK and 2 for PSK.
The report length moves to offset 34 and the text to offset 36. A nonzero
size requires a part. While Starting, a part requires a nonzero size.
Done requires the end of PSK. Stopping and Cancelled clear the part.
A failure can identify the affected part even when its size is unavailable.
A client may first observe PSK. The transition from ASK to PSK starts a
new byte count. Reject the reverse transition. A format or size failure
with a part number identifies the basename to inspect using FileInfo.

For each file, all three progress fields start at zero. While parsing, size is stable
and the position advances from at least 24 to strictly below size.
Repeated polls can return the same position. Done requires position equal
to size, at least 26 bytes, and issue zero. Stopping, Cancelled and
non-format failures clear all three fields. A structural failure sets
the issue and preserves only the size and position, without statistics.
The position can equal the file size when a byte is missing.

| Issue | Failure | Position |
| --- | --- | --- |
| 1 | Short header | End of file |
| 2, 3, 4, 5, 6 | Signature, version, carrier, duty, block limit | 0, 4, 8, 12, 16 respectively |
| 7 | Header without body | 20 |
| 8 | Short block length field | End of file |
| 9 | Empty block or length exceeds the header limit | First length byte |
| 10 | Block shorter than its declared length | End of file |
| 11, 12 | Counter overflow or nonminimal encoding | Offending byte |
| 13, 14 | Incomplete counter or missing second counter | End of the affected block |

Issue 3 accompanies `ESP_ERR_NOT_SUPPORTED`. Other nonzero codes require
`ESP_ERR_INVALID_RESPONSE`. Reject unknown codes, backward progress, size
changes and positions outside the file. Only an explicit Unsupported or
Invalid argument on the initial v8 POLL permits a v1 POLL of the same
ticket. Never repeat START during negotiation.

RawCapture (OP=`1C` hex) uses START v3 with `protocol=ASK (253)` or
`PSK (254)`, `target=0`, an archive name ending in the matching `.ask.raw` or
`.psk.raw`, and a nonzero timeout. RawEmulate (OP=`1D` hex) uses
`protocol=Auto (255)`, `target=0`, an archive `.raw` name and a nonzero
timeout. Both return only the normal ticket/status result; RawCapture saves a
Flipper-compatible LF RAW v1 file and RawEmulate keeps the field active until
completion or Stop.

EM4305Read (OP=`1E` hex) and EM4305Write (OP=`1F` hex) use START v1 with
`protocol=Auto (255)`, `target=EM4305 (1)` and a 32-bit little-endian password
followed by a word address byte. Read's data length is 5; Write appends a
32-bit little-endian data word for a total of 9 bytes. Addresses are 0–15.
Write requires client confirmation and the service performs a readback of the
same word before reporting success. Done returns a report such as
`EM4305  Word 4` with `Data` or `Write` and `Authenticated  Yes`; failed or
uncertain jobs never report a successful mutation.

FileInfo (OP=`13` hex) uses the same scoped fields as RawAnalyze with a
direct `.rfid` or `.raw` basename. Use POLL v1 and STOP with the four-byte
ticket. Done returns only a length-prefixed [metadata report](../rfid/README.md#file-information).
Malformed, legacy and unsupported formats are report values. A version 1
I40134 envelope with exactly three data bytes reports conversion to Indala26
and can subsequently be loaded as a normal record.
For this version, a syntactically valid nonempty field with a different
length reports Invalid length. A bad hex token anywhere reports Malformed.
The whole-record limit remains 512 bytes. Display the full report, including
any issue, one-based line and byte counts. A RAW inspection reports a
zero-based header offset on error or the carrier, duty, block limit and body
size check on success. RawAnalyze and RawPair validate the body. No new fields
follow the report on the wire.
Load and Edit convert a valid historical I40134 envelope to Indala26 and return
`ESP_ERR_NOT_SUPPORTED` for other unsupported historical envelopes. A missing
file, memory shortage or I/O failure returns Failed without a report.
Keep the submitted path with the ticket. Never pass the report to Load.

Search (OP=`14` hex) takes `02 14 FF 00 00 00 00 00 Q N F 00` for the
library or `03 14 FF 00 00 00 00 00 Q N F 01` for the archive.
Append Q bytes of search text
(1–63 UTF-8 bytes), N bytes of cursor filename and F bytes of cursor folder
(0–63 each). Use N=F=0 on the first request. A nonempty folder requires
a filename. A cursor must be a visible match. Each search starts at the
selected root and orders results by folder, then basename. The archive
browser uses a single period (`2E` hex) to match both extensions. Keep
the root with the query and cursor on all pages. See
[matching and limits](../rfid/README.md#search-library).

POLL v1 and STOP use the four-byte ticket. Search sets bytes 16–21 to zero.
Only Done sets byte 22 to the number of matches (0–4) and byte 23 to the
more flag (0 or 1). Each match starting at byte 24 consists of the folder
length u8, folder bytes, filename length u8 and filename bytes. The response
is at most 536 bytes. Reject malformed paths, unordered or duplicate entries,
a non-advancing cursor, mismatched text or more with fewer than four matches.
Keep the previous page on failure or cancellation.

CreateFolder (OP=`15` hex) sends `02 15 FF 00 00 00 00 00 00 00 F 00`
followed by the new relative path (F=1–63). Only the leaf is created.
Move (OP=`16` hex) sends `02 16 FF 00 00 00 00 00 D N F 00` then the
destination folder (D), source basename (N) and source folder (F).
Each length counts UTF-8 bytes up to 63. Zero D or F selects the library
root. Use a regular `.rfid` or `.raw` file and an existing destination
folder. See [folder operations](../rfid/README.md#organize-files).

Both jobs use the four-byte ticket with POLL v1 and STOP. All replies
to POLL are exactly 24 bytes with bytes 16–23 zero. A terminal failure
with `0x10d` means destination occupied and `0x105` means missing source
or parent. Acknowledge a mutation only on Done. Recheck the library
after a lost result. A STOP acknowledgement alone cannot establish
whether a filesystem change took place.

Favorites (OP=`17` hex) sends `02 17 FF 00 00 00 00 00 02 N F 00 A P`,
then N bytes of basename and F bytes of relative parent. Use zero for F at
the root. Only List accepts an empty name. Each length is at most 63.

| A | Action | P | Selection |
| --- | --- | --- | --- |
| 0 | List | Page 0–7 | N=F=0 |
| 1 | Pin | 0 | Existing record or RAW file |
| 2 | Unpin | 0 | Existing shortcut, even if the file is absent |
| 3 | Move up | 0 | Shortcut with a preceding neighbor |
| 4 | Move down | 0 | Shortcut with a following neighbor |

POLL v1 and STOP take the four-byte ticket. POLL bytes 16–21 are zero.
Before Done or on failure the response is 24 bytes with no paths. On Done
bytes 22–23 are the count and more flag as in Search. Bytes 24–26 are the
echoed action, selected zero-based position and total (0–32). Paths start
at byte 27 in the Search encoding, in user order. Maximum size is 539 bytes.
The page starts at the largest multiple of four no greater than the
position. List selects its first row. Unpin selects the next row or the
new last row. An empty list has zero position, count and more flag.

Compare favorite paths using the [CP437 case pairs](../rfid/README.md#favorites)
on both folder and basename. Pin returns the basename as listed on the card.
Display that spelling and use it unchanged for Locate or RawLocate, even if it differs
from the request. Pinning again can repair the case of an older shortcut.
Reject duplicate paths, invalid bounds, a different action, an unexpected
selection or inconsistent count and more flag. Error `0x104` means 32
favorites already exist or the basename was beyond the 4,096-entry lookup
limit, `0x105` missing file, favorite or page, `0x10d` no neighbor and `0x108`
an invalid index or response. Refresh after an uncertain result. See
[favorites storage and recovery](../rfid/README.md#favorites).

RawRename (OP=`18` hex) sends `02 18 FF 00 00 00 00 00 D N F 00`,
then D bytes of new basename, N bytes of original basename and F bytes
of relative parent. RawDelete (OP=`19` hex) sends
`02 19 FF 00 00 00 00 00 00 N F 00`, then the N and F fields.
Use 1–63 UTF-8 bytes for each basename and 0–63 for the parent. F=0
selects the root. Both names must end in `.raw` ignoring ASCII case.
Reject identical names under the same CP437 case rules, hidden components,
reserved `assets` folders and occupied destinations. These operations
cannot rename across folders or change a file's type. Confirm the
selected path and the new name, when present, before START.

POLL v1 and STOP take the four-byte ticket. Every POLL reply is exactly
24 bytes with bytes 16–23 zero. Report Done only on the matching ticket
and operation. Common terminal errors are `0x105` for a missing file,
`0x10d` for an occupied destination and `0x108` for an invalid favorites
index. STOP does not undo a completed change. On a lost response,
check RawList and Favorites. Never replay START automatically.

For library folder access use START with version byte 2 and target 0. Byte 10 now
contains `folder_length u8` (0–63). Byte 11 is still zero. Append the folder
bytes **after** the operation payload and filename. List, Locate,
RawList, RawLocate, RawAnalyze, RawPair and FileInfo accept an empty folder for the root.
Search, CreateFolder, Move, Favorites, RawRename and RawDelete use the path rules above.
For Load, Save, Edit, Rename and Delete supply a nonempty relative folder or use the
original v1 root operation. Rename keeps both names in the selected folder.
The maximum request length is 201 bytes including the header. An embedded
NUL, a path inside either filename or a folder on any RF operation is invalid.

A folder is a UTF-8 path relative to `/sdcard/rfid` with components
separated by `/`. Apply the [folder and encoding limits](../rfid/README.md#persistent-files)
to the entire path. In v2, List accepts the last entry name, including a
folder name, as a cursor. List v1 keeps its original root-only lowercase
`.rfid` file filter. All requests use a defined target value, with zero as
the default.

For a report on a file in the [microSD archive](../rfid/README.md#archive-on-microsd) send
`03 OP FF 00 00 00 00 00 00 N F 01` followed by N filename bytes
(1–63) and F folder bytes (0–63). Byte 11 selects `/sdcard/lfrfid`.
The folder is relative to that directory. An empty folder selects its root.
Use RawAnalyze (`12` hex), RawPair (`1B` hex) or FileInfo (`13` hex) for reports. Search
(`14` hex) uses the query and cursor layout above. All other operations reject v3.
The v2 rules for UTF-8, extensions, ticket, POLL and STOP still apply.
Exclude hidden path components and all case variants of `assets`.
The P4 rejects a missing or unknown root selector in v3 and any nonzero
selector in v1 or v2. A refusal ends this request. Never retry it against
the library, even when the relative name matches.

Read, Signal and Write require 1–120000 ms. Signal defaults to 2000 ms in the
native UI, browser, desktop and terminal. An optional `.txt` basename selects
an exclusive report save at the library root. The P4 checks for conflicts before
reserving LF and at save time. A terminal `0x524601` on a named Signal means
the destination is in use. Keep the input for editing and start again only on
explicit submission. `0x10D` on Signal or Config means an LF output was high.
Never interpret it as a filename conflict. A successful Signal with a name
confirms that the report was written and closed.
Emulate accepts 0 for no deadline or a bounded duration. Unsupported programming combinations fail without RF transmission.

Layout and Config require exactly the 12-byte START header. Bytes 4–11 are
all zero, including timeout, lengths and reserved fields. A name, address,
record or password is invalid. Neither operation modifies a tag or writes a file.

| Operation | Protocol byte | Target byte | Behavior |
| --- | --- | --- | --- |
| Layout (11) | Catalog ID 0–25 | 0 | Computes the layouts for both chip families without starting RF. The target byte is reserved. An unsupported plan for one family appears in the report. |
| Config (12) | Auto (255) | EM4305 (1) | Issues one read of unprotected configuration word 4. The P4 sets a 250 ms operation deadline. Reading can report pulse counts. |

Config with target 0 (T5577) returns UNSUPPORTED before activating RF.
Use Layout to check a protocol's expected allocation. The [configuration
report](../rfid/README.md#memory-plan-and-public-configuration) contains
only interpreted public settings. A missing or invalid reply leaves protection
unknown. Authenticated EM4305Read and EM4305Write are separate operations;
they require a supplied password, and Write requires readback equality before
completion.

Field and Tune require Auto (255), target zero, empty names and a duration
of 100–120000 ms in multiples of 100. Field takes the header alone and listens
with the drive and load off. Tune requires `data_length=6` followed by
`frequency_hz u32` (62500–140000) and `duty_permille u16` (100–900).
Starting Tune energizes the antenna. These operations never take record bytes.
UI defaults are 5000 ms for Field and 15000 ms for Tune.

TIMER is a synchronous calculator for the P4 LEDC configuration. Units 0
take Hz and duty in thousandths with the Tune limits. Units 1 take a Q8
divider (571–1280) and high ticks (26–230 of 256). Other units, out-of-range
values and extra bytes are invalid. There is no ticket or RF operation.
A preview leaves every client's current operation and results untouched.

| Offset | Type | TIMER response |
| --- | --- | --- |
| 0 | 8 bytes | Exact request echo |
| 8 | u32 | Target frequency in Hz |
| 12 | u16 | Target duty in thousandths |
| 14 | u32 | Estimated timer frequency in Hz |
| 18 | u16 | Estimated timer duty in thousandths |
| 20 | u16 | Divider register in Q8 units |
| 22 | u16 | High ticks per 256-tick period |

Check the echo, ranges and [rounding](../lf_rfid/README.md) before filling
any local editor. For units 0 the target echoes the input. For units 1 the
ticks echo the input and the target is the estimated pair capped to the Tune
range. For example, divider 571 estimates 140105 Hz and returns a target
of 140000 Hz.

For the four-decimal display, use the two counts at offsets 20 and 22
after checking the entire response. Calculate `80000000 / divider_q8` Hz
and `100 × high_ticks / 256` percent. Round to nearest with ties to even.
For example, 571 and 230 give 140105.0788 Hz and 89.8438%. The integer
estimates at 14 and 18 lose this precision. The 24-byte reply is the same
over BLE and USB. Keep previews separate from Tune POLL register readings
and CL measurements. Unavailable preview support leaves manual target entry usable.

ADJUST uses the same drive limits. Only the owning connection may adjust an
active Tune ticket in Reading. An acknowledgement accepts a desired setting.
The worker pauses LEDC between measurements, retains the LF claim and
checks cancellation and timeout before resuming with the latest requested values.
Once the last window has been selected, ADJUST returns BUSY. A deadline
can still expire after an accepted change. Use Tune POLL v6 to check the
first eligible sample and the applied pair. Never resend an uncertain
adjustment automatically. Stop, cleanup, disconnection and retirement revoke
access. SUGGEST takes a catalog ID (0–25) and returns a proposed `.rfid` name.
It requires no ticket, reads no record, reserves no path and leaves RF off.
The v1 suffix is a random token. SUGGEST v2 defines 1 for Date last,
2 for Date first, 3 for Words last and 4 for Words first. Other style values
are invalid. Date styles use the P4's local clock and return BUSY without a
name if it is unsynchronized. Check the echoed version, protocol, applicable
style and the remaining basename (1–63 bytes). If a style is refused, keep
the editor contents and let the user select another style explicitly.

Both catalog versions use `[id, data_size, flags, name_length]` then canonical
name bytes. ASK=1 and PSK=2 describe acquisition. Version 2 appends
`[display_length u8][display bytes]` to **each** entry. Length zero means use
the canonical name. A nonempty display label has up to 39 bytes, including
the manufacturer where available. Keep the original ID and name for storage.
The current responses are 294 and 575 bytes. Provide the handler at least 626
bytes of space. Clients may retry the empty catalog request only after an
explicit INVALID_ARG or UNSUPPORTED refusal of version 2.

All seven POLL versions share a 24-byte header.

| Offset | Type | Value |
| ---: | --- | --- |
| 0 | u8 | 1 by default, 2 for extended Read or Tune, 3 for Read or Load with a description, 4 for Read with events, 5 for Read or Load with a display summary, 6 for Tune with adjustment progress, 7 for Read or Load with the full FDX-B number |
| 1 | u8 | stage: Idle=0, Starting=1, Reading=2, Emulating=3, Writing=4, Verifying=5, Stopping=6, Done=7, Cancelled=8, Failed=9 |
| 2 | u8 | admitted operation |
| 3 | u8 | flags: active=1, has_record=2, write_submitted=4 |
| 4 | u32 | ticket |
| 8 | i32 | operation `esp_err_t` |
| 12 | i32 | retained cleanup `esp_err_t` |
| 16 | u32 | received pulse count |
| 20 | u8 | record protocol when has_record, live read flags in Read/Reading, folder mask in a completed v2 List, RawList, Locate or RawLocate, zero otherwise |
| 21 | u8 | record length (zero without a record) |
| 22 | u8 | file count, 0–8 |
| 23 | u8 | more files, 0/1 |

Live read bits are ASK=1, PSK=2, signal=4, awaiting further confirmations=8
and automatic selection=16. Zero means that the phase is unavailable or
settling. With a nonzero value exactly one receiver bit must be set. A signal
or a pending confirmation does not establish a successful read.

For Read (operation 0) and Tune (operation 14), request version 2 by appending
exactly one byte `02` to the four-byte ticket. The ticket must belong to this
session. Other operations and STOP reject the suffix. A four-byte POLL always
returns version 1, even on a ticket previously polled with the suffix.

For Read, version 2 adds exactly eight bytes at offset `24 + record_length`
at every stage. Only Done
can contain a read record. Without a record the complete payload is 32 bytes.

| Relative offset | Type | Activity since admission |
| ---: | --- | --- |
| 0 | u32 | Transitions into signal presence |
| 4 | u8 | Successfully started ASK phases |
| 5 | u8 | Successfully started PSK phases |
| 6 | u8 | Phases with at least one candidate, including immediate success |
| 7 | u8 | Last receiver mode, 0 before startup, 1 ASK, 2 PSK |

The counters are monotone per ticket, including through cleanup, timeout and
cancellation. The last receiver mode persists during settling between phases.
Each signal start requires at least 128 pulses. A signal can end between polls
and still increment the count. Check the live bits for the current state.
The summary preserves neither event order nor pulse timings. The [worker
description](../rfid/README.md#reader-phases-and-field-diagnostics) gives
the phase and presence rules.

For Read (operation 0) and Load (operation 4), appending `03` to the ticket
requests POLL version 3. Read retains the entire v2 activity block. Load
keeps the v1 record layout. Both append `[brief_length u8][brief]`, with
no trailing NUL. Read places the length at `32 + record_length` and Load
at `24 + record_length`. The length is zero in every stage except Done,
where a record and 1–39 printable ASCII bytes are mandatory. The description
has no leading or trailing spaces, identifiers or record bytes. Treat it as
display text. For example, the six bytes `BR/BRA` in an FDX-B description
identify the two ISO country codes. A Load does not return activity counters.
An early record, invalid text or mismatched version invalidates the reply.

Appending `04` to a Read ticket requests POLL version 4. The response
uses version byte `04` and includes the entire v3 payload followed by a
little-endian `event_count u32` and exactly `min(event_count, 8)` one-byte
events. They appear in observation order, oldest retained first. The first
ordinal is `event_count - retained + 1`. Starting with no events gives a
37-byte response. The current maximum is 116 bytes with a 32-byte record,
39 description bytes and eight events.

| Code | Read event |
| --- | --- |
| 1 | ASK phase started |
| 2 | PSK phase started |
| 3 | Signal detected |
| 4 | Signal ended |
| 5 | Confirmation started |
| 6 | Confirmation ended |
| 7 | Read completed and resources released |

A pending indication contributes one event and a closed one contributes
two. The event count equals the sum of the ASK and PSK phase counts plus
twice the sum of signal and candidate starts, minus one for each active
signal and candidate flag, plus one only on Done. A successful history
ends with code 7. Other stages contain no code 7. Reject invalid codes,
impossible order, changed entries at overlapping ordinals or a decreasing
count. If polling missed more than eight events, show the first retained
ordinal. The service stores no timing or data samples in this history.

Appending `05` to a Read or Load ticket requests a display summary.
The reply uses version byte `05` and the v4 structure for Read or v3 for
Load. Read includes the event history even when the summary is empty.
The length and ASCII rules are unchanged. Only Done can carry text. For
FDX-A, the line includes the displayed animal ID and parity status. For
FDX-B marked as animal it includes the country and national number, the
two ISO abbreviations or `No ISO`, and the available temperature in both
units. For example, `076-000000000001 BR/BRA 23.44C/74.20F`. For FDX-B
without the animal flag the ID is omitted. A trailing `?` marks a valid
temperature code with the additional block flag clear. The corresponding
Info report labels it `Temp code`. With the marker, an unknown country in
an animal ID uses `N/A` to fit the 39-byte limit. Preserve the marker.
The v3 and v4 descriptions keep `Unavailable` when the flag is clear.
Other records keep the format description. Use v3 or v4 when the application requires a
description without animal identifiers. No version changes the record bytes.

Appending `07` to a Read or Load ticket requests the current display
summary. The first byte of the reply is `07`. The rest follows the v5
layout, including the 39-byte limit and Read history. For FDX-B without
the animal flag, the summary now includes the same country and national
number as Info. Use the `Animal` field of Info to check the flag. The
temperature marker depends on the separate additional block flag.
No other summaries change. Tune never accepts this version.

Appending `09` selects Load or Edit diagnostics. The reply starts with
`09`. Load follows the v7 layout including the summary length even when
zero. Edit uses the 24-byte status header alone. Both append exactly
three bytes on every reply, `issue u8` followed by `line u16`. The suffix
starts at byte 25 for a failed Load and byte 24 for Edit. A successful
Load places it after the summary. The line counts from 1 through 512,
including comments and empty lines.

| Issue | Meaning | Required result |
| ---: | --- | --- |
| 0 | No parser diagnostic, line zero | Any stage |
| 1 | Reserved legacy I40134 diagnostic (current firmware converts valid records) | Not emitted for valid I40134 files |
| 2 | Unsupported version | Failed, ESP_ERR_NOT_SUPPORTED |
| 3 | Unknown protocol | Failed, ESP_ERR_NOT_SUPPORTED |
| 4 | Invalid file format, line zero for a missing field | Failed, ESP_ERR_INVALID_RESPONSE |
| 5 | Wrong length for the stored protocol | Failed, ESP_ERR_INVALID_RESPONSE |
| 6 | Wrong I40134 length | Failed, ESP_ERR_INVALID_RESPONSE |
| 7 | Embedded NUL | Failed, ESP_ERR_INVALID_RESPONSE |
| 8 | Edit protocol differs from the file's Key type | Edit only, Failed, ESP_ERR_INVALID_ARG |

Issue 8 points to the original Key type line. An admission refusal
or an unrelated invalid argument carries no such diagnostic.
A nonzero issue describes the file read for this operation. It carries
no record, report, filename, field contents or pulse count. Reject
unknown codes, incompatible results and out-of-range lines. The separate
FileInfo request uses the submitted path and reads the file again.

After a labeled catalog the browser negotiates independently per operation.
Before the first valid reply for that operation, INVALID_ARG or UNSUPPORTED
allows the next version for the same ticket. The order is 7, 5, 4, 3, 2, 1
for Read, 9, 7, 5, 3, 1 for Load, 9, 1 for Edit, 8, 1 for RawAnalyze and
RawPair, and 6, 2, 1 for Tune. Each version is attempted at most once during negotiation. After
validating a reply the browser keeps the selected version for that operation
in the session. Timeout, malformed data, a wrong mode or a decreasing count
are errors. Never retry START to negotiate a status version.

For Field and Tune, bytes 16–23 stay zero. Append the following 20 bytes on
every poll. Version 1 places the length-prefixed report at byte 44.

| Offset | Type | Field and Tune measurements |
| ---: | --- | --- |
| 24 | u32 | Target frequency in Hz, zero for Field |
| 28 | u32 | Measured frequency in Hz |
| 32 | u32 | DA edge count |
| 36 | u16 | Duty in thousandths, zero for Field |
| 38 | u16 | Number of windows, at most timeout_ms / 100 |
| 40 | u8 | 1 inside the inclusive band (Field 80000–200000 Hz, Tune 62500–140000 Hz), 0 otherwise |
| 41 | u8 | Reserved, zero |
| 42 | u16 | First eligible window for the latest adjustment in Tune v6. Zero for every other version |

Tune POLL v2 and v6 add six bytes starting at byte 44 before the report.
The complete reply before any report text is 52 bytes.

| Offset | Type | Timer settings for the same window |
| ---: | --- | --- |
| 44 | u32 | LEDC frequency in Hz |
| 48 | u16 | LEDC duty rounded to thousandths |
| 50 | u16 | Report length, followed by that many bytes |

Append `06` to the four-byte ticket for Tune POLL v6. It has the same
length as v2. The word at byte 42 describes the current request independently
of the last completed measurement. Its value is zero before any adjustment.
It can advance while the sample at byte 38 stays unchanged. The P4 selects
a setting under the same lock that accepts ADJUST. If sample 1 is visible
and sample 2 is already in progress, a new ADJUST first qualifies at sample 3.
Neither sample 1 nor 2 confirms that request, even if the values match.
Sample 1 always uses the START pair. Before any adjustment, every completed
sample must have that same target. If the last request had already been
sampled before another was submitted, a window already in flight must still
show the previous target. Two pending requests may coalesce or take effect
in successive windows.

A nonzero first window is at least 2 and at most `timeout_ms / 100`.
It cannot decrease, exceed the completed count by more than two, or exceed
it by more than one at Done. After an acknowledged ADJUST it must exceed the
sample count observed before admission and stay fixed until another change.
Confirm only when the completed count reaches that window and the target pair
matches. Several requests can share the same first window. Only the last
accepted setting can be confirmed. A job can end before sampling it. In that
case the Done report includes `Last adjustment not sampled`. Earlier versions
allow a client to compare values but cannot prove when the setting was selected.

On a failed Field or Tune, `ESP_ERR_NOT_ALLOWED` (`0x10D` at offset 8)
indicates a high level on GPIO2 or GPIO11 during an idle check, including
the one at the end of a passive window. Discard the failed window. Show the
pin warning and require an explicit new start. The report length is zero.
An earlier complete sample can remain visible in the payload. It describes
the last successful window only. Save and Rename use the same error code
for an occupied destination.

Before the first complete sample, the measurement and timer fields are zero.
Only the v6 adjustment word may already be set. Keep the latest sample
separate from any requested adjustment. In particular, compare the
requested pair with bytes 24 and 36. Timer values can differ because of the
clock divider and 256-tick period. The maximum absolute differences are
`ceil(requested_hz / 1000)` Hz and two thousandths of duty. The driver checks
the frequency before enabling the output, then verifies both registers after
the window. Validate the duty at byte 48 exactly. Round
`duty_permille * 256 / 1000` to ticks, then round `ticks * 1000 / 256` to
thousandths, rounding halves up both times. For example, 456 thousandths
selects 117 ticks and must report 457. The timer indicates its register
setting. CL feedback is at byte 28. The device does not measure coil duty.
If the worker rejects a sample, the failed result reports `ESP_ERR_INVALID_RESPONSE`
and retains only earlier valid windows. If a status itself is inconsistent,
POLL returns an error without a payload. STOP uses the ticket and lifecycle
independently of the sample.
The sample index cannot decrease. All measurement and timer values for a
given index must stay the same. Only a Done report confirms completion and release of the field.

List, RawList, Locate, RawLocate and Search use POLL v1. Only a completed listing or search populates
bytes 22–23. For List and RawList, the entries follow the 24-byte header as
`[name_length u8][name bytes]` per entry. A List page with eight 63-byte names
occupies 536 payload bytes and 566 bytes including the authenticated RESP
envelope. Consumers must reassemble a complete frame before parsing a page.
Names increase strictly in UTF-8 byte order, starting after the submitted
cursor. For v2 List, RawList, Locate and RawLocate, bit `i` of byte 20 marks entry `i` as a folder
(least significant bit first). Bits beyond the count must be zero. Both
kinds of entries share the page and cursor.

A Done Locate or RawLocate adds three fields before the length-prefixed entries.

| Offset | Type | Locate or RawLocate result |
| ---: | --- | --- |
| 24 | u16 little endian | Zero-based position `p` among the folder's visible entries, 0–4095 |
| 26 | u8 | Cursor length `c`, 0–63 bytes |
| 27 | `c` bytes | Last name of the preceding page, empty only on the first page |
| 27 + `c` | entries | The page containing the requested name, in the List v2 format |

The maximum is 602 payload bytes or 632 bytes with the authenticated RESP
envelope. Every other stage of either lookup has exactly 24 bytes, with offsets 16–23
zero. The requested basename must match row `p % 8` exactly. Require a valid
preceding cursor strictly below the first name if `p >= 8`. Every nonfinal
page has eight rows. The page start `p - (p % 8)` plus count plus the More
flag must fit the scan limit of 4096. For records, use the cursor with
List to refresh the page or Locate to find the preceding page. For RAW
archives use RawList or RawLocate respectively. A RAW page may contain
only child folders and direct `.raw` files. A lookup from a file shortcut
must reject a matching name whose folder bit is now set.
Only move focus after successful validation. A missing root or missing
visible entry produces `ESP_ERR_NOT_FOUND`. Keep the previous selection on
failure or cancellation. Never infer a Load or START from the selected row.
For a record result, the record bytes follow the header directly.
Check the page against the folder, cursor and version of the admitted
START. Reject a v1 folder or mixed-case extension, a v2 folder named
exactly `assets`, or a child folder that would exceed the path limit.
This limit does not include the file basename. Reject a nonzero byte 20
whenever there is no record, live read indication or valid folder mask,
including cancellation. Descend by
appending a folder component to the confirmed path. Commit a new path only
on a successful List. Start a child at page one and keep the parent's
cursors until a successful return. An explicit jump to the library root
resets the history after success. For List, an absent library
root completes with zero names. A missing subfolder produces a failed job.
A file at the directory path fails the List job
with `ESP_ERR_INVALID_STATE`. That code can also indicate unavailable storage.
Check the card and `/sdcard/rfid` before retrying. A scan over 4096 entries
fails with `ESP_ERR_INVALID_SIZE`. A malformed page, including names that
fail to advance past the requested cursor, fails with `ESP_ERR_INVALID_RESPONSE`
(`0x108` at offset 8). If a later snapshot contradicts the admitted
selection, POLL returns `SPI_STATUS_ERROR` without a payload. Failed
and cancelled scans return no page.
Keep the last confirmed cursor and file rows. Read and Load publish data at
Done. Load and Edit can fail with `ESP_ERR_NOT_SUPPORTED` at offset 8 for an
unsupported file version or protocol. This differs from a START refusal for
an unrepresentable filename. Invalid record fields return `ESP_ERR_INVALID_RESPONSE`,
a file outside 1–512 bytes returns `ESP_ERR_INVALID_SIZE` and a missing file
returns `ESP_ERR_NOT_FOUND`. These failures publish no new file data.

A Rename with identical source and destination bytes validates the existing
file. Done in this case leaves it unchanged and returns no record data.
A case-only change still goes through collision checks.
Save and Rename report an occupied destination as `ESP_ERR_NOT_ALLOWED`
(`0x10D` at offset 8) on a failed job. Keep the source, destination and
editor intact. Only resubmit on explicit user action. A blocked directory
or unavailable card can return `ESP_ERR_INVALID_STATE` (`0x103`).
Older firmware used that code for occupied names as well. Treat it as a
reason to inspect the card and name. The four-byte POLL request and the
24-byte reply layout remain unchanged.

Info, Signal, Layout, Config, RawAnalyze, RawPair, FileInfo, Field and Tune carry no record, file page
or write flag. Bytes 21–23 are zero. Append `[report_length u16 LE][UTF-8 report]`
at byte 24 for Info, Signal, Layout, Config, FileInfo, v1 RawAnalyze and v1 RawPair,
at byte 33 for v8 RawAnalyze, at byte 34 for v8 RawPair, at byte 44 for
Field or v1 Tune and at byte 50 for Tune v2 or v6.
The length is 1–383 bytes in Done and zero in all other stages, including
cleanup and failure. Lines are LF-delimited without a terminating NUL.
Reject malformed UTF-8 or any ASCII control byte other than LF. The worker
returns Failed and `ESP_ERR_INVALID_RESPONSE` for invalid report text.
If the P4 adapter itself receives an inconsistent completed page or report
from the service, POLL returns `SPI_STATUS_ERROR` with zero payload bytes.
STOP can still confirm release from a valid lifecycle state. Signal
returns aggregate statistics and Info describes the supplied record. Info
separates stored bits, encoded frame length, format-specific metadata and
the calculated layout. An FDX-B report includes the ISO alpha-2 and alpha-3
codes with the country name when assigned. The ID pairs at least three country
digits with twelve national digits. Info receives the editor record and
does not reopen or identify a file. A reviewed path, if shown, comes
from the client's last confirmed operation. Layout uses the protocol alone.
Only a completed
Config reports settings observed in a verified reply. Keep line breaks and
unknown labels when displaying these reports. The text is for display and
has no binary schema. No report returns a physical memory dump.
POLL still requires a 568-byte response buffer. The P4 checks its synchronized
snapshot before serializing any version. It returns `SPI_STATUS_ERROR` without
a payload for inconsistent ticket, operation, stage, active flag, errors,
submission flag, record type or record size. A Read result must match the
accepted selector, including catalog membership for an ASK or PSK group.
These checks also apply to v1. Read and Load expose a record only on Done.
Write requires `write_submitted` for Writing, Verifying or Done. After
submission, a record during Stopping or Failed is diagnostic. Never replace
the editor or report success from that record. Cancelled has no record.
On Failed, `ESP_ERR_INVALID_RESPONSE` with diagnostic data indicates a
readback mismatch, `ESP_ERR_TIMEOUT` a timeout and `ESP_ERR_NOT_SUPPORTED`
before submission an unsupported target. The browser requires an inactive
Done ticket, submission, matching operation, protocol, length and data before
reporting a verified write. A submitted write that ends without confirmation
leaves the tag unverified. The pulse counter includes the final decoded pulse.

START is never replayed automatically. After a lost response, empty STOP only
cancels this host session's remembered ticket, never a terminal/UI operation.
STOP checks the ticket, operation, stage, active flag and cleanup state before
acknowledging release. A contradiction returns `SPI_STATUS_ERROR` with no
payload. A malformed record can fail POLL even when STOP confirms release.
Release alone says nothing about success. A reply with pending=1 requires
continued cleanup polling. No new operation starts while ownership is retained. Disconnect cancels that session's
operation and invalidates its adapter ticket; the worker independently retries
hardware cleanup. A replacement session cannot access old tickets. Native/console
operations reserve the same frontend and return Busy on contention. Completed
file actions remain completed if cancellation arrives afterward.
During Stopping, STOP requests another cleanup attempt without changing the
recorded result. The P4 retains one result per client. A local screen or
UART job does not replace a completed host ticket. A new admitted host job
replaces it. Disconnect detaches the host ticket and discards its result
after any required cleanup. STOP for an already released session-owned ticket
returns pending=0 and leaves other jobs alone. That acknowledgement alone
does not establish the outcome. Poll the acknowledged ticket for the result.
If it cannot be confirmed, inspect the affected file before retrying.

The existing sampled READ/STATUS/RECOVER and session-library IDs below remain
compatibility paths. Their synchronous lifecycle descriptions do not apply to
the new asynchronous worker. See [native RFID](../rfid/README.md) for SD formats,
programming target limits and hardware acceptance requirements. Tests:
`tools/host_link/test_rfid_native.py`, `tools/highboy/test_rfid_service.py` and
`companion_web/tests/rfid_native.test.mjs` use production handlers with explicit
transport/service/SDK fakes. The service runner sends browser requests
through the real C handler, worker and file code with a temporary storage
root. The diagnostics fixture checks the aggregate signal reports and
EM4305 reply handling through the production RMT callbacks and simulated
peripherals, including corrupted parity and a missing reply.
In a separate transport check, requests and replies reserve the envelope
size with opaque padding. The test exercises the P4 BLE writer and receiver,
C5 SPI reassembly and GATT notifications at MTUs 23, 247 and 512, and P4 USB
CDC with partial reads and writes. It also interrupts transfers during SPI
failure, session replacement and USB stalls. The SPI bus, NimBLE and TinyUSB
are simulated. The [authenticated fixture](../../tools/highboy/tests/rfid_session.c)
additionally sends signed frames through the USB callbacks and the BLE
path at MTU 23. It uses the production parser, pairing implementation,
RFID dispatch and worker with synchronous scheduling and fake endpoints.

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

### RFID maintenance client

The separate Qt desktop client uses the same [pairing v2](./pairing.md) and
category `0x13` contract as the host tester. In **RFID**, choose **Find USB**
or **Find Bluetooth**, select the Highboy and enter its Companion PSK.
**Library** manages the same microSD tree and favorites. Use **Show in folder**
on a record or RAW archive in search or favorites to select it on its page.
**File info** checks the record or RAW header. **RAW statistics** checks the whole archive.
Selecting a different file clears the previous file's report or inspection error.
**Parent** restores the previous page when available and selects the folder only
if it remains on that page. **Protocols** shows the device catalog, memory
plans and filename suggestions. **Diagnostics** supports passive field
measurements and timer previews. In **Active tests**, choose **Analyze ASK**
or **Analyze PSK** to start the field for two seconds. Entering a new `.txt`
basename changes these actions to **Save ASK** and **Save PSK**. The client
clears the input after a confirmed save. **Read settings** requests one
unprotected EM4305 configuration reply. Confirmation is required
before moving, renaming or deleting a file. Stop and disconnect wait for
the device to report release. On a lost connection, check the library
after reconnecting before repeating any change.

The [host tester](../../tools/host_link/cli.py) uses the [pairing v2](./pairing.md)
PSK prompt or `HB_PSK`. Select the **Highboy Companion** CDC port on P4
with `--port` for USB. If omitted, exactly one [Companion CDC port](./app-guide.md#11-usb-cdc-acm)
must be present. Storage mode is excluded. For BLE, open **Companion → Bluetooth**
on Highboy and pass the exact advertised name or address with `--device`.
Replace `Tentacle-1234` below with the name of your Highboy. Omit `--device` in
an interactive terminal to choose from the scan. Only one transport can own
the controller. Close other sessions before connecting.

Install [USB dependencies](../../tools/host_link/requirements.txt) or the
[BLE dependencies](../../tools/host_link/pc_monitor_requirements.txt) with
`python3 -m pip install -r` and the selected requirements path. The BLE
adapter uses the same GATT stream as PC Monitor. It sends no telemetry.
Run `python3 tools/host_link/cli.py list` for syntax without connecting.

```sh
python3 tools/host_link/cli.py --port /dev/ttyACM0 rfid browse
python3 tools/host_link/cli.py --ble --device Tentacle-1234 rfid favorites
python3 tools/host_link/cli.py --ble --device Tentacle-1234 rfid search Bench
python3 tools/host_link/cli.py --port /dev/ttyACM0 rfid folder "Lab A" file_info Bench.raw
```

USB accepts one command or an interactive session. BLE accepts one
maintenance command per connection. Quote names with spaces. Paths are
relative to the RFID library. Use a basename for a file and prefix
folder-scoped commands with `rfid folder PATH` in place of `rfid`.

| After `rfid` | Result |
| --- | --- |
| `catalog`, `name [STYLE] ID`, `timer HZ DUTY_PERMILLE`, `timer ticks DIVIDER_Q8 HIGH_TICKS` | Protocols, a proposed filename or a timer calculation. These commands leave the field off. |
| `layout ID` | Calculate the memory plan for a catalog ID from 0 to 25 with the field off. |
| `signal ask [FILE.txt]`, `signal psk [FILE.txt]` | Activate the field for two seconds. Return aggregate statistics and optionally save them under `/sdcard/rfid`. |
| `config em4305` | Activate the field for a single read of public settings. A failed query leaves protection unknown. |
| `detect [MS]` | Monitor an external field with the LF outputs off. Use 100–120000 ms in steps of 100. The default is 5000 ms. |
| `prepare`, `mkdir PATH` | Check or create the root, or create one child in an existing parent. |
| `browse [AFTER]`, `raw_list [AFTER]` | List records or RAW files with folders. |
| `locate ENTRY`, `raw_locate ENTRY` | Find an exact filename or child folder in the corresponding list. |
| `search TEXT [AFTER_FILE [AFTER_FOLDER]]`, `favorites [PAGE]` | Search the tree by name or list shortcuts starting at page 1. The next command includes the cursor when more entries exist. |
| `file_info FILE`, `raw_analyze FILE` | Metadata or aggregate RAW statistics. Neither returns record bytes or individual pulses. |
| `raw_capture ask|psk FILE.ask.raw [MS]`, `raw_emulate FILE.raw [MS]` | Capture a Flipper-compatible RAW archive or replay one until the deadline/Stop. |
| `em4305_read WORD PASSWORD` | Login and read one authenticated EM4305 word (0–15). |
| `em4305_write WORD DATA PASSWORD --confirm` | Login, write one EM4305 word and verify it by readback. Confirmation is mandatory. |
| `pin FILE`, `unpin FILE`, `fav_up FILE`, `fav_down FILE` | Change the shared order and show the resulting page. |
| `move FILE FOLDER --confirm` | Move a record or RAW file. Use `/` for the library root. |
| `rename FILE NEW_FILE --confirm`, `delete FILE --confirm` | Rename or delete a saved `.rfid` record. |
| `raw_rename FILE NEW_FILE --confirm`, `raw_delete FILE --confirm` | Rename or delete a `.raw` file, updating the favorites list. |

The [client codec](../../tools/host_link/rfid_maintenance.py) sends a
single START, prints the admission ticket separately and waits for a
matching POLL result. Only Done confirms a change. During a one-shot job,
Ctrl+C or a 60-second deadline requests STOP. Field detection and signal analysis add
the measurement duration to the deadline. Signal and Config report the
number of received pulses while active. The client checks pending
release and polls for the final outcome, including a late completion.
Releasing a ticket cannot undo a completed file operation. A lost reply,
invalid result or disconnect can leave the outcome unknown. Inspect the
library before repeating a change. The client never resends a mutation.

[CLI tests](../../tools/host_link/test_rf_cli.py) cover argument bounds,
malformed replies, owner tickets, timeouts and late results.
[Pairing tests](../../tools/host_link/test_pairing.py) use production
authentication with fake serial and GATT endpoints. The
[service test](../../tools/highboy/test_rfid_service.py) runs the actual
client against P4 file operations in a temporary library. Both transports
exercise a 201-byte rename request, 632-byte authenticated Locate and
RawLocate responses, a disconnect after the filesystem change and a fresh session
that cannot inspect or stop the previous ticket.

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
