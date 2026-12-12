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

# NFC Application

The NFC feature has two halves in the tree:

1. An ST25R3916-based NFC stack under
   `components/Applications/nfc/` (manager, scanner, reader, listener, device /
   store persistence, and a full protocol tree), talking to the
   `st25r3916` driver (`components/Drivers/st25r3916/`, "HighBoy NFC").
2. An on-device UI suite under `components/Applications/ui/screens/nfc/`.

The integrated High Boy profile drives the ST25R3916 through native read,
scan, write, emulation, protocol-laboratory and APDU services. `nfc_sim` remains
as a shared card/library representation; its name does not mean that the native
screens synthesize hardware results. Physical RF operation still requires board
acceptance testing. See [High Boy integration](../highboy/README.md).

## Overview

- **App location:** `components/Applications/nfc/`
- **UI location:** `components/Applications/ui/screens/nfc/`
- **Driver:** `components/Drivers/st25r3916/` (`highboy_nfc_*`)
- **Target IC:** ST25R3916B (validated IC type `0x06`; SPI mode 1, default clock 5 MHz)
- **Card/library model:** `ui/screens/nfc/nfc_sim.c` (saved library persisted in NVS)

## P2P transfer

The native Share screen and Companion consume the same
[P2P service](../nfc_p2p/README.md), with checked field/antenna/power cleanup.

## Profile inspection

The reusable [profile inspection service](../nfc_profile/README.md) uses native
loaders to identify compatible SD dumps without starting RF hardware. Companion
catalog integration is in progress.

## Shared poll timing

`nfc_poller_get_timing()` returns a synchronized guard/FDT/validation snapshot.
Each exchange takes one snapshot so a configuration change cannot mix old and
new timing fields midway through that exchange. Measured FDT reads also use the
same short critical section; no radio waits run while holding it. The initial
guard remains 0 µs. Configuration consumers must show the actual snapshot rather
than assume the native selector's historical Normal default was already applied.

## Architecture

```text
NFC UI -> manager / reader / listener / protocol service / APDU lab
       -> ST25R3916 core -> shared SPI bus
       -> RF frontend arbitration with native LF RFID
```

The APDU workbench provides bounded command/response history and optional SD
traces. DESFire, NFC-V, NDEF and FeliCa screens use the shared protocol laboratory.
Their presence in the UI is not a claim that every operation has passed physical
acceptance tests.

The protocol-service listeners for Type 4, DESFire identity, NTAG4xx identity
and FeliCa block for one RTOS tick every 10 ms of polling. `taskYIELD()` alone
keeps the priority-5 radio worker ready and cannot schedule the priority-1
system monitor on the same core. The Type 2 service and generic listener already
use periodic blocking. `python3 tools/nfc_api/test_emulation_scheduler.py`
checks the four production loops with nonblocking yield semantics, tick wrap,
cancellation and transport errors at three tick rates.

The 2026-12-01 synthetic Type 4 bench with Proxmark3 revision `9f1423553`
verified 36 exact APDU responses across three sessions, including the complete
310-byte NDEF message, CC/NLEN and four negative status responses per session.
The listener remained responsive for 12 seconds before the sessions and 35 seconds
afterward; BACK stopped its worker and cleanup confirmed the field was off.
An earlier 12-response transcript preceded a system-monitor watchdog reset and
does not establish stable emulation. This bench qualifies the synthetic read-only
profile and lifecycle; it does not qualify every Type 4 reader, writes, or the
other three listeners' physical interoperability.

## UI Suite (`ui/screens/nfc/`)

`ui_nfc_menu_open()` (`nfc_menu_ui.c`) builds the NFC menu. Selecting an item
switches to the matching screen via the `screen_id_t` enum in `ui_manager.h`.

| Menu item | Screen | File |
|-----------|--------|------|
| READ TAGS | `SCREEN_NFC_READ` | `nfc_read_ui.c` |
| SCAN / IDENTIFY | `SCREEN_NFC_SCAN` | `nfc_scan_ui.c` |
| EMULATE | `SCREEN_NFC_EMULATE` | `nfc_emulate_ui.c` |
| WRITE | `SCREEN_NFC_WRITE` | `nfc_write_ui.c` |
| CONFIGURATIONS | `SCREEN_NFC_CONFIG` | `nfc_config_ui.c` |
| SAVED | `SCREEN_NFC_SAVED` | `nfc_saved_ui.c` |
| BANK CARD | `SCREEN_NFC_BANKCARD` | `nfc_bankcard_ui.c` |
| DESFIRE | `SCREEN_NFC_DESFIRE` | `nfc_desfire_ui.c` |
| NFC-V / 15693 | `SCREEN_NFC_ISO15693` | `nfc_iso15693_ui.c` |
| ULTRALIGHT/NTAG | `SCREEN_NFC_ULTRALIGHT` | `nfc_ultralight_ui.c` |
| NDEF | `SCREEN_NFC_NDEF` | `nfc_ndef_ui.c` |
| FELICA | `SCREEN_NFC_FELICA` | `nfc_felica_ui.c` |
| SHARE (P2P) | `SCREEN_NFC_P2P` | `nfc_p2p_ui.c` |
| KEY DICTIONARY | `SCREEN_NFC_KEYDICT` | `nfc_keydict_ui.c` |
| APDU WORKBENCH | `SCREEN_NFC_APDU` | `nfc_apdu_ui.c` |

The dedicated emulate screen (`nfc_emulate_ui.c`, `SCREEN_NFC_EMULATE`) uses
saved MIFARE dumps. The legacy `SCREEN_CARD_EMU` entry opens that same native
screen rather than animating a simulated card. Read, write, scan, bank-card and
emulation screens each register their own stop handler with the screen manager,
so navigation or resource preemption stops the owning worker.
Native operations run in background services and publish results to the UI.
The protocol service also exposes owner-scoped start, status and nonblocking
cancel entry points for remote adapters. A non-null owner identity must remain
alive for the operation. Concurrent starts are rejected; only the matching owner
can cancel or read that session's snapshot. Completed results remain readable
until another start replaces the owner or the owner explicitly releases its session.
`nfc_protocol_service_release_owned` requests cancellation without waiting and retires
the owner when the worker finishes; an idle owner is retired immediately. Companion
disconnect uses release, whereas user Stop uses cancel to retain inspectable results.
A draining worker still blocks new operations and remains active for resource checks.
Native start/cancel/stop wrappers use a
private owner, so closing a native screen cannot cancel or wait on a remote
session. Task-creation failure clears ownership and permits a later start.
`nfc_protocol_service_start_read_owned` copies optional Plus, FeliCa Lite or
Ultralight AES credentials into the owned operation. Native candidates remain
unchanged. A scoped read without a supplied key does not inherit a native
candidate. The copy is erased before publishing worker completion (including
cancellation/error), or on task-creation failure. The remote Ultralight AES writer requires a successful file load by the same owner.
It copies that snapshot into checked PSRAM buffers, consumes the request once and
never reopens the source file. Target authentication uses the scoped workflow rather
than a previously entered native key. Ordinary user pages are written by default;
DataProtKey copying is separate and requires a known saved key. The browser resets
confirmation when that option changes. Native UID/lock/configuration exclusions,
cancellation and stop-on-error behavior remain. Completion means acknowledged
writes, not read-back verification; the screen asks the user to read the tag afterward.
Host admission, deterministic AES transport and browser tests cover this path;
physical and visual acceptance remain pending. Other staged configuration
setters remain local; remote adapters must retain exclusive workflow ownership
and complete retirement before issuing new work.
The `nfc_sim` model carries card metadata and saved-library entries.

The raw Classic dump reader holds an SD lease through open/read/close and rejects
read or close failures even when the byte count matches. Host fixtures cover
unavailable storage, truncated/oversized dumps and I/O errors; workflow fixtures
also cover cancellation before writing, progress snapshots and partial results.

Companion file-loaded NFC-V profiles also have owner-scoped mutable-listener
admission. It requires the same owner's completed file load and enables writes
only in the in-memory listener copy. Starting a listener clears stale result
validity before acquiring RF resources. A stopped mutable session can be saved by the same owner through
`nfc_protocol_service_save_v_owned()`. The shared Plus/NFC-V copy worker reserves
a collision-free `.session-N.nfc` path while holding the SD access lease through
reservation, serialization and cleanup, preserves the source and retains the
snapshot after failed persistence so the owner can retry. Success invalidates the
snapshot only after the save succeeds. HostLink START selector 40 starts mutable file emulation using the completed
load ticket; selector 41 saves its stopped session or retries a failed save. Each
accepted action returns a fresh ticket, rejects stale requests and preserves the
owner boundary. The WebUI exposes the same session-change checkbox for loaded Plus and NFC-V
files, then offers Save session copy after stopping. Saved NVS library profiles
remain read-only. Browser session and dialog tests cover load, stop, save and
retry after failed persistence. Ownership, persistence and native listener tests cover admission,
source preservation, failed close/write retries and memory behavior;
physical acceptance remains pending.

Saved NFC-V/SLIX library loading now has an owner-scoped service operation separate
from file loading. It copies selection metadata, validates the current NVS identity
and payload geometry in a checked PSRAM allocation, and publishes a read-only
listener profile only after successful validation. Cancellation and failures clear
the previous profile. Emulation requires the same owner's completed load. Host
fixtures cover ownership, changed entries, allocation failures and cancellation;
HostLink selector 39 accepts the selected 50-byte metadata record after the selector
byte. A fresh ticket identifies the load; explicit emulation changes to selector 21
using the same-owner completed load. The WebUI library exposes this action for
ISO15693/SLIX alongside Texkom, with progress and cancellation. Dispatcher, session
and dialog tests pass; visual and physical acceptance remain pending.

The Companion Classic 1K inspector can write an ordinary block after explicit
confirmation, using the existing authenticated block command and immediate read-back
verification. Manufacturer block 0 and sector trailers remain protected. Changing
the block, data or key clears confirmation; close waits for the request and antenna
cleanup, and copied credentials/data are erased even after failed requests. This
editor is distinct from the native whole-dump and NDEF text writer. The protocol
service now has owner-scoped dump/text operations with copied inputs, live progress
and cancellation forwarded to those native writers. HostLink START selectors 37
(raw dump filename, up to 109 UTF-8 bytes) and 38 (NDEF text, up to 512 UTF-8
bytes) return fresh operation tickets; embedded NULs and empty input are rejected.
The browser session API copies and wipes these requests, and never automatically
retries a lost write acknowledgement. The Classic write dialog selects a raw 1,024-byte .bin file through the shared
device picker or accepts NDEF text with a UTF-8 byte count. Both require fresh
confirmation after an input change, show native verification progress/results,
and drain cancellation before closing. Browser fixtures cover validation, confirmation and failed-reply
cleanup; physical/visual acceptance remains pending.

Companion archive copying uses the native validated archive exporter with exclusive
numbered-file creation and checked atomic storage. Command 0x16 shares the library
mutation ticket/status/stop flow and holds the SD lease until cleanup. Cancellation
before export prevents a write; once atomic export begins it finishes before release.
The original and saved-card links remain unchanged. A lost acknowledgement requires
refreshing the library rather than automatically repeating the copy. Host adapter and
browser lifecycle tests do not substitute for device acceptance.

Saved cards open their named action panel directly. Emulate copies that selection
before navigation and filters SD dumps by the complete UID and protocol family;
it never falls back to an unrelated card. BACK returns to the originating screen,
and the saved-card wallet retains its selected position. The emulation picker uses
the saved-library name as its card title, with the file name shown underneath
and UID/type as secondary details. Direct entry from the NFC menu refreshes the
library and exposes each matching saved name, including multiple aliases for
the same UID/protocol; it does not replace these names with an autogenerated
filename. Entry from Saved retains the selected alias. Dumps without a matching
library entry use the file stem. Multiple dumps for the same card remain
selectable by file name. Selecting a card without a
compatible dump shows an explicit missing-data message. Saving identification
alone does not create an emulatable dump. The emulation close hook releases both
its worker and refresh timer.

Deleting a saved card removes every readable dump with the same full UID and
protocol family from `/sdcard/nfc/dumps`, then its matching NVS library entries.
Classic `.bin` and per-dump `.keys` companions are included. Copies and aliases
of the same card are included; unrelated cards and shared key dictionaries are
preserved. The screen asks for confirmation and shows progress while the existing
protocol worker performs storage operations without acquiring RF. Reopening
Emulate scans the remaining files, so deleted dumps cannot reappear from a stale
library record. The Saved screen registers a close hook for its deletion worker
and refresh timer.

`nfc_library` owns this linkage; UI code does not unlink card files itself. A
mounted SD is required even for a library-only card, preventing hidden dumps from
reappearing after reinserting the card. Planning uses checked PSRAM allocations
and accepts at most 128 associated paths; exceeding that bound fails before any
mutation. SD/NVS errors are reported, including an incomplete deletion that must
be retried. This is not a power-loss transaction across SD and NVS. Binary/key
companions are removed before the identity document so retry retains the full
UID. Corrupt or unsupported files cannot be linked automatically: deleting such
a file from NFC Files removes only the selected file and says so explicitly.


### Event-driven input

Each screen registers a handler with `ui_input_set_screen_handler()` and reacts
to `input_event_t` events (`INPUT_ACTION_PRESS` / `INPUT_ACTION_REPEAT` for
`INPUT_BTN_UP/DOWN/LEFT/RIGHT/OK/BACK`). The central input pump only calls a
handler while input is unlocked and no modal overlay is up, so screens carry no
per-frame edge-detection of their own. Held UP/DOWN auto-scroll via the REPEAT
action.

### Rotation-aware layout

Screens size and place elements with the live logical dimensions from
`ui_metrics.h` (`ui_screen_w()` / `ui_screen_h()`), which follow
`lv_display_set_rotation` rather than the fixed 240 x 320 panel constants, so the
layout survives rotation (e.g. the read screen clamps its dump-list Y against
`ui_screen_h()` and the footer height).

### Shared visual kit (`nfc_ui_common`)

`nfc_ui_common.h` provides the common look used by Read / Saved / Write /
Emulate: an accent header + underline (`nfc_ui_header`), a credit-card-style
panel that renders a card (`nfc_ui_card_panel`), an expanding concentric-ring
"broadcasting field" animation (`nfc_ui_field_create` / `nfc_ui_field_tick`), and
fire-and-forget speaker cues (`nfc_ui_play_sound`: a rising blip on tag found, a
tick on save). The Identify screen animates a per-technology checklist
(NFC-A / NFC-B / NFC-F / NFC-V).

Owner-isolation validation: `python3 tools/nfc_api/test_protocol_ownership.py`
runs the production entry points under ASan/UBSan with a stubbed task creator.
It covers invalid owners, concurrent starts, foreign cancellation, native stop
isolation, completed snapshots, replaced sessions and allocation failure. It also
executes the production worker's terminal critical section for success, error
and cancellation to verify credential erasure and result publication. Acquisition
and physical cards are not exercised by this host fixture.

### Companion archive preview

The shared file picker opens text `.nfc` captures up to 64 KiB. Identity fields
and original text are displayed without claiming that a capture is complete.
**Download original** exports the already-read Blob byte-for-byte; it does not
reconstruct the file from preview fields or read the microSD a second time.
The button remains disabled until the complete file transfer succeeds and while
a mutation is pending. An invalid archive header reports a preview error but still
permits downloading the original or opening a confirmed deletion. A failed or
cancelled transfer never enables mutation controls.
**Delete capture** opens a confirmation explaining native linked deletion. For
recognized files, `nfc_library_delete_file` removes aliases and matching dumps
for the UID/protocol family; otherwise supported malformed/unrecognized files
are removed individually according to the native library rules. The original
preview closes only after the mutation dialog drains pending storage requests.
Companion command `0x1215` accepts filename length u8 followed by filename bytes
(maximum 127, `.nfc` only, no path separators or traversal), relative to the NFC
dump directory. It shares ticket/status/stop with rename and card deletion;
a mounted microSD lease is held until the internal-stack worker retires. No RF
operation can overlap this mutation. Host adapter tests exercise rejected paths,
resource contention, task failure, cancellation, deletion errors and stale tickets.
Closing/disconnecting releases the retained Blob; temporary download object URLs
are revoked after dispatch. Larger captures remain downloadable through Files.
Host test: `node --test firmware_c5/components/Applications/companion_web/tests/nfc_archive.test.mjs`.

### APDU session ownership

The APDU laboratory now reserves its owner and running marker before creating the
worker. `nfc_apdu_lab_start_owned()` rejects overlapping admission;
`nfc_apdu_lab_request_stop_owned()` requests cancellation without queue insertion
or a blocking wait. `nfc_apdu_lab_is_active_owned()` stays true until RF and
no-sleep cleanup completes. Task/queue allocation failure releases admission.
The existing native wrappers use a private owner, so a native screen close cannot
stop a future Companion-owned session. Cancellation is checked between activation
attempts and before queued APDU exchanges; an exchange already in the driver
still follows its native timeout.

`tools/nfc_api/test_apdu_ownership.py` exercises production admission/stop entry
points with mocked task/queue creation, including allocation failure, overlap,
wrong-owner stop, cleanup retention and a worker finishing before task creation
returns. It does not exercise the RF worker. Submission, status, history reads and history clearing also have owner-scoped
entry points. Command admission checks owner/running/cancellation and queues with
zero wait under the same critical section, preventing a stop/restart from inserting
an old command into a new session. Existing APDU risk classification and explicit
confirmation requirements are unchanged. Host tests cover wrong-owner access,
queue-full errors and submission after stop. Transport and the browser workbench
are still pending; these APIs alone do not expose a remote APDU feature.

### Classic dump page formatting

`nfc_mfc_dump_format_page` formats four blocks per page from a stable
`nfc_mfc_dump_result_t`, with block/sector numbers and trailer identification.
Unread bytes are `??`. Trailer Key A/Key B use the recovered-key flags and bytes;
masked zeros returned by a card are not presented as known keys. Access bytes
remain unknown when the trailer itself was not read. The function performs no
allocation, RF operation or storage access. Its caller owns synchronization and
must not pass a result while a worker is mutating it. Invalid bounds/geometry
return an error; insufficient output capacity clears the output instead of
returning a truncated page. The dump host fixture tests the last 4K sector,
unknown/known keys and all undersized output capacities with UBSan.
This formatter is a prerequisite for full-dump Companion inspection; the remote
session and browser adapter are not connected to it yet.

### Shared Classic dump loading

`nfc_flipper_file_load_classic_dump` is the shared loader used by the native
emulation screen. It dispatches `.nfc` to the existing complete Mini/1K/4K parser
and accepts exact 1024-byte raw dumps with the native 1K UID/ATQA/SAK and trailer
key mapping. Read errors, close errors and incorrect sizes clear the destination;
no card buffers are allocated by this function. Callers own their buffer placement
and lifetime. `tools/nfc_api/test_flipper_file.py` compiles production code with
address/undefined-behavior sanitizers and checks both formats, malformed `.nfc`,
raw truncation/trailing data and key extraction. Companion start selector 25 loads the selected dump through the same parser;
status selector 26 identifies emulation. The completed load must belong to the
same owner before emulation can start with a fresh ticket. The profile buffer is
in PSRAM; the listener takes a session copy and does not overwrite the file.
The protocol worker waits for listener cleanup on cancellation and reports an
unexpected listener exit as an error. `test_classic_profile_load.py` covers load
failure, cancellation, admission failure and delayed cleanup; protocol ownership,
HostLink dispatcher and browser tests cover the new selectors, binary file selection, load-before-emulate and closing the new listener ticket. The shared saved-capture host suite also passes with native LVGL in both orientations. Physical Classic
interoperability and the saved-profile dialog still need acceptance testing.

### Companion protocol reads and saved profiles

Saved MIFARE Plus SL3 profiles use start selector 27 and emulation status
selector 28. The existing Plus profile buffer remains in PSRAM and is shared
only within the serialized protocol service. The native loader retains unknown
blocks/keys as unavailable. Emulation uses the native read-only listener callbacks;
the worker retains the profile until listener cleanup finishes. A successful load
by the same owner is required, and listener failure is not reported as success.
`test_plus_profile_load.py`, the ownership/dispatcher fixtures and browser session
tests cover admission, publication, cancellation and new-ticket handling. The service also has `emulate_plus_owned(owner, allow_writes)`: the mutable
variant uses the native write callback against the in-memory profile, requires
a completed load by the same owner and retains ownership through listener cleanup.
The callback selection and owner rejection are covered by host fixtures. HostLink start selector 29 plus the four-byte completed-load ticket starts
mutable replay. Selector 30 plus its stopped-session ticket saves a new
`<source>.session-N.nfc` copy, shortening long source names at a UTF-8
boundary so the result stays within the Companion file-picker/load limit,
reserving a free name exclusively and checking
close/atomic serialization before reporting success. Failed saves retain the
snapshot for a same-owner retry; a running listener, foreign owner, stale ticket
or already-saved snapshot is rejected. `test_plus_session_save.py` covers
collisions, original-file preservation, write/close errors and success signaling.
The WebUI offers an explicit session-changes checkbox after loading Plus, then a
Save session copy action after stopping. Failed saves remain retryable; success
removes the action. Browser session tests cover fresh tickets, rejected active
saves and retries. If an acknowledgement is lost, Stop recovers the actual
owned-session ticket before permitting a retry; it never reuses the previous
load ticket. Visual and physical acceptance of these controls remain pending;
physical interoperability is not established by these host tests.

The service also exposes `write_plus_owned(owner, encrypted)` for a completed
Plus file load belonging to that owner. It consumes the loaded PSRAM snapshot
rather than reopening the source, uses the native ordinary-block writer and
preserves its UID/trailer/key exclusions. Admission rejects running work and
other owners; cancellation and native errors remain visible. Ownership and
loaded-write host fixtures cover this path. HostLink START selectors 31 (encrypted) and 32 (plain authenticated) consume
the completed-load ticket and return a new one. The WebUI exposes the transport
choice and requires explicit physical-write confirmation after loading. Close
and Stop drain the operation; results instruct the user to read back for
verification and distinguish cancellation from success. Dispatcher/session/dialog
fixtures cover admission, confirmation and cleanup; this is not physical write validation.

ST25TB ordinary-block writing is also available to Companion after a successful
read in the same owner session. START selector 33 carries the read ticket (four
little-endian bytes), block index and four data bytes. Admission copies the bytes
before starting the worker, rejects out-of-range blocks and consumes the read
state with a new ticket. The native writer compares the physical UID with the
last read and verifies written bytes by reading the block back. The WebUI requires
explicit confirmation and exact hexadecimal input; Stop/Close use the shared
cleanup path. Ownership, dispatcher, native writer and browser session tests cover
the contract; rendered controls and physical interoperability remain unverified.

The owner-scoped SLIX restore entry point `write_slix_owned(owner)` requires a
completed NFC-V file load by the same owner and consumes the loaded snapshot.
It does not reopen the source file. Native UID/geometry checks, locked-block
rejection, counter exclusion, cancellation and per-block read-back remain in
place. Remote restore uses only credentials carried by its loaded profile; it
never inherits passwords configured through the physical screen. Remote reads
without supplied credentials use no native candidates. Authenticated SLIX reads
accept five optional four-byte passwords (read, write, privacy, destroy and
EAS/AFI) as a copied, owner-scoped credential set. The mask accepts only bits
0–4; AES flags/keys cannot be combined with SLIX. Working credentials are wiped
by the existing completion/failure/release lifecycle. The native SLIX reader
automatically saves the resulting `.nfc` profile, including supplied passwords;
this capture is separate from global configuration. Browser inputs are cleared
after submission, technology changes, Close and disconnect. Clearing fields
before a read sends no password; it never changes card passwords. Native operations retain
the native password configuration. The selector rejects unowned sessions and
invalid password types. Ownership, credential-isolation and SLIX workflow
fixtures cover admission, credential origin and snapshot reuse.
HostLink START selector 34 consumes the completed-load ticket and returns a
new ticket. The browser offers a separate confirmed restore action after loading
NFC-V/SLIX, with status and shared Stop/Close cleanup. Non-SLIX files are rejected
by the native writer. Rendered controls and hardware validation remain pending.

Saved Texkom entries have dedicated `load_texkom_owned` and
`emulate_texkom_owned` service entry points. Loading copies the requested NVS
index and identity before worker creation, compares the loaded identity and frame
size, and validates the frame with the native encoder. The temporary full NVS
entry is explicitly allocated in PSRAM, wiped and freed; errors/cancellation do
not leave a usable previous profile. Emulation requires a completed successful
load by the same owner. Companion start selector 24 accepts exactly the selector
followed by the 50-byte saved-library metadata record. It returns a fresh ticket;
emulate (`0x24`) consumes the completed load ticket and returns a new ticket with
status selector 22. The library offers “Load for emulation” only for Texkom cards,
then requires a separate explicit Emulate action. Close uses the shared pending
operation cancellation/drain lifecycle. Browser and dispatcher fixtures cover
record snapshots, malformed input, busy operations and stale tickets; visual and
physical acceptance of the saved-card flow remain pending.
`tools/nfc_api/test_texkom_profile_load.py` covers production load publication,
identity mismatches and allocation/encoding/cancellation failures; the ownership
fixture covers copied input, concurrent requests and foreign-owner rejection.
These are host tests, not physical Texkom acceptance.

Authenticated NFC operations `0x20` (start), `0x21` (status) and `0x22`
(stop) use the owner-scoped protocol service. Start accepts one selector:
0 = Ultralight/NTAG, 1 = NDEF, 2 = ISO15693, 3 = FeliCa, 4 = DESFire,
5 = ST25TB, 6 = SLIX, 7 = NTAG4xx, 8 = Texkom, 9 = MIFARE Plus.
These selectors invoke native read operations; write and emulation operations are not
accepted by this endpoint.
Selectors 10–14 load saved Ultralight/NTAG, DESFire, FeliCa, NTAG4xx and Type 4
NDEF profiles respectively. Their payload is selector plus 1–109 UTF-8 filename
bytes without a NUL. The service additionally checks the full native path capacity
and confines selection to `/sdcard/nfc/dumps`; separators, traversal and line breaks
are rejected. File selection and worker admission are atomic under the service
lock. The selected profile's previous-valid flag is cleared before launching, so
failed loading cannot silently select the previous card. Task-creation failure
releases ownership. The native loaders retain their existing behavior, including
archive copies where applicable; this is stated in the WebUI. File reads run in
the existing worker, not the transport task. DESFire/FeliCa/NTAG4xx loaded results
support the same paged detail query as physical reads.

Selector 23 loads an NFC-V/SLIX `.nfc` file from the same confined directory.
The worker uses the native NFC-V parser directly into its existing PSRAM card
buffer; it does not allocate another internal-RAM card. Admission invalidates the
previous profile. Failure or cancellation wipes the partially loaded card and
keeps it unavailable for emulation. A successful load reports UID, block geometry,
AFI and DSFID. Operation `0x24` accepts this load ticket and returns a fresh ticket
with emulation status selector 21. File-backed NFC-V emulation is read-only and
does not overwrite the selected file. The browser exposes this as the sixth saved
profile type. Host tests cover load failure/cancellation, owner isolation and the
selector/ticket transition; physical NFC-V acceptance is pending.

Operation `0x24` starts emulation from a completed file-load ticket (u32). The
service atomically requires the same owner and a successful matching load; an
old profile cannot be selected after a failed load or a change of owner. A new
ticket is returned, with status selectors 15–19 matching the five loader types.
Stop and disconnect use the existing worker cancellation/cleanup path. Disconnect
invalidates the remote ticket and profile admission while retaining the active
worker marker until cleanup completes; a new connection must load its own profile. DESFire
and NTAG4xx retain their native identity-only emulation scope. This does not write
to a physical tag. A new load is required before another emulation attempt.

Operation `0x24` also accepts a successfully completed Ultralight (selector 0),
FeliCa (3), DESFire (4), SLIX (6), NTAG4xx (7) or Texkom (8) read from the same
owner. The new emulation ticket reports selectors 15, 17, 16, 21, 18 and 22
respectively. The service checks the previous operation and DONE state under its
lock; cancelled, failed, running and unrelated reads cannot reuse cached card
data. Generic ISO15693 reads do not create a SLIX emulation profile. The read
dialog exposes the action only after an eligible successful result and labels
DESFire/NTAG4xx as identity-only emulation. Another emulation requires another
successful read. Host ownership/dispatcher tests and browser session/dialog tests
cover these transitions; physical card acceptance remains pending.

Operation `0x25` separately writes a loaded Type 4 NDEF profile. It accepts its
completed load ticket, returns a new ticket and uses status selector 20. The
browser requires explicit confirmation to replace the target tag's NDEF message.
Admission checks the same owner and successful Type 4 load under the service
lock. The existing native writer checks tag capabilities and reads back the
message before reporting success. Cancel or transport loss stops through the
normal worker cleanup; a partially written tag is possible, so the UI does not
claim rollback. Other loaded technologies cannot use this operation.
The browser clears the previous ticket before admission so a lost reply can be
recovered using owner-scoped Stop without accidentally targeting the old load.

The Saved captures panel opens a shared microSD picker and an explicit profile
technology selector; it never asks for a typed path. Start is unavailable until a
file is selected. Status and cancellation reuse the ticketed read lifecycle. Host
fixtures cover every loader selector, copied filenames, malformed paths, lock
admission, task failure, UTF-8 encoding and close while load acknowledgement is
pending. Physical SD/profile acceptance remains pending.

For selectors 0, 3 and 9, Start also accepts an 18-byte payload: selector u8,
flags u8, then a 16-byte key. Flags must be 1 (key present), or 3 (key present
and secure read) for selector 0 only. The one-byte form uses no scoped key.
The browser provides an optional password field, clears it on submission,
technology change, close and disconnect, and wipes the encoded payload when the
transport request settles. JavaScript does not guarantee erasure of immutable
strings. Firmware request copies are wiped after dispatch; the service retains
its own copy until the worker ends. Keys are not added to result/status messages.
These reuse native read workflows, including their existing dump persistence;
they are not emulation or write commands. Start returns a nonzero little-endian
u32 ticket. Status and Stop accept that ticket; Stop also accepts an empty
payload for session cleanup. A stale ticket is rejected.

The 492-byte status response contains ticket u32 at offset 0, running u8 at 4,
native state u8 at 5 (idle/running/done/error/cancelled = 0–4), selector u8 at 6,
line count u8 at 7, error i32 at 8, a 32-byte NUL-terminated heading at 12,
then seven 64-byte NUL-terminated result lines at 44. All integers are
little-endian. Unused text bytes are zeroed. Results are copied from the
service's synchronized snapshot and remain available until replaced by a new
operation.

Start rejects active RF capture or NFC library mutation. While a protocol worker
is active, other NFC/RFID Host Link commands return busy. Disconnect requests
nonblocking cancellation and keeps Companion retirement pending while that
worker is running. Cancel acknowledgement does not mean cleanup is complete;
poll until running is false.
Completed DESFire, FeliCa and NTAG4xx reads also expose native detail pages through
`SPI_ID_NFC_PROTOCOL_PAGE` (`0x1223`). Request: capture ticket u32 and page u16,
little-endian. Response: ticket u32, page u16, page count u16, then a terminated
UTF-8 string (maximum 768 bytes including NUL). Out-of-range pages, replaced
captures and incomplete reads are rejected; active RF/storage operations return
busy. The WebUI shows Previous/Next controls after loading details and serializes
page queries with Close/disconnect. This endpoint uses the native formatters;
it does not load unrelated saved profiles or initiate RF operations.
 The WebUI NFC page exposes these readers through the Protocol readers panel.
Choose a technology and explicitly start Read tag; the dialog displays the native
heading/result lines as literal text. Refresh retries a failed status query.
Stop and Close poll until the worker finishes, retaining retry controls when
cleanup takes too long. A lost start acknowledgement uses the session Stop
operation to recover without starting a second read. Disconnect drains the
outstanding request before returning to navigation. Opening the panel alone does
not start RF. The browser has no protocol-specific write or emulation controls
through this adapter.

`python3 tools/host_link/test_nfc_protocol.py` checks the production dispatcher
with ASan/UBSan, including busy conflicts, malformed requests, tickets, bounded
result serialization, failed starts and asynchronous cancellation.

### Companion Classic block inspector

The WebUI Classic 1K inspector reads one authenticated block through the existing
Host Link RF adapter. Closing waits for pending work and antenna cleanup; cleanup
failure keeps the dialog retryable. Disconnect immediately clears the entered
Key A, disables controls, ignores late block data and waits for the outstanding
request before releasing the dialog. The copied request key is wiped on success
and failure. Device-side Companion retirement remains responsible for RF cleanup
after transport loss; browser closure is not evidence that the antenna is idle.

### Companion library deletion

The WebUI saved-card inspector offers a confirmed deletion using the same
`nfc_library_delete_card()` workflow. It submits the selected 50-byte library
record; the P4 rechecks its index, full UID, protocol and name before scheduling
storage work. Listing/other NFC commands are busy while this mutation runs;
RF work already active rejects admission. The SD lease is retained through the
whole operation, including failure cleanup. This transient worker has a 6 KiB
internal stack because NVS writes may disable caches; bulk deletion planning
remains in the native library's checked PSRAM allocation.

NFC category operations: `0x11` starts deletion (50-byte record, nonzero u32
little-endian ticket); `0x12` queries a four-byte ticket; `0x13` requests cleanup
with that ticket or an empty payload for the current session if the start reply
was lost. Status is six bytes: pending u8, cancellation-requested u8, signed
little-endian error i32. Cancellation can prevent a not-yet-started mutation;
changes already made are not rolled back. Disconnect keeps Companion retirement
waiting for the worker instead of freeing ownership early. The browser drains
pending requests, retains cleanup retries on failure and refreshes the library
before another deletion. Partial failure is never shown as successful deletion.

The native worker fixture covers stale identities/tickets, RF/SD contention,
worker allocation failure, cancellation, failed deletion and lease release with
ASan/UBSan. Browser tests cover confirmation, lost replies, cleanup retries and
disconnect. These are host tests, not card/device acceptance.

### Card/library model (`nfc_sim`)

`nfc_sim.c` is the shared card record (`nfc_sim_card_t`: name, type, UID, ATQA,
SAK) plus a saved "library" (up to `NFC_SIM_MAX_SAVED` = 16 cards) persisted in
NVS. It does not seed demo cards. Names retain the vault's 31-byte capacity;
a successful save updates the result title. A name belonging to another card is
rejected, and saving the same identification under its existing name preserves
any richer payload already in the vault. `nfc_sim_random_card` and
`nfc_sim_make_card` create explicit editor templates; UID formatting uses
`DE:AD:BE:EF`. Name resolution uses a refreshed library snapshot and leaves
ambiguous aliases unresolved.

## NFC Stack (`Applications/nfc/`)

The stack is a full reader/emulator implementation that targets the ST25R3916.

### Manager (`nfc_manager`)

A scan-task state machine over the driver:

```c
typedef enum {
  NFC_MANAGER_STATE_IDLE, NFC_MANAGER_STATE_SCANNING,
  NFC_MANAGER_STATE_READING, NFC_MANAGER_STATE_EMULATING,
  NFC_MANAGER_STATE_ERROR, NFC_MANAGER_STATE_COUNT
} nfc_manager_state_t;

hb_nfc_err_t nfc_manager_start(nfc_manager_card_found_cb_t cb, void *ctx);
void nfc_manager_stop(void);
nfc_manager_state_t nfc_manager_get_state(void);
```

Hardware must be pre-initialized with `highboy_nfc_init()`. The card-found
callback delivers an `hb_nfc_card_data_t`.

### Scanner / Reader / Listener

- `nfc_scanner` (`nfc_scanner_alloc/start/stop`) polls the field and reports the
  detected protocol list (`nfc_scanner_event_t`, up to
  `NFC_SCANNER_MAX_PROTOCOLS` = 4).
- `nfc_reader` implements the concrete read/write flows:
  `mf_classic_read_full()` (dumps all sectors into the global emulation card
  `s_emu_card`), `mf_classic_write_all()` (writes data blocks back, trailers
  guarded), `mfp_probe_and_dump()` (MIFARE Plus), `mful_dump_card()`
  (Ultralight), and `t4t_dump_ndef()` (Type 4 NDEF).
- `nfc_listener` starts card emulation from generic card data
  (`nfc_listener_start`) or from a pre-loaded MIFARE Classic dump
  (`nfc_listener_start_emu`).

### Persistence (`nfc_device`, `nfc_store`)

- `nfc_device` stores MIFARE Classic card profiles (with keys) in NVS namespace
  `nfc_cards`, up to `NFC_DEVICE_MAX_PROFILES` (8), with an active-profile
  selector for emulation and legacy generic-card wrappers.
- `nfc_store` stores generic card entries (name, protocol, UID, ATQA, SAK, and a
  protocol-specific payload up to `NFC_STORE_PAYLOAD_MAX` = 2048 B) in NVS, up to
  `NFC_STORE_MAX_ENTRIES` (16), plus NTAG/Ultralight pack/unpack helpers.

### Ultralight / NTAG reader unlock

The Ultralight screen reads recognized EV1 and NTAG21x profiles into typed `.nfc`
files under `/sdcard/nfc/dumps`. Unknown trailing pages are `??`, with an explicit
`Pages read` count; they are not treated as zero-filled valid memory. Partial
emulation rejects requests touching unavailable pages. AES, Ultralight C and
I2C profiles retain their separate authentication paths.

Controls after a recognized read: OK reads the card, RIGHT waits up to 60 seconds
for a reader's PWD_AUTH, LEFT emulates the captured memory, UP clears the RAM
session, DOWN loads a saved filename. Before a read, LEFT loads a saved file.
BACK cancels a running operation or exits. Closing the screen clears volatile
password candidates; saved files remain.

A captured PWD_AUTH is a candidate, not verified access. A subsequent OK read
checks UID and version before sending it once to the physical card. Rejection
consumes the candidate and never starts a password search. A valid PACK with CRC
and a complete memory read are required to save an authenticated profile. PWD
and PACK pages are masked on real cards, so verified values are placed into the
saved copy with explicit known-secret flags. No write is sent to the original.
Full emulation permits writes/counter changes only in its RAM copy and saves
changes to a new file when stopped; partial and reader-unlock sessions reject
writes. Reader acceptance remains a separate hardware test, especially when a
reader uses writable counters, backend state, or never sends PWD_AUTH.

USB diagnostics use `nfc ul read|unlock|emulate|status|stop`. They run the same
worker as the screen, without printing the captured password. Files containing
verified credentials should be handled as private card backups.

References: [Flipper reader unlock](https://docs.flipper.net/zero/nfc/unlock-with-password)
and [NXP MF0ULX1](https://www.nxp.com/docs/en/data-sheet/MF0ULX1.pdf).
Host tests cover partial-file round trips, unavailable-page rejection, bounded
PWD frames, UID/version matching, one-shot authentication and PACK preservation.
The four-bit ACK/NACK path uses the bounded passive RMT transmitter, prepared
before target mode, and propagates transmit failures. Byte-oriented replies
continue through the FIFO. A host test exercises the production short-reply
function, nibble masking, AES session reset and failure propagation.

On prototype 0201891B (16 November 2026), the physical MF0UL1101 read recovered
16 of 20 pages, the signature and three counters. All 64 available memory bytes
matched both the Proxmark reference and its subsequent read of High Boy
emulation. A synthetic PWD_AUTH sent only to the emulator was captured as an
unverified candidate and then cleared; this did not unlock the physical card.
The corrected unavailable-page response was decoded as `00(4)` without the
previous long parity-error stream. Repeated exchanges still showed missed
responses and one failed selection, so reader compatibility is not yet accepted.
The original reader's password, protected pages and acceptance remain unverified.

A complete Flipper v4 profile can include recovered PWD/PACK in its last two
pages. The current loader requires explicit `Highboy known secrets` metadata
before enabling password emulation; `Pages read` alone does not establish that
masked secret bytes are known. For the tested 20-page import, a separate copy
retained all source fields/page bytes and added the known-secret flags for the
nonzero credentials already supplied by the Flipper file. This is file import,
not physical-card authentication by High Boy; retain the unchanged source backup.

### Card families / protocols (`protocols/`)

| Family | Directory | Notes |
|--------|-----------|-------|
| Common | `common/` | APDU, crypto, RF, tag, ISO-DEP TCL layer |
| ISO 14443-A | `iso14443a/` | anti-collision, ISO-DEP, poller, NDEF, T4T + T4T emulation |
| ISO 14443-B | `iso14443b/` | reader / ISO-DEP; no integrated target emulation |
| ISO 15693 (NFC-V) | `iso15693/` | reader + emulation |
| FeliCa (NFC-F) | `felica/` | reader + emulation |
| EMV | `emv/` | bank card / payment applications |
| LLCP / SNEP | `llcp/` | limited initiator link + SNEP exchange; no DEP chaining |
| MIFARE | `mifare/` | Classic reader/writer/emulator, Ultralight, Plus SL3, DESFire reader/identity-only emulator, crypto1, `mfkey`, key cache/dictionaries; legacy `mf_nested` returns unsupported |
| Topaz / Type 1 | `t1t/` | low-level reader/writer and generic `nfc_tag` path; no integrated application discovery or target emulator |
| Type 2 | `t2t/` | Type 2 tag emulation |

The supported protocol identifiers are enumerated in
`highboy_nfc_protocol_t` (`highboy_nfc_types.h`): ISO14443-3A/-3B/-4A/-4B,
FeliCa, ISO15693, MIFARE Classic / Ultralight / Plus / DESFire, ST25TB, and SLIX.

### NFC-B activation and capability boundary

The reader consumes the ordinary ATQB frame including its `50` response byte and
CRC-B, then stores PUPI, application data and three protocol-information bytes.
FSCI is taken from protocol byte 2 and FWI from byte 3; FSC=256 is retained.
ATTRIB selects ISO-DEP at 106 kbit/s with parameters `00 FSDI 01 CID`, validates
the returned CRC-B/CID, and rejects cards that do not advertise ISO-DEP. The
ordinary ATQB parser does not accept the optional extended response layout.

`python3 tools/nfc_api/test_type_b_activation.py` exercises production functions
against independent synthetic ATQB/ATTRIB vectors, the Proxmark3 `9f1423553`
simulator's published ATQB and CRC-B bytes, invalid lengths, CRC errors,
CID mismatch and FSCI/FWI boundaries. Separate vectors check PICC R(ACK) with
the current transmitted block number, distinguish `F2` WTX from DESELECT and
reserved S-blocks, and check `N=4` plus all fifteen `n5` slot markers for 16-slot
anticollision. This is a host protocol regression, not physical NFC-B acceptance.
RF qualification must record the baseline firmware, reader/target firmware and
actual over-the-air exchange separately.

The 2026-12-01 post-patch synthetic Proxmark3 bench returned no NFC-B identity
in ten scans; NFC-V likewise returned no identity in ten scans. Both frontend
initialization logs were present, but each target exchange timed out with TXE
set and RX FIFO empty. No received ATQB or inventory payload reached the parsers.
The reference traces were also empty. These results leave physical interoperability
unqualified and do not establish which device failed; the NFC-B parser corrections
remain host-verified. A useful next test is a separately bounded PM3 passive capture
of High Boy's REQB/inventory frames and CRC, followed by a reference target whose
RF response has been independently demonstrated.

The disconnected `iso14443b_emu.c` source is not an implemented NFC-B target:
its `MODE=0x90` selects a target-mode combination forbidden by ST's datasheet,
and no integrated listener calls it. The ST25R3916B provides native NFC-A and
NFC-F passive targets. NFC-V here uses a separate transparent transport; it does
not imply an equivalent NFC-B transport. ST25TB also has no saved-card emulator.

Primary references: [ST25R3916B DS13541, tables 23–25](https://www.st.com/resource/en/datasheet/st25r3916b.pdf),
[ST RFAL NFC-B wire layout](https://github.com/stm32duino/NFC-RFAL/blob/8926e585ae7966c8f6e9f8a784a31d0657188174/src/rfal_nfcb.h),
[ST RFAL ISO-DEP block processing](https://github.com/stm32duino/NFC-RFAL/blob/8926e585ae7966c8f6e9f8a784a31d0657188174/src/rfal_isoDep.cpp),
[Flipper official NFC-B activation](https://github.com/flipperdevices/flipperzero-firmware/blob/be4fb60ebd1a37e6c7217093f7038694196e1723/lib/nfc/protocols/iso14443_3b/iso14443_3b_poller_i.c).

### Classic nonce and passive transmitter fixes

`nfc_poller_classic_nonce()` is a dedicated initial AUTH exchange. The command
still transmits CRC-A, but its four-byte nonce response has no CRC. Only the
CRC-error indication is ignored for that exact response; timeout, collision,
parity/framing errors, FIFO overflow and partial final bytes remain failures.
The general transceive path retains strict error checking. This matches the
special response handling in the fork's Classic poller without weakening other
protocols.

Passive transparent TX allocates its RMT channel with the configured MOSI GPIO.
ESP-IDF v6.1 rejects GPIO -1 at allocation. Allocation saves the RMT output signal
and restores MOSI to SPI while holding the shared-bus and device locks. Only the
actual passive response routes MOSI back to RMT; cleanup restores SPI.

Regression commands:

```sh
python3 tools/nfc_api/test_nonce.py
python3 tools/nfc_api/test_transparent.py
```

### Fork parity status

Reference checkout: `flipperzero-firmware-wPlugins`, commit
`13ed5ca8d82cbe6c681e27f0a5e1200a2c0f03ae`. Protocol names alone do not establish
feature parity. Full toolkit equivalence has **not** been implemented or validated.

| Fork family | TentacleOS status / remaining work |
|---|---|
| ISO14443-3A/3B/4A/4B | Native polling and ISO-DEP exist; command and recovery coverage still needs differential testing |
| Classic | Reader, writer and emulator exist; complete Mini/1K/4K Flipper `.nfc` import and complete Classic export implemented; nonce and RMT allocation regressions fixed; repeated target authentication/read validated on a local 1K fixture; native complete Mini/1K/4K reads checked against public fixtures, broader compatibility pending |
| Ultralight | Reader plus Type 2 target; original Ultralight, EV1 11/21 and NTAG213/215/216 Flipper replay integrated; signature, counters, tearing flags, VCSL, NTAG ASCII mirror and AUTHLIM implemented; AES saved-file authentication/CMAC/RID and Type 2 session-copy persistence implemented; bounded NTAG I2C saved-profile replay integrated, without external I2C host behavior; full security/physical parity remains unverified |
| Plus | Native SL3 poller and listener, First/NonFirst authentication, MAC/encrypted multi-block reads, protected RAM writes and Flipper session-copy export integrated; administrative commands, complete access-condition parity and physical interoperability remain unverified |
| DESFire | Structured application/file reader, typed v4 persistence, detail pages and saved identity emulation implemented; authenticated application emulation is outside the fork baseline; physical interoperability pending |
| FeliCa | Structured Standard/Lite reads, known-key Lite authentication, typed files and saved-profile listener; synthetic identity observed in 7/10 cold-start and 19/20 post-warm-up CLI scans; memory and listener RF validation pending |
| ISO15693 / SLIX | Full ordinary-memory reads saved within library capacity; SLIX session/password authentication, privacy unlock, SLIX2 protection info and signature retrieval implemented; transparent IRQ/RMT ISO15693/SLIX listener and read-only saved-card/Flipper-file replay implemented; RF interoperability remains unverified |
| ST25TB | Ordinary blocks and system/OTP block saved; confirmed ordinary-block writes with UID check and read-back implemented; OTP programming is not exposed |
| NTAG4xx | 28/29-byte version identification, typed profiles, details and ISO-DEP identity replay; RF validation pending |
| Type 4 | Type 4A NDEF read, confirmed write/read-back, typed persistence and saved NDEF listener are integrated; bounded mapping 2.0 scope; synthetic read-only NDEF emulation and lifecycle checked with PM3, broader physical interoperability pending |
| EMV | PPSE, PDOL/GPO, AFL records, metadata/counters/logs, typed fork-compatible files and paged bank-card UI; RF validation pending |
| Texkom | Transparent RMT receive, TK13/TK15/TK17/MMBIT codecs, library persistence and passive transmit implemented; physical RF validation remains pending |

The [functional comparison of DESFire, FeliCa, NTAG4xx, Type 4 and EMV](FORK_COMPARISON.md)
records the audited call paths, fork scope, persistence gaps and acceptance criteria.
It also identifies valid Type 4 files rejected by generic duplicate-key validation.
The comparison is complete for those families; implementation parity is not. Host
tests cover named regressions, not this entire parity matrix.

### Classic Flipper files

The emulation browser accepts complete Classic `.nfc` files in
`/sdcard/nfc/dumps`, with arbitrary basenames. Existing `mf_*.bin` 1K dumps
remain supported. Flipper file versions 3 and 4 with Classic data format 2
support Mini, 1K and 4K, including four- and seven-byte UIDs. ATQA is converted
from the file's display order into the radio's byte order. Sector trailers use
four blocks below sector 32 and sixteen blocks thereafter.

The loader validates metadata, unique block indices, exact block sizes and
complete geometry before exposing a card to the listener. Unknown bytes (`??`),
missing/duplicate blocks, unsupported versions/types, oversized data lines and
unsupported UID lengths are rejected; they are never filled with invented data.
Comment lines are consumed completely even when longer than the data-line
buffer, as in Flipper's standard Classic export. Continuation chunks count toward
the bounded input budget, and comment text cannot become a parsed data field.
An invalid file clears the output profile and is omitted from the emulation list.
The existing native binary format cannot preserve a seven-byte UID or ATQA/SAK;
use `.nfc` for those cards.

Saving a complete Classic 1K read with both keys known for all sectors now also
writes a companion `.nfc`, retaining the `.bin` and `.keys` outputs. The export
uses the acquired UID/ATQA/SAK and reconstructed keys. It refuses to overwrite an
existing `.nfc`; failed writes remove only the new partial file. Reads with unknown
keys retain the existing binary/key-report behavior and do not claim a complete
Flipper export. The public export API also supports complete Mini/4K profiles.
Both formats may appear in the browser when a dump has both extensions.

`python3 tools/nfc_api/test_flipper_file.py` compiles the production file module
with ASan/UBSan and checks geometry, large-sector key offsets, UID/ATQA, export
round trips, overwrite protection and malformed/incomplete files. The local 1K
RF bench scope is recorded under Classic emulation transport below; other imported
geometries still require board testing. Import does not add 1K EV1/2K support or
implement the missing listeners in the parity table.

### NFC-V transparent listener

The NFC-V/SLIX worker now receives reader modulation on the ST25R3916 IRQ pin,
following the transport architecture in the local Flipper fork. It does not use
the legacy FIFO target emulator. `hb_nfc_v_rx` timestamps GPIO edges into a
bounded ISR ring; `hb_nfc_v_codec` reconstructs fc/128 samples and decodes
1-of-4/1-of-256 requests and standalone EOF slot markers. Partial, malformed and
overflowed frames are discarded. Acquisition waits 10 ms for a new request and
bounds an active capture to 250 ms; very long 1-of-256 requests are not supported.

`hb_nfc_spi_target_v_exchange` owns the SPI bus continuously from entering
transparent mode through capture, protocol processing and the RMT reply. The
callback cannot access SPI or block. Responses include CRC and use high/low-rate
single-subcarrier waveforms, including the doubled rates for Fast Inventory Read. The nominal response deadline is 319 microseconds
after the EOF edge; a callback more than 50 microseconds late drops the response.
Routing and ownership are restored on errors. Failed RMT shutdown prevents buffer
reuse until cleanup succeeds. The worker reserves the shared NFC/LF frontend,
keeps the local RF transmitter off and resets protocol sessions on field loss.

The ISO15693 listener implements inventory masks and 16 slots, addressing,
selection, quiet/reset, system information, ordinary block reads/writes/locks,
security status, AFI/DSFID operations and deferred Option acknowledgments.
SLIX supports random challenges, authentication using supplied passwords, privacy,
password changes, protection checks/configuration, NXP system information and
stored signature responses. State changes affect session RAM; mutable file sessions
can explicitly save a new copy through the emulation screen. Unsupported commands
return protocol errors; dual subcarriers and protocol extensions are unsupported.
SLIX2 now includes the block-79 counter, EAS commands A2–A7, password lock B5,
64-bit protection BB, page-protection lock B7, authenticated virtual destroy B9
and persistent quiet BC. EAS alarms support ID masks and Option acknowledgments.
Counter reads bypass page protection; increment/preset enforce their separate
password rules. Persistent quiet survives short field interruptions; this emulator
uses a deterministic two-second expiry, not an analog retention model.
Implementation follows the [NXP SL2S2602 Rev. 4.2 datasheet](https://www.nxp.com/docs/en/data-sheet/SL2S2602.pdf),
including corrections where the fork has placeholder handlers.

Inventory Read/Fast Inventory Read A0/A1 support UID masks, 16 slots,
addressed/selected access, UID truncation, extended EAS/data/quiet options and
high/low double-rate replies. Legacy inventory-page variants remain unsupported;
multiple-block writes are rejected for SLIX. The wider family parity matrix above
remains applicable; these additions do not complete it.

Saved native NFC-V/SLIX entries now open the listener from the library. Their v1
format lacks access metadata, so replay is read-only. The emulation browser also
imports Flipper v4 `ISO15693-3` and `SLIX` `.nfc` files from `/sdcard/nfc/dumps`.
It checks UID byte order, geometry, complete memory/security data, duplicate
fields and optional password/protection/signature metadata. Missing passwords
remain unknown. `AcceptAllPasswords` is not accepted. In the emulation browser, OK starts read-only replay; RIGHT starts NFC-V with
session-only RAM writes. The status label distinguishes these modes. Closing and
reopening reloads the original file, including after virtual destroy. Credentials
and mutations are never written back to the dump.

Optional High Boy metadata fields preserve details absent from the fork format:
`EAS Enabled`, `EAS ID` (two hex bytes), `EAS Protected`, `AFI Protected`,
`Password 64`, and `Password Locks` (five 00/01 bytes, read/write/privacy/destroy/EAS).
The four EAS fields must appear together. Without them EAS is unavailable rather
than inventing the original tag's state. Booleans use `true`/`false`; duplicate,
partial and malformed metadata are rejected.

Host checks: `test_v_codec.py`, `test_v_rx.py`, `test_v_listener.py`,
`test_v_file.py` and `test_transparent.py` in `tools/nfc_api` cover edge decoding,
long quiet intervals, malformed frames, ring overflow, CRC, slot scheduling,
password/protection state, EAS masks/locks, counter authorization and wrap,
persistent-quiet expiry, virtual destroy, inventory-read response layouts,
all four waveform rates, file validation and bus cleanup with ASan/UBSan.
These do not establish physical interoperability: IRQ polarity, ISR latency,
clock drift and actual RMT frame-delay timing still need measurement on High Boy.
The 250 ms bound also limits cancellation latency during active capture.

### ST25TB ordinary-block writing

After a successful ST25TB read, RIGHT opens a hexadecimal input in the format
`BB:DDDDDDDD` (block address followed by four bytes in wire order). Submitting
this input only stages the operation. The screen shows the pending block/data;
OK writes it and BACK cancels it. The worker reselects the tag and compares all
eight UID bytes with the last read before transmitting anything destructive.

Write commands are sent once, without automatic retry. ST25TB does not ACK a
write: the expected receive timeout is followed by at least seven milliseconds
of programming time and a CRC-checked read-back. Success requires an exact byte
match. A timeout by itself never means success. After writing, rescan to save the
updated memory. A stopped write requires a rescan because cancellation cannot
undo a command already sent. Block bounds come from the detected card; the
system/OTP block `FF` is excluded from this ordinary-memory editor.

`python3 tools/nfc_api/test_st25tb_write.py` covers command bytes, staging,
one-shot execution, tag mismatch, cancellation before write, bounds, unexpected
responses, read-back mismatch and injected transport failures.
`test_st25tb_write_ui.py` checks that staging does not write, BACK cancels, OK
executes once, and a timer refresh cannot hide pending confirmation. Physical write
acceptance remains to be tested with a supported tag.

### Reader validation and additional protocol screens

The NFC protocol menu includes dedicated ST25TB, ICODE SLIX and NTAG4xx
readers. These are read-only operations using the existing exclusive NFC worker
and its cancellation/field-off lifecycle. Their current scope is:

| Screen | Implemented reading | Limits |
|---|---|---|
| ST25TB | Initiate, chip-ID select, UID, geometry, ordinary blocks and system block FF; saved in NFC library | Fails without saving if any block is missing; RIGHT stages an ordinary-block write with confirmation; OTP writing is excluded |
| ICODE SLIX | Inventory, complete memory/security capture to `.nfc`, SLIX2 protection/signature, supplied passwords by purpose, confirmed data restore with readback | Signature retained but not cryptographically verified; restore requires matching UID/geometry and does not change keys, locks or the SLIX2 counter; RF validation pending |
| NTAG4xx | NXP GetVersion identification and Type 4 NDEF reading | Protected NDEF requires credentials; successful version identification is reported even when the optional NDEF capability file is unavailable |

The local `flipperzero-firmware-wPlugins` readers were used to check wire
commands and identification. This is not feature parity with all Flipper
pollers/listeners. Texkom now uses transparent MISO capture instead of the
FIFO reader path; its UI exposes reading and passive emulation.

Reader error handling now rejects malformed or oversized frames rather than
reporting truncated success. In particular:

- Classic verifies the card authentication answer and encrypted parity. Ordinary
  block reads retry once after reselection and authentication; cached key B also
  reads blocks left unread by key A. Seven-byte UIDs use their final four bytes
  for Crypto1 initialization.
- ISO-DEP bounds chaining and WTX, checks block sequencing, rejects response
  buffer overflow, and returns failure for interrupted chains. Type 4 reads
  validate the supported capability-container layout and NDEF file bounds.
- FeliCa uses Polling request/response codes 00/01 and validates frame length,
  returned IDm, status and block counts before copying data.
- ISO15693 checks response CRC and optional system-information bounds.
- Ultralight validates read/PACK CRCs and address limits; Ultralight-C uses
  status-prefixed authentication replies and the AF continuation command.
- DESFire emits correctly sized empty native APDUs and bounds additional-frame
  responses. EMV BER-TLV traversal has a fixed nesting bound. Type 1 reads reject
  receive overflow and FIFO read failures.

Host regression checks (ASan/UBSan) are available via:

```sh
python3 tools/nfc_api/test_classic_auth.py
python3 tools/nfc_api/test_iso_dep.py
python3 tools/nfc_api/test_readers.py
python3 tools/nfc_api/test_new_readers.py
```

These check authentication faults, malformed/chained ISO-DEP responses,
FeliCa wire framing and ST25TB read sequences. They do not establish RF timing
or interoperability with physical cards. Validate each family on hardware,
including removal/re-presentation, interrupted reads, repeated reads without
reopening the screen, and returning to another protocol after cancellation.

### Texkom and persistent memory reads

The Texkom screen captures rising-edge intervals through RMT RX on the configured
SPI MISO pin. RX uses a static DMA buffer, bounded 20 ms captures and restores the
SPI routing and ST25 registers on exit. TK13/TK15 pair decoding, TK17 pulse-ratio
decoding and MMBIT use their respective checksum rules. Capture failures do not
publish a decoded card. The worker retries bounded captures and supports cancellation.

A valid eight-byte frame is saved to the NFC library. RIGHT on the read screen
emulates the last successful read; selecting a saved Texkom entry and choosing
Emulate loads and validates that entry, including after reboot. Passive transmission
uses RMT on the board's configured MOSI pin, 64-carrier-cycle high pulses and
protocol-specific low intervals. The worker restores registers and releases the
field/no-sleep resources on stop or failure. These are implementations awaiting
physical tag/reader validation, not an RF interoperability claim.

SLIX RIGHT accepts eight hexadecimal digits in wire byte order, optionally prefixed
with `r:` (read), `w:` (write), `p:` (privacy), `d:` (destroy authentication) or
`e:` (EAS/AFI). An unprefixed password retains the privacy behavior. Entries
accumulate by purpose; OK reads, UP clears all credentials, and leaving the screen
clears the working credentials. Get Random Number / Set Password authenticates
only; it does not replace keys or execute destroy. Failed authentication aborts
the operation and passwords are never logged.

Successful reads save `/sdcard/nfc/dumps/slix_<UID>_<index>.nfc`, including memory,
block security status, confirmed passwords, and SLIX2 signature/protection/lock
metadata. These files can be selected by the existing NFC-V/SLIX emulation picker.
Treat exported dumps as sensitive: they contain any supplied passwords confirmed
by the tag. Unknown passwords and unreadable EAS state are not fabricated.
A failed or cancelled read does not publish a partial dump. Legacy native v1
library entries remain importable; new SLIX reads use the richer file format.

DOWN stages restoration from a dump filename (empty selects the last successful
read). OK explicitly confirms the write; BACK cancels it. The physical tag must
match the saved UID and geometry. Enter target passwords with RIGHT before staging
if needed; credentials from the source file are not implicitly applied. Restore
skips identical blocks, checks target locks before changed blocks, writes one
block at a time and verifies it by reading back. It stops at the first failure
without replaying an uncertain write and reports verified blocks. Passwords,
AFI/DSFID, protection settings, locks and the SLIX2 counter block 79 are not written.
Interrupted restoration can leave earlier blocks changed. Host tests cover these
paths; physical RF interoperability remains to be validated on the board.

The native NFC library payload contracts added here are:

- Texkom: the validated eight-byte wire frame. TK13 and TK15 have the same stored
  frame format and use the TK13 waveform when reloaded, as in the reference fork.
- ST25TB v1: version byte, little-endian 16-bit block count, block-size byte (4),
  four-byte system/OTP block, then ordinary blocks in address order.
- ISO15693/SLIX v1: version byte, little-endian 16-bit block count, block-size byte,
  DSFID, AFI, IC reference, reserved zero byte, then ordinary blocks. Block lock
  statuses, signature and vendor-specific metadata are not part of this payload.

Saved NFC-V entries open the read-only transparent listener. Saved ST25TB entries
still show an unavailable message for emulation instead of opening a Classic dump.

The library has a 2048-byte payload limit. Geometry that exceeds that capacity,
short blocks, cancellation and any failed block prevent saving; a partial read is
never presented as a complete dump. This native format is not Flipper `.nfc`.

Behavior was compared with the pinned fork's `lib/nfc/protocols/texkom`,
`targets/f7/furi_hal/furi_hal_nfc_texkom.c`, `lib/digital_signal/presets/nfc/texkom_signal.c`
and `lib/nfc/protocols/slix`. The ESP-IDF HAL, codecs and command adapter are local
implementations; no Furi runtime dependency or vendored SDK copy was added.

Additional host checks:

```sh
python3 tools/nfc_api/test_texkom.py
python3 tools/nfc_api/test_transparent.py
python3 tools/nfc_api/test_slix.py
python3 tools/nfc_api/test_v_memory.py
```

These exercise checksum vectors, malformed pulse bounds, RX/TX cleanup faults,
password byte order and addressing, response validation and all-block persistence
failure paths. They cannot establish antenna performance or hardware timing.

### Key dictionaries (`assets/nfc/dict/`)

MIFARE key dictionaries shipped as assets and loaded by `nfc_dict_loader`:
`mf_classic_default.dic`, `mf_classic_user.dic` (Classic key A/B lists) and
`mf_ulc_default.dic` (Ultralight-C keys).

### Reader activation and lifecycle

- Validate anticollision BCC, cascade UIDs and SELECT CRC before accepting a card.
- Keep TX/RX status together; bound FIFO reads and reject failed reselection.
- Reset the frontend when changing from reader to listener; yield during idle loops.
- Preserve Ultralight AES/I2C operations and enforce READ/version frame sizes.
- Regression: `tools/nfc/test_reader_activation.py`.

### NFC-V stream transport

- Encode 1-of-4 requests; decode high-rate single-subcarrier replies and check CRC.
- Route standard and SLIX commands through the same bounded stream transport.
- Apply technology-specific B/F/V receiver profiles; reject unsupported V rates.
- Test: `tools/nfc/test_iso15693_stream.py`; RF range remains unqualified.

## Driver: HighBoy NFC (`st25r3916`)

`highboy_nfc.h` is the driver front end for the ST25R3916B. The IC identity check
requires type `0x06`; the older ST25R3916 is not accepted by this board profile:

```c
esp_err_t highboy_nfc_init(const highboy_nfc_config_t *config);
void      highboy_nfc_deinit(void);
esp_err_t highboy_nfc_ping(uint8_t *out_chip_id);
esp_err_t highboy_nfc_field_on(void);
esp_err_t highboy_nfc_field_off(void);
uint8_t   highboy_nfc_measure_amplitude(void);
bool      highboy_nfc_field_detected(uint8_t *out_aux_display);
```

- Configuration is a `highboy_nfc_config_t` (SPI pins, host, mode 1, clock).
  `HIGHBOY_NFC_CONFIG_DEFAULT()` provides the ESP32-P4 reference wiring.
- The driver is split into `st25r3916_core.c`, `st25r3916_fifo.c`,
  `st25r3916_irq.c`, `st25r3916_aat.c` (antenna auto-tuning) and a HAL layer
  (`hal/hb_nfc_gpio.c`, `hb_nfc_spi.c`, `hb_nfc_timer.c`).
- Capacity constants live in `highboy_nfc_types.h` (UID up to 10 bytes for
  triple cascade, ATS up to 64 bytes, 512-byte hardware FIFO).

The `nfc detect` diagnostic uses `highboy_nfc_detect_external_field()` with the
manual passive-target detector enabled (`OP_CONTROL.en_fd = 10b`) while TX is off.
It waits 5 ms, reads AUX_DISPLAY and returns to EN-only field-off. EN-only by
itself disables external-field detection, so reading after a plain `field_off()`
was not a valid absence measurement. Bus/cleanup errors are reported separately
from absence, and foreign owners are rejected. `nfc emu status` reads RAM without
initializing or modifying the frontend; it reports the listener's running state,
not the console's private profile/zero UID. The selected card identity remains in
the emulation screen and startup log. Host fault-injection coverage is in
`tools/nfc_api/test_field_detect.py`.

### V2.03 frontend contract

- Use legacy regulator modulation for the mounted VDD_AM capacitor.
- Preserve simultaneous TX/RX events; propagate bus and field-off failures.
- Validate passive-memory writes: A 15, F 21, TSN 12 bytes.
- Report unsupported antenna auto-tuning: AAT pins are unconnected.
- Checked amplitude reads distinguish measurement failure from zero.
- Tests: `tools/nfc/test_irq_exchange.py`, `tools/nfc/test_pt_memory.py`.

### FeliCa frontend transport

- Let hardware add the TX length byte; validate RX length and CRC framing.
- Configure 21-byte passive memory and verify TSN readback.
- Handle TX completion and combined RX/field events without discarding a frame.
- Preserve the existing structured profiles and Lite authentication.
- Tests: `test_readers.py`, `test_startup.py`, `test_felica_profile.py` in `tools/nfc_api/`.

The 2026-12-01 synthetic PM3 Lite-S identity bench returned the exact full IDm
and 20-byte SENSF response in 7/10 scans. Attempts 1, 2 and 10 had TXE with an
empty RX FIFO; the first two may include simulator startup, while attempt 10
followed seven successful polls. This is a cold-start end-to-end CLI sample,
not a steady-state rate or qualification of FeliCa memory access or emulation.
A separate bounded follow-up warmed up until the third scan returned the exact
identity (2.895 seconds), then observed 19/20 exact responses in the same simulator
instance. Scored attempt 8 timed out with TXE and FIFO zero after 23 ms from the
FeliCa-ready log. Thus startup alone does not explain all misses. Both samples
are retained separately; neither establishes reliability across readers or loads.

At PM3 revision `9f1423553`, the Lite-S simulation banner precedes FPGA setup and
a 100 ms delay. It also clears the trace without re-enabling tracing disabled by
a prior simulation's shutdown, so an empty FeliCa trace does not disprove RF
traffic. The follow-up required exact IDm and SENSF bytes before scoring twenty
single scans without retries. The CLI still cycles A/B/F/V and switches the field
off after each scan. Its final cleanup confirmed field OFF, no external field
and stopped listeners; no reboot occurred.
See the pinned [PM3 simulator and setup](https://github.com/RfidResearchGroup/proxmark3/blob/9f1423553fa595235fe57c35eee667a826dc48e6/armsrc/felica.c#L860)
and [shutdown tracing state](https://github.com/RfidResearchGroup/proxmark3/blob/9f1423553fa595235fe57c35eee667a826dc48e6/armsrc/fpgaloader.c#L667).

## Shared antenna and failed shutdown

NFC and native LF RFID share a physical antenna. The [RF frontend](../rf_frontend/README.md)
arbitrates the stages using a statically initialized critical section.
An unsuccessful NFC ON or OFF transfer may leave TX active. The core keeps the
antenna reserved and marks the field uncertain until an OFF write succeeds.
Further field-on requests fail with `ESP_ERR_INVALID_STATE` while uncertain.
Oscillator and RX-gain startup failures use the same checked OFF recovery.
`st25r3916_core_deinit()` now returns `esp_err_t`; it retains the initialized
transport when OFF fails so callers can retry. The public `highboy_nfc_deinit()`
wrapper retains its initialized flag on that failure. A successful SPI transfer
is the software confirmation boundary; electrical field-off still needs hardware
validation.

## Synchronous companion discovery

`nfc_manager_poll(technology, out_card)` reuses the manager's A/B/F/V probes
without starting the scanner task. The caller initializes the driver, owns the
antenna and performs field shutdown. Its output is a native card descriptor;
setup errors propagate, discovery timeout/no-card maps to `ESP_ERR_NOT_FOUND`,
and optional activation/geometry failures retain the original discovered card.
The background manager uses the same probe implementations. The companion's
bounded [capture commands](../host_link/rf-commands.md) call this interface under
an exclusive RF reservation and a no-sleep reference.

Native apps and scripts can now use the [ABI 1.10 discovery calls](../app_sdk/README.md#native-nfcrfid-api-abi-110).
They reuse the native poll and stable RF worker, while later ABI revisions add bounded block operations and owned emulation. UI functionality is unchanged.


## Shared Classic block operations

ABI 1.17 and authenticated companion operations 04/05 expose bounded Classic 1K
Key A block access through `host_rf_nfc_block`. Native apps and JS/Lua use the
same worker and antenna/power cleanup. Writes preserve manufacturer/trailer
blocks and read back data before success. Four-byte UID/SAK 08/88 support is
explicit; discovery alone does not imply support for a different card geometry.
See [the app contract](../app_sdk/README.md#nfc-classic-block-access-abi-117)
and [companion protocol](../host_link/rf-commands.md). Owned emulation follows in ABI 1.22 below; electrical/card acceptance remains unverified.


## Owned emulation (ABI 1.22)

`nfc.emulate_start(uid, 4, &session)` copies a four-byte UID into a volatile,
zero-filled Classic 1K image with ATQA 04/00, SAK 08 and unknown keys. It exposes
UID/selection emulation, not a saved dump or a clone of card contents. It never
reads profiles or persists writes. Start/stop require radio-tx; session IDs belong
to the originating app/script task and are not reused before reboot. Binding
teardown cancels the session without retaining app buffers or callbacks.

A persistent firmware worker reserves the shared antenna for its whole lifetime,
including failed startup/shutdown. Failed OFF/deinit retains that reservation and
the no-sleep reference until cleanup succeeds. Foreign/stale IDs fail. Stop is
permitted after cooperative cancellation; timeout leaves cleanup running.

The native listener now also copies its card into firmware storage and owns its
antenna, initialization, emulation and cleanup on one persistent task. This
prevents a UI listener and app emulator from overwriting one another. The legacy
void stop waits up to three seconds; `nfc_listener_is_active()` remains true while
startup or cleanup is pending. Native target configuration/listen/start checks
all SPI/IRQ operations; foreign emulator mutations are rejected before changing
shared state. Host tests cover ownership, cancellation, retained cleanup and
fault injection at each target startup operation. Physical RF acceptance remains
unverified.

## Classic emulation transport

Classic encrypted responses and four-bit ACK/NACKs use passive transparent
modulation on MOSI. They must not use the target FIFO with `NO_TX_PAR`: ST
confirms that disabling generated parity through that flag is unsupported in
card emulation ([ST technical response](https://community.st.com/st25-nfc-rfid-tags-and-readers-54/st25r3916b-mifare-classic-emulation-issue-152252)).
The earlier FIFO length correction alone was therefore insufficient.

The local Flipper fork's `furi_hal_nfc_iso14443a_listener_tx_custom_parity`,
`iso14443_3a_signal` and Classic listener were used as behavioral references.
Highboy uses its own ESP-IDF implementation: a preallocated RMT DMA channel,
80 MHz timing with fractional carrier-period accumulation, Manchester-coded
106 kbit/s data and 847.5 kHz subcarrier bursts. Packed encrypted parity bits
are emitted unchanged. The bounded frame covers at most 162 bits (18 bytes plus
parity), with a start symbol and a full 128-carrier-cycle low end interval. Full SPI bus ownership and
the shared display/radio lock are held while MOSI is temporarily routed to RMT;
MOSI is restored and transparent mode is exited before releasing the bus.
Failed transmitter cleanup retains the initialized driver for a cleanup retry.
No firmware-generated reader RF field is enabled for these target replies.
Classic prepares and enables its DMA transmitter before listen mode, retaining it
between replies. Its GPIO is routed back to SPI after each response. Transaction
errors fence further replies until cleanup; other target modes retain their
existing per-transaction enable/disable lifecycle. Cleanup reports maximum local
encode, bus-wait, setup and transmit-wait times for bench diagnosis. The bit encoder
runs from internal instruction RAM, and each reply restores the cached complete
RMT GPIO route after enabling the output. Listener recovery does not print a
message for every field-loss event.
Classic authentication reserves both the shared semaphore and the SPI device bus
for its bounded nonce/challenge/response exchange (including the existing 50 ms
receive timeout). Register and transparent-mode transfers from the owning task
reuse that reservation. Every authentication result releases it before returning
to the listener, so display DMA cannot interleave inside the exchange. The
transparent-output setup also runs from internal instruction RAM. Authentication
callbacks run after the reservation is released. Crypto1 primitives use internal
instruction RAM, with their 256-byte parity table in internal data RAM, to avoid
flash-cache misses during the first authentication response.
The four IRQ registers and the two FIFO-status registers are read in contiguous
bursts, following the [Flipper driver sequence](https://github.com/flipperdevices/flipperzero-firmware/blob/dev/lib/drivers/st25r3916.c).
Short register/command transfers use ESP-IDF's inline transaction storage. Burst
reads use an eight-bit SPI command phase followed by up to four inline receive
bytes; this keeps the complete IRQ snapshot in one transaction. ESP-IDF still
handles the platform's DMA/cache alignment requirements. Existing pending
RX/error bits are merged into that snapshot.

The Classic emulation overlay stays static while listening: ring, card and dot
animations and live packet counters are disabled, and its covered card picker is
hidden until Stop. Only a transition to stopped/error changes the status label.
This avoids periodic display DMA competing with initial authentication and read
responses on the shared SPI bus. Other protocol overlays retain their animations.

Carrier-to-RMT conversion uses the exact reduced ratio `2000/339`. A bounded
32-bit accumulator retains the fractional phase without performing software
64-bit division for every pulse. Manchester half-pulses use precomputed quotient
and remainder constants with a single carry, and each RMT symbol is written as
one packed word. The host transport check compares every
supported pulse length and fractional phase with the original 64-bit formula,
in addition to checking complete frames and transport cleanup.

HALT and rejected authentication enter hardware SLEEP, allowing WUPA to restart
selection. Loss of field and recoverable RF transaction failures rearm SENSE;
only failure to rearm the hardware terminates the owning listener. Configuration
and interrupt clearing precede GOTO_SENSE, so cleanup cannot discard a newly
arriving request. The latched field-off IRQ resets the session even if the field
has already returned when the worker runs; a completed RX frame still takes
precedence over that IRQ. RXE observed during selection is retained for the next worker
step. Cipher and pending operation state are reset between sessions.

Host checks:

- `python3 tools/nfc_api/test_emu_tx.py`: encrypted parity and cipher advancement.
- `python3 tools/nfc_api/test_spi_burst.py`: SPI burst framing, inline storage,
  invalid bounds, failed reads and RF-ownership guards.
- `python3 tools/nfc_api/test_transparent.py`: waveform timing, bounds, bus ownership
  and cleanup with injected transport failures (ASan/UBSan).
- `python3 tools/nfc_api/test_emu_states.py`: repeated selection, HALT and recovery.
- `python3 tools/nfc_api/test_startup.py`: startup bus-failure propagation.
- `python3 tools/nfc_api/test_plus_poller.py`: full/partial reads, all geometries,
  administrative/configuration capture, security-level classification, cancellation,
  UID checks and partial write failure without replay.
- `python3 tools/nfc_api/test_sessions.py`: worker ownership and cancellation.

Physical bench validation on 2026-11-17 used one complete four-byte-UID Classic
1K Flipper profile on the local P4 with a Proxmark3 reader: two complete 64-block
passes (including a device reboot), five additional fresh authenticated reads,
and three sessions with nested authentication across two sectors all passed
without selection/authentication failures or compared-data mismatches. Normal
blocks were compared byte-for-byte; sector trailers were compared only for their
four access/control bytes because the reader masks key bytes. This validates
139 returned block frames, not RF recovery of every stored key byte. The imported
1,024-byte image was separately compared in full with the source file.
The five fresh authentication-answer delays measured by the reader were
465.2–805.0 microseconds. Local transparent-TX bus waits peaked at 14–17 microseconds
in these runs, compared with millisecond waits during the prior animated overlay.
A subsequent user test at the door failed to produce any visible reader response
while the Flipper still opened that door. An isolated connected attempt recorded
zero selection/authentication events. Door interoperability remains unresolved;
other geometries, readers, placements and write/value operations remain outside
this bench qualification. The physical card's identity
was read separately, not its full memory. `AUTH OK` alone records local challenge
verification and transmission; acceptance here is based on the Proxmark's actual
successful authentication and returned data, not that local counter.

### Access control and value operations

- Enforce access bits, sector groups, encrypted parity and nested authentication.
- Validate value-block operations and recover RX after silent commands.
- Preserve coalesced IRQs, HALT/reselection and fatal-error cleanup.
- Tests: `tools/nfc/test_classic_emu.py`, `test_classic_value.py`; target RF still needs bench qualification.

## IDF v6.1 cryptography

TF-PSA-Crypto removed DES, including 3DES, as obsolete algorithms; this was not
a header rename. Migrating to the public PSA Crypto API does not restore them.
See the upstream [migration guide](https://github.com/Mbed-TLS/TF-PSA-Crypto/blob/tf-psa-crypto-1.0.0/docs/1.0-migration-guide.md#removed-obsolete-cryptographic-mechanisms).

Legacy NFC card protocols still require DES/3DES. Substituting AES locally would
break interoperability: the card and its selected authentication protocol must
also support AES. DES/3DES is therefore retained only for legacy compatibility,
not as the choice for new cryptographic protocols.

The firmware uses the isolated Mbed TLS v3.6.6 DES/3DES module in
`protocols/common/legacy_des`, preserving its upstream license notices. This
does not bring back an older TLS stack or enable DES in the SDK configuration.
Its [provenance and maintenance instructions](../../firmware_p4/components/Applications/nfc/protocols/common/legacy_des/README.md)
document the source and local adaptations. The host regression
`python3 tools/nfc/test_legacy_des.py` checks 12 upstream DES/3DES ECB/CBC vectors;
these checks do not replace physical card interoperability tests.

NFC AES-ECB, AES-CBC and AES-CMAC now use the public PSA Crypto API through
`Service/firmware_crypto`. CBC retains the protocol's explicit IV, no-padding
semantics and output chaining IV, including in-place decryption. CMAC errors
are propagated instead of reporting a successful MAC. The active NFC path no
longer includes private SDK primitive headers. P4 uses software AES because of
the pinned SDK's incomplete PSA hardware algorithm coverage; see
[SDK compatibility](../highboy/README.md#esp-idf-v61-compatibility).

`python3 tools/crypto/test_psa.py --idf "$IDF_PATH"` validates the production
NFC AES/CMAC code and CBC chaining against independent vectors with the actual
SDK software PSA backend. DES/3DES remains covered by its separate legacy test.

### DESFire EV2 session contract

- EV2 session keys and IVs follow NXP AN12343.
- Crypto failures clear authentication and session keys.
- NonFirst accepts 16-byte responses; TI and counter survive only on success.
- Native/wrapped exchanges preserve cancellation and reject truncated replies.
- Response chains stop after 32 frames or 15 seconds.
- Host regression: `python3 tools/nfc/test_desfire_auth.py`.
- RF authentication and full DESFire emulation remain unqualified.

## ISO-DEP target block validation

The Type 4 / DESFire target consumes RX-end interrupts and the full 10-bit FIFO
byte count. It rejects oversized and incomplete FIFO frames instead of truncating
them. CID headers are checked before access; NAD is unsupported. Chained APDUs
are bounded to 300 bytes, including the exact-capacity case. Overflow ends the
session without executing or acknowledging a truncated command.

The listener tracks the expected I-block number. Retransmitted I-blocks replay
the cached response or chaining acknowledgement without executing the APDU twice.
Chaining acknowledgements carry the next expected block number, and responses
preserve the CID flag. RATS clears transport and application state for a new
session. Responses are fragmented according to the reader's RATS frame size,
including CID overhead. R-ACK advances the response; retransmitted acknowledgements
and R-NAK replay the cached fragment without rerunning the application command.
CRC-A is checked before dispatch. Application traffic requires RATS; the default
ATS advertises 106 kbit/s, CID support and no NAD. Four- and seven-byte target UIDs
use their respective passive-target memory layouts.

Field loss, deselection and a new RATS reset transport and application sessions.
TX timeout rearms SENSE; SPI failures are exposed to the owning worker for cleanup.
The Plus listener uses this transport. NFC-V physical reception remains separate
and is not implemented by these ISO14443-A changes.

Run `python3 tools/nfc_api/test_t4t_blocks.py` for production-code regression
checks with ASan/UBSan (CID, retransmission, chain bounds and response capacity).
Physical repeated-reader interoperability still needs validation on the board.


### Reader exchanges and stored descriptors

- Keep 256-byte FSC/FSD values without truncation; validate ATS and CID.
- Bound chaining, WTX, retries and APDU continuation; reject incomplete replies.
- Read old 96-byte saved descriptors without rewriting existing records.
- Tests: `test_iso_dep_reader.py`, `test_generic_storage.py` in `tools/nfc/`.

## MIFARE Plus SL3

The native poller now uses AuthFirst `70`, AuthNonFirst `76`, continuation `72`
and status `90`. Key addresses are little-endian. Authentication verifies the
rotated reader nonce before accepting the session. Session keys use AES-derived
nonce material; secure messaging includes TI and separate read/write counters,
with odd-byte CMAC truncation. Received MACs are verified before plaintext is
returned. Authentication state is cleared after uncertain exchanges, invalid MACs
or exhausted counters; writes are not retried automatically.

The implementation was compared with the local fork identified above and NXP's
[AN12706](https://www.nxp.com/docs/en/application-note/AN12706.pdf). Host vectors
independently calculate AES/CBC/CMAC messages rather than deriving expected values
from the production implementation.

`mfp_listener_exchange()` provides callback-backed SL3 authentication, one-to-fifteen-block
plain/MAC or encrypted reads and single-block writes, optional GetVersion chaining and optional
signature responses. Key resolution must succeed; unknown keys never become zero
keys. Ordinary blocks are restricted to the authenticated sector, and callbacks
supply additional policy. A missing write callback rejects writes. Callers own
callback data until the listener worker finishes cleanup.

The emulation browser also accepts Flipper Version 4 `Mifare Plus` `.nfc` files in
`/sdcard/nfc/dumps`, with SL3/data-format version 1, 1K/2K/4K geometry and four- or
seven-byte UIDs. Duplicate, missing or out-of-range entries are rejected. Entries
containing only `??` remain unavailable; mixed known/unknown byte entries are
rejected. Captured ATS fields are validated, then replaced by this transport's
106 kbit/s/CID capabilities.

File-backed replay defaults to **read-only**. RIGHT in the Emulate browser selects
Plus RAM writes; OK stops the worker and saves a unique `.session-N.nfc` copy,
while BACK discards the session. Saving waits for worker cleanup before accessing
callback-owned memory. The original dump is never overwritten. The overlay reports
Plus running/stopped state instead of showing stale Classic statistics.

Ordinary-block access is limited to the authenticated sector and recovered key.
The containing trailer must be known with valid redundant access bits. The
ordinary data access matrix distinguishes Key A/Key B and the five-block access
groups of large sectors. Invalid or unknown access conditions deny access.
Trailer reads mask key bytes. In RAM-write mode, trailer access bytes and sector
AES keys follow their Key A/Key B write permissions. Invalid replacement access
bits and manufacturer-block writes are rejected. Known administrative keys
9000/9001/9003/9004 authenticate; configuration B000–B003 and administrative key
updates are supported in the session image, matching the fork's authenticated
replay policy. A successful authorized write can populate a
previously unknown ordinary block in the session image. This does not implement
all Plus-specific configuration/security policies.

The SL3 listener validates the MAC and every requested block before replying to
multi-block reads; it rejects zero/oversized ranges, unavailable blocks and sector
crossings. Encrypted responses use one CBC operation over the complete payload,
with one response MAC and read-counter increment per command. ISO-DEP fragments
the response to the reader's negotiated frame size.

Export supports all three geometries and preserves unknown data/keys as `??`,
card type, version, signature, and optional administrative-key/configuration
entries. Administrative keys/configuration participate in replay without bypassing
ordinary sector permissions. ATS continues to advertise this
transport's capabilities. Export failures leave the session available for retry.

The requested scope is the local fork's MIFARE Plus feature set, not every NXP
hardware command. Like that fork, the listener implements SL3 rather than SL1/SL2
or value operations. Administrative replay does not claim all silicon security
policies. RF interoperability and repeated reads still require board tests.

**NFC > MIFARE Plus** reads the selected card. RIGHT accepts a 32-hex-digit AES
candidate; UP clears it. Reads try that candidate, zero/FF keys and up to the
64-candidate limit from `/sdcard/nfc/assets/dict/mf_plus.dic` (flash fallback
`/assets/nfc/dict/mf_plus.dic`). Each sector's A/B keys and the four administrative
keys are attempted. Reads support encrypted and plain/MAC responses, preserve
unread bytes/keys as unknown, and save a unique `plus_N.nfc` in NFC dumps.
Version/signature and readable configuration blocks are captured. SL0/SL1/SL2
identification is informational only; no SL3 memory operation is attempted.
Unconfirmed cards are not classified as Plus solely because SAK is 20.

DOWN selects a dump filename for write-back (empty uses the last saved Plus read).
The confirmation screen requires OK; BACK cancels. Writes require matching UID,
skip manufacturer/trailer/unknown blocks, and use recovered sector keys. The
screen reports the number of acknowledged blocks; it does not imply every block
was writable. Default writes are encrypted; prefix the filename with `plain:`
for plain/MAC writes, including `plain:` alone for the last read. Failed writes
stop without automatic replay. Leaving the screen clears the manually entered
key. Saved dumps include recovered keys, as the fork's format does.

Validation:

- `python3 tools/nfc_api/test_plus.py`: production poller/listener with independent
  wire vectors, First/NonFirst authentication, counters, plain/encrypted exchanges,
  forged authentication reply, tampered write rejection and recovery. Requires
  Python `cryptography` and OpenSSL development files (`OPENSSL_PREFIX` overrides
  `/opt/homebrew/opt/openssl@3` on macOS).
- `python3 tools/nfc_api/test_plus_file.py`: strict dump parsing, unknown data,
  sector restrictions, access bits, RAM writes, masked trailers, 1K/2K/4K
  export/import, administrative metadata and write-failure propagation.
- `python3 tools/nfc_api/test_plus_poller.py`: full/partial reads, all geometries,
  administrative/configuration capture, security-level classification, cancellation,
  UID checks and partial write failure without replay.
- `python3 tools/nfc_api/test_sessions.py`: worker ownership, startup failure and
  cancellation for Classic and Plus.
- `python3 tools/nfc_api/test_t4t_blocks.py`: response fragmentation, CID,
  retransmissions and chained APDU bounds.

These host checks use ASan/UBSan. Successful compilation and host tests do not
establish physical reader compatibility or full toolkit parity.

### NTAG Type 2 saved-file emulation

The emulation browser accepts complete Flipper v4 `NTAG/Ultralight` profiles
whose `NTAG/Ultralight type` is NTAG210, NTAG212, NTAG213, NTAG215, NTAG216, Mifare Ultralight,
Mifare Ultralight 11 or Mifare Ultralight 21. Place files in
`/sdcard/nfc/dumps` and select them with OK. The importer validates seven-byte
UID, ATQA/SAK, geometry, unique page indices and all memory bytes. Partial reads,
unknown bytes, duplicate pages and unsupported variants are rejected. Files are
reloaded and the UID rechecked immediately before starting.

OK starts read-only replay. RIGHT enables session-only writes for Type 2 and NFC-V
profiles. The overlay identifies the selected mode; closing emulation discards
changes and never overwrites the dump. Captured password/PACK
pages do not establish knowledge of credentials; password authentication is not
enabled for imported profiles. Protected reads remain protected. Optional captured `Signature`, `Mifare version`, `Counter 0/1/2`, `Tearing 0/1/2`
and `Failed authentication attempts` fields are validated and retained. Duplicate,
malformed and overflowing metadata is rejected. EV1 profiles require the captured
version. Missing signatures or counters are not synthesized.

READ_SIG returns the captured 32-byte signature. NTAG READ_CNT exposes counter 2
only when enabled and permitted by the counter password-protection bit. A successful
READ/FAST_READ increments this counter once per field presence, saturating at
0xFFFFFF; HALT/reselection do not reset that allowance. This automatic increment
changes RAM only, even in read-only replay. The response uses the pre-increment
counter, matching the reference listener. Field loss permits another increment.

NTAG ASCII mirroring substitutes UID, counter or `UIDxCOUNTER` within configured
user-memory bounds, with byte offsets and partial-page reads. An unavailable or
protected counter disables counter-only mirroring and reduces combined mirroring
to UID. Combined data that cannot fit also falls back to UID when it fits. Mirror
substitution never changes stored bytes or exposes protected credential pages.

EV1 supports three captured 24-bit counters, INCR_CNT with overflow rejection,
CHECK_TEARING and VCSL. Explicit counter increments are rejected in read-only mode; RIGHT enables
updates to counters and tearing status in RAM.
NTAG accepts CHECK_TEARING only for counter 2. The original Ultralight profile does
not advertise EV1/NTAG-only commands.

The mutable engine enforces AUTHLIM, configuration-page locking and static/dynamic
block-lock bits. Successful password authentication resets the attempt count;
field loss does not clear a lockout. These credential operations require explicit
known credentials in the engine configuration; importing masked password bytes
never enables authentication. Writing both password and PACK pages in writable mode establishes known
credentials for that session. Updating already-known pages refreshes them.
Writing only one unknown credential does not enable authentication. Physical interoperability requires board tests.

Type 2 reception now waits for RX completion, validates FIFO status and CRC-A,
and uses a single IRQ snapshot. Startup enters SENSE; field loss clears session
state, and TX timeout rearms listening instead of leaving a stale exchange.
Transport failures stop the worker through its existing antenna ownership and
cleanup path. Configuration and startup propagate bus errors.

READ rolls over at memory/protection boundaries, and READ/FAST_READ mask secret
pages. COMPAT_WRITE consumes its sixteen-byte second frame but writes only the
first four bytes to the addressed page. NTAG AUTH0/ACCESS offsets and static/dynamic
lock addressing were corrected. The existing UL-C handler now includes the
continuation/status bytes in its 3DES exchange; UL-C replay uses the same browser.

Validation:

```sh
python3 tools/nfc_api/test_t2t_memory.py
python3 tools/nfc_api/test_t2t_file.py
python3 tools/nfc_api/test_sessions.py
```

These host tests do not validate RF timing. Repeated selection, removal and
re-presentation with a physical reader still require testing on the board.

### Ultralight-C saved-file emulation

The Type 2 file browser accepts 48-page `Mifare Ultralight C` Flipper v4 dumps.
A complete read supplies the saved 3DES key; a dump marked with 44 pages read
never enables authentication from placeholder key bytes. All 48 page records
must be present. OK starts read-only; RIGHT permits session writes. During a
mutable Type 2 session, OK stops and saves a numbered `.session-N.nfc` copy;
BACK discards the changes. The source file is never replaced. A failed save
keeps the stopped session available for an OK retry. The worker captures memory,
counters, tearing flags and authentication attempts before releasing the emulator.
Explicit `Highboy known secrets` metadata preserves partially known keys without
treating unread password bytes as valid zero credentials. Files are written through
the storage atomic-write API after reserving a unique destination.

AUTH0/AUTH1 govern access even when the key is unknown. Key pages cannot be
read over RF, including after authentication; READ wraps at page 44. The
Ultralight-C lock map covers user groups, counter, configuration and key pages.
Starting or failing authentication clears previous authentication privileges.
These rules follow the [NXP MF0ICU2 datasheet](https://www.nxp.com/docs/en/data-sheet/MF0ICU2.pdf).

UL-C counter writes initialize the 16-bit value, then increment using the low
nibble, rejecting overflow. The pending value becomes readable after RF field
loss; reselection alone does not commit it. Zero increments preserve the value.
Counter increments are explicitly 16-bit, and file parsing keeps invalid-hex
errors signed, so host GCC and Clang enforce the same boundary checks.
Key writes use the physical page byte order, while the stored session image uses
the Flipper key order. A key becomes usable after reactivation or field loss,
and only once all sixteen bytes are known. Read-only replay rejects both paths.

Validation includes `test_ulc_auth.py` against the NXP 3DES exchange vector,
`test_t2t_memory.py` for key programming/counter commits/locks and
`test_sessions.py` for read-only versus writable listener sessions.

### Type 2 profile identification and read limits

NTAG210/212 imports use their own geometry and UID-only ASCII mirror. They do not
expose the EV1 counters or NTAG213/215/216 single counter. Their signature,
password protection, compatible writes and lock bytes use the corresponding map.
See the [NTAG210/212 datasheet](https://www.nxp.com/docs/en/data-sheet/NTAG210_212.pdf).

Ultralight/NTAG and Type 2 NDEF screens now derive their read limit from a validated
GET_VERSION response and reselect before reading. NTAG216 can use all 231 pages;
the previous 135-page limit truncated its data. Unknown maps use a 16-page preview, avoiding address wrap or a fabricated complete dump. The
console uses the corrected version codes and preserves successful Ultralight-C
authentication for the subsequent read. `test_t2t_reader.py` checks geometry,
partial transfers and output boundaries.

The Ultralight/NTAG screen also reads NTAG I2C 1K/2K and I2C Plus 1K/2K via
SECTOR_SELECT. It follows the fork's linear dump mapping for EEPROM and the
configuration/session-register regions, including the 492-page Plus 2K map.
Only successfully read pages count toward the result; sector restoration failure
fails the operation. A sector switch requires an ACK followed by a clean passive
ACK, never an arbitrary transport failure. The console currently previews sector
0 for these models. The command contract is specified in the
[NTAG I2C Plus datasheet](https://www.nxp.com/docs/en/data-sheet/NT3H2111_2211.pdf).
`test_t2t_i2c.py` covers every mapped page, all four geometries, partial reads,
selection failures and buffer limits; `test_nonce.py` verifies passive-ACK
rejection of receive errors and unexpected data.

### Ultralight AES saved-file emulation

The Type 2 browser also accepts complete 60-page `Mifare Ultralight AES` files
with a captured version. Emulation handles AES-128 mutual authentication with
DataProtKey or UIDRetrKey, optional session CMAC, READ/FAST_READ, user/key writes,
configuration and key locks, counter access controls, and captured 48-byte
`AES signature` replies. UIDRetrKey authentication does not grant protected
user-memory access. Invalid MACs, counter exhaustion and malformed authentication
frames clear the session. Authentication failure limits and the successful-auth
counter reduction follow the [NXP MF0AES(H)20 Rev. 3.3 datasheet](https://www.nxp.com/docs/en/data-sheet/MF0AES(H)20.pdf).

The implementation uses the project's PSA AES/CBC/CMAC helpers. Host tests check
the NXP authentication vector, independently computed session keys and command/
response MACs, replay rejection, both authentication privileges, missing keys,
authentication limits, memory locks and counter permissions.

Key pages use physical card byte order. `Highboy AES known keys` contains four
hexadecimal bytes: the little-endian 16-bit known-byte mask for DataProtKey,
followed by that for UIDRetrKey. `FF FF FF FF` means both keys are known;
`FF FF 00 00` means only DataProtKey is known. Highboy exports always include this metadata, so masked or unknown keys remain
unknown. For a complete legacy fork dump without the extension, pages 48–51 are
interpreted as its saved DataProtKey, including an all-zero key, matching that
fork's convention; UIDRetrKey remains unknown. This import convention cannot
distinguish a manually fabricated zero placeholder from a known zero key. Session copies
retain these masks and counter metadata. The UI uses the same read-only/mutable
start and save-copy controls as other Type 2 files.

Random ID selects a four-byte random identifier with the required prefix at
startup and after field loss, while retaining the real UID in the saved image.
UID and signature reads require authentication when RID is active. This RF path
still requires board validation.

WRITE_SIG updates the twelve four-byte signature blocks; LOCK_SIG supports
unlock, lock and irreversible lock within the emulated image. Both commands
respect read-only sessions and the shared authenticated CMAC path. Save-copy
preserves partial signature writes and lock state. No signature is generated.

`Highboy AES signature state` stores three hexadecimal bytes: a little-endian
12-bit known-block mask followed by lock state (0 unknown, 1 unlocked, 2 locked,
3 permanently locked). A complete signature has mask `FF 0F`. Imported files
without this extension retain an unknown lock state and reject signature
mutations; a captured signature alone does not reveal its hardware lock state.
The virtual image can explicitly specify this metadata before mutable emulation.
Tests cover block bounds, partial writes, malformed commands, read-only mode,
lock transitions, permanent-lock rejection and save/reload preservation.

The hidden OriginalityKey is not implemented. Persistence for other listener families
remains separate work. RF interoperability has not been tested by these host tests.

```sh
python3 tools/nfc_api/test_t2t_aes.py
```

### NFC-V/SLIX session copies

Mutable NFC-V/SLIX file emulation now offers **OK Save copy / BACK Discard**.
Saving stops the worker before taking its result, reserves a unique
`.session-N.nfc` filename, and writes atomically. A failed save keeps the stopped
session available for retry. The source file is never overwritten. Failed
initialization and active sessions cannot supply a result.

Copies retain memory, block/AFI/DSFID locks, known passwords and their locks,
privacy, signature, protection configuration and EAS state. Unknown passwords
remain absent. `Highboy Destroyed` retains a virtual SLIX destroy operation;
`Highboy EAS Lock` preserves the EAS lock even without captured protection-system
information. These are Highboy extensions to the Flipper v4 text format; other
readers may ignore them. Loading a copy still defaults to read-only emulation.
Host tests exercise save/load of SLIX state, maximum ISO15693 geometry and
storage failures; RF behavior still requires testing on the board.

### Ultralight AES reader and write-back

In **Ultralight / NTAG**, RIGHT accepts `0:<32 hex digits>` for plain authenticated
reads or `1:<32 hex digits>` for CMAC-protected reads. UP clears the explicit key;
leaving the screen also clears it. Without an explicit key, AES reads try zero,
FF and candidates from `/sdcard/nfc/assets/dict/mf_ul_aes.dic`, with flash fallback
`/assets/nfc/dict/mf_ul_aes.dic`, bounded to 64 candidates. Each authentication
attempt starts with a fresh RF activation. After successful authentication, an
unsuccessful plain read is retried in CMAC mode after reactivation and a new
handshake. Explicit 0/1 modes do not switch automatically.

The reader validates mutual authentication, CRC and (when enabled) every response
MAC. A complete 60-page image is saved as `aes_<real-UID>_<number>.nfc` without
overwriting existing files. The real UID comes from authenticated memory, so RID
anticollision identifiers do not replace it. The authenticated key is inserted
in reversed key-page byte order and marked known; the other key remains unknown.
This makes the captured file reusable for authenticated emulation. Dumps therefore
contain recovered keys; the log never prints them. Signature and counter capture
retain only validated metadata. Incomplete memory reads are reported as errors
and do not create a complete-looking dump.

DOWN accepts an AES dump filename (empty uses the last successful AES read).
The confirmation screen requires OK; BACK cancels. The presented target must be
Ultralight AES and must authenticate with the configured key or dictionary.
The workflow probes the target through reads before writing, then starts a fresh
session with its secure-messaging setting. It copies user pages 4–39, preserving
UID, locks, configuration and keys. A different compatible AES target is allowed.
Prefix the filename with `key:` to additionally copy the saved DataProtKey pages
48–51; the confirmation explicitly identifies key replacement and requires a
known source key. UIDRetrKey is never overwritten by this action.

Plain writes check the ACK; CMAC writes validate the standalone response MAC,
including its counter and CRC. A timeout, bad MAC/CRC, rejection or cancellation
stops further writes without retrying an uncertain operation. The result reports
acknowledged pages, including partial progress; it does not claim readback
verification. A partial key update is not rolled back. Rescan the target before
retrying a failed operation.

The emulation path includes DataProtKey/UIDRetrKey authentication, protected reads,
RAM writes, key/configuration locks, counters, signature write/lock commands,
RID and save-copy persistence described above. The implementation scope follows
the local fork, not undocumented chip internals such as OriginalityKey.

Validation: `test_t2t_aes.py` exercises independent NXP/AES/CMAC vectors, both write
response formats, forbidden-page rejection, key persistence and failed exchanges;
`test_ul_aes_workflow.py` covers dictionary selection, both modes, user-only/key-copy
ranges, cancellation and partial failure. `test_t2t_file.py` and
`test_st25tb_write_ui.py` cover file round trips and explicit write confirmation.
Physical RF interoperability still requires validation on Highboy.

### NTAG I²C dump emulation

The NFC Emulate file picker accepts complete Flipper v4 profiles named
`NTAG I2C 1K`, `NTAG I2C 2K`, `NTAG I2C Plus 1K` and
`NTAG I2C Plus 2K`. Their flattened images contain 231, 485, 236 and
492 pages respectively, matching the reader layout above. Version metadata is
required. Import/export preserves the entire image, including the second sector.

SECTOR_SELECT uses two CRC-checked frames: C2 FF receives ACK, followed by
sector/00/00/00 with a silent acknowledgement. Field loss, a new selection or
starting emulation restores sector zero. Unmapped sectors cannot access memory.
READ and FAST_READ translate RF addresses into the saved layout; session-register
aliases at sector 3 F8/F9 share their saved bytes with the primary mapping.
A valid read extending into unmapped addresses returns zeros in those positions.
GET_VERSION returns captured version bytes. Plus supports captured READ_SIG,
PWD_AUTH, secret-page masking, AUTH0/NFC_PROT and sector-one access restrictions.

The default mode is read-only. Selecting T2T RAM in the existing interface permits
user EEPROM writes, respecting captured static/dynamic locks and Plus password
protection; the session-copy action saves those changes to a new file. UID,
configuration, lock and session-register writes are rejected. This does not yet
emulate an external I²C host: SRAM mirroring, pass-through and FAST_WRITE are not
implemented. Session registers are captured values, not a live host handshake.
FAST_READ currently retains the transport's 256-byte response limit; larger
requests receive NAK. These are explicit limitations, not full NTAG I²C hardware
parity. RF validation on Highboy remains necessary.

The host memory tests cover all mapped pages, aliasing, holes, read boundaries,
password masking, sector access, user writes and locked/read-only rejection.
The file tests round-trip all four geometries under ASan/UBSan.

### Cross-family file persistence

`NFC > NFC FILES` browses `.nfc` files in `/sdcard/nfc/dumps` without turning on
RF. UP/DOWN selects a file; OK/RIGHT opens its named action panel: **Open
details**, **Rename**, **Save a copy**, and **Delete card + data**. BACK closes
actions or exits the picker. Deletion requires confirmation and uses the same
full-card cleanup as Saved. During a mutation, BACK requests exit after the worker
finishes; a completed mutation is never presented as cancelled.

Renaming requests a stem of up to 31 bytes, keeps the `.nfc` extension, preserves
the file bytes and moves matching Classic companions. If the card has exactly one
NVS alias, its name is updated without replacing its stored payload. Ambiguous
aliases or an occupied destination fail before mutation. A rename/NVS failure
attempts to restore the previous filenames and reports failure. Reopening after
reboot reads the SD file; there is no volatile-only archive index. Copies use new
numbered filenames and never overwrite the source.

Authenticated Companion archive rename now delegates to this same library
operation through the shared internal-stack NFC mutation worker. The SD lease
and session retirement barrier remain held until it completes; deletion and
rename cannot overlap. See the [remote wire contract](../host_link/rf-commands.md)
for ticket polling and stop semantics. The browser archive inspector exposes an explicit rename editor, validates the
31-byte UTF-8 stem and keeps the storage session until completion or cleanup.
After a mutation it closes the inspector so the next picker reloads the directory.

`nfc_archive` provides a bounded, lossless document archive for Flipper NFC v4
and Highboy capture v1 **for documents accepted by its envelope validator**.
Import/export preserves their original bytes, including unknown protocol fields,
comments, ordering and line endings, without flattening records into the small
native NVS library. Type 4 files accept repeated `NDEF Data` records with validated hex chunks and a matching declared size; singleton metadata still rejects duplicates. See the
[functional comparison](FORK_COMPARISON.md#generic-type-4-tag). The envelope validator rejects embedded NUL/control
characters, missing identity/header fields, duplicate keys, invalid UID hex,
unsupported envelope versions, more than 4096 fields or more than 128 KiB.
It validates the file container, **not** every protocol-specific field or its
suitability for emulation. Existing typed importers remain responsible for that.

Physical protocol-laboratory reads now persist the data they actually obtain:

| Reader | Additional SD capture |
| --- | --- |
| DESFire | Dedicated typed v4 profile: identity/ATS, version, free memory, applications, keys, file settings and accessible contents; see DESFire workflow below |
| FeliCa | Dedicated typed v4 profile: identity, Lite block statuses or Standard systems/areas/services/public blocks |
| NDEF | NFC-A identity, ATS/parsed CC where available and complete NDEF message; oversized Type 2 messages fail instead of being silently truncated |
| NTAG4xx | Typed Flipper v4 profile with identity/ATS/PICC Version and optional Highboy CC/NDEF extensions |
| Ultralight / NTAG without AES | Identity, version when available and exactly the pages returned by the reader, including I2C data |
| ISO15693 | Existing native geometry/identity payload plus all successfully read memory |
| ST25TB | Geometry, ordinary memory and system/OTP block, alongside the existing NVS entry |
| Texkom | Validated frame and UID, alongside the existing NVS entry |

Except for the typed DESFire, FeliCa and NTAG4xx profiles, these captured records use
`Filetype: Highboy NFC capture`, version 1,
with named hex fields and an explicit capture-scope statement. They are archival
records, **not new complete Flipper protocol profiles**. Unknown or unreadable
fields are omitted rather than represented by fabricated data. AES, Plus and
SLIX retain their existing richer typed `.nfc` exporters. Imported Flipper files
are copied unchanged and remain Flipper files. Exporting a Highboy capture does
not convert it into a Flipper-compatible emulation profile.

Writes reserve a unique filename and use `storage_write_atomic`; errors propagate
to the UI. Capture/export runs on the protocol worker, and file-only operations
skip NFC initialization and field control. Failed saves do not report success.
The typed DESFire and FeliCa workflows below provide their own reader and
saved-profile emulation paths.

`tools/nfc_api/test_archive.py` runs the actual archive implementation under
ASan/UBSan, checking cross-family byte-identical round trips, unknown fields,
CRLF, malformed headers/UIDs, duplicates, save failures and no-overwrite behavior.
`tools/nfc_api/test_library.py` exercises the actual library/archive/vault code
with temporary files and an NVS mock under ASan/UBSan: full UID/family matching,
aliases and companions, SD absence, allocation/read/write failures, deletion
retry, lossless rename, rollback and collisions. Native LVGL file-action tests in
`tools/highboy/tests/test_saved_capture_flows.py` cover both orientations and
light/dark themes, confirmation, failed operations and BACK while busy. These are
host checks; SD/NVS interruption and navigation still need device validation.
The existing ST25TB/NFC-V reader tests also check capture geometry and memory
length, and the protocol UI tests retain write-confirmation coverage.

The capture `CC parsed` field uses big-endian 16-bit CC length, MLe, MLc,
NDEF file ID and maximum NDEF size, followed by read/write access bytes for Type
4. For Type 2 it contains the four raw CC bytes. UID and response fields preserve
the reader's byte order. Captures do not serialize C structures or padding.
`test_capture_workflow.py` additionally checks FeliCa read/load/emulation cleanup
and propagation of storage failures.


### DESFire structured workflow

The DESFIRE screen now uses `nfc_desfire_read()` rather than a version-only probe.
It traverses application IDs, key settings/versions and file IDs/settings, reading
freely accessible standard/backup files, values and linear/cyclic records. It also
retains Transaction MAC settings and additional access-right sets. It does not
attempt authentication or protected writes, matching the reference reader scope.
Permission/authentication denials are recorded as unavailable; transport errors,
malformed responses, capacity errors and cancellation do not produce a successful
complete read. GetVersion accepts DESFire and DESFire Light family codes.

Controls:

- **OK:** read again; successful reads are automatically saved as a new
  `/sdcard/nfc/dumps/desfire_NNNN.nfc`.
- **UP/DOWN:** page through card/application metadata, key versions, file settings,
  access rights and acquired contents in hexadecimal.
- **RIGHT:** enter a DESFire `.nfc` basename from the dumps folder. Loading validates
  the typed profile and writes a new normalized copy without replacing the source.
- **LEFT:** emulate the loaded/read identity (UID, ATQA, SAK and ATS).
- **BACK:** cancel the active task or leave the screen. Leaving releases the in-memory profile.

Identity mode implements activation/ISO-DEP identity only, as the fork's DESFire
`EmulateUid` feature does. It deliberately bypasses the legacy DESFire stub and
default Type 4 NDEF responder. No application/file contents or authenticated
DESFire transactions are emulated. Hardware errors stop the listener; cancellation
stops it and releases the RF reservation and sleep inhibition.

The typed v4 codec retains the fork's `PICC`, `Application`, key-version and file
fields, ATQA display byte order, optional ATS interface/historical bytes and
optional free-memory/flags fields. Absent file contents remain absent. Additional
`Highboy ... Known` and key-known flags preserve unavailable metadata across
Highboy reloads. A partial file with unavailable settings can be saved/reopened
here but is not guaranteed to load in the fork, whose schema requires those
settings. This is separate from the generic NFC FILES archive path.

Limits are 128 applications, 32 files per application, 14 keys/access-right sets,
128 KiB of acquired contents in total, four- or seven-byte UIDs and 32 ATS bytes.
The text codec accepts documents below 1 MiB and at most 65,536 input lines. Duplicate
keys/IDs, invalid geometry/lengths and out-of-range counts are rejected. Limits
produce explicit errors instead of silent truncation. Saves use the atomic storage
writer with exclusive numbered destination reservation; SD failure is reported
while the successfully acquired profile remains available in RAM.

`test_desfire.py` exercises all six file types, optional/denied data, native fallback,
key flags, cancellation, malformed documents and typed round trips under ASan/UBSan.
`test_desfire_transport.py` covers production native/wrapped additional-frame
handling, response capacity, empty frames and mid-chain cancellation.
`test_desfire_identity.py` covers saved identity setup and injected listener
startup/transport failures with resource cleanup. The shared UI regression also
covers DESFire page/load/emulation dispatch and cancellation.

P4 compilation and host checks are required; repeated physical read/load/emulate
cycles with a reader remain board acceptance tests. Only the P4 firmware changes.

### FeliCa structured workflow

The FELICA screen reads Lite/Lite-S and Standard profiles. Standard traversal
collects systems, areas, services, key versions and public blocks; Lite stores
28 block statuses and supports authentication with a supplied 16-byte key.
Protected or unavailable contents remain unavailable. Standard encrypted
services and unknown-key recovery are not implemented by this workflow.

- OK reads and saves a new `felica_NNNN.nfc` under `/sdcard/nfc/dumps`.
- UP/DOWN browse identity, metadata and block details.
- RIGHT accepts a saved filename, or `key:` followed by 32 hexadecimal digits.
  `key:` alone clears the key. The supplied key is cleared when leaving the screen.
- LEFT emulates the loaded/read profile. BACK stops the operation; accepted
  reader writes save a new profile, preserving the original file. Storage failures
  are reported instead of claiming that changes were saved.

Import supports Flipper NFC v4 envelopes with FeliCa data formats 1–4; export
writes format 4. Profiles preserve multiple systems and repeated per-system keys.
Limits are 16 systems, 1024 area/service nodes per system, 4096 public blocks in
all systems and a 1 MiB text file. Out-of-range profiles fail explicitly.
The optional `Highboy key known` extension prevents an unavailable key from
becoming an all-zero authentication key. Successfully authenticated Lite profiles
contain the supplied key, as in the reference format; treat those dumps accordingly.

The listener handles polling and discovery, public reads/writes, Lite MACs,
access restrictions and counter replay rejection. Field loss clears authentication
and reloads memory-configuration state. SPI/target errors propagate to the worker.
Response timing bytes are widened during emulation, following the fork's software
listener approach. Host tests cover protocol/codec/crypto and UI/service cleanup;
physical interoperability and repeated field-entry behavior remain to be tested
on the board. See [the fork comparison](FORK_COMPARISON.md#felica).

### NTAG4xx workflow

The NTAG4xx screen matches the reference fork's identification and identity-only
emulation scope. GetVersion supports exactly 28 or 29 bytes, including the
optional fabrication-key ID. Models 413 DNA, 424 DNA and 424 DNA TagTamper have
specific labels; unknown versions retain their raw values without guessing a
model. UP/DOWN shows identity, nominal memory layout, hardware/software version,
batch, manufacturing date and fabrication-key metadata (not an authentication key).

OK reads and saves `ntag4xx_NNNN.nfc` in `/sdcard/nfc/dumps`. RIGHT loads a filename
from that directory and exports a new numbered copy. LEFT starts saved identity
emulation; BACK stops it. UID, ATQA, SAK and ATS are replayed. Application commands,
NDEF contents, SDM and authentication are not emulated by this feature. Generic
Type 4 NDEF emulation is a separate workflow.

Files use `Filetype: Flipper NFC device`, version 4, device `NTAG4xx`, and the
fork's `PICC Version`/ISO14443-4A fields. The importer validates UID size, ISO-DEP
SAK, ATS interface presence/length, hex lengths and duplicate recognized fields;
it accepts CRLF and comments. Import is bounded to 8 KiB. Export normalizes the
optional version tail to 29 bytes, zero-filling it when absent, as the fork does.
The optional `Highboy CC` and `Highboy NDEF` hex fields preserve public captures;
NDEF is bounded to 1024 bytes. Absent data stays absent, while an empty successfully
read NDEF remains distinguishable. NDEF read errors are displayed separately from
a successful version read. No protected-content credentials are guessed.

SD failures propagate to the screen while a successfully read profile remains in
RAM. RF reservation, sleep inhibition and target teardown follow the protocol
worker lifecycle. Tests cover typed files, reader failures, UI and lifecycle;
physical read/replay timing on the board still requires validation.


## Type 4 NDEF workflow

The NDEF screen supports Type 4A mapping 2.0 independently of NTAG4xx identity
replay. OK reads a physical tag, RIGHT loads a `.nfc` filename from
`/sdcard/nfc/dumps`, LEFT emulates the loaded/read message, DOWN stages a write,
and UP stages creation/completion of the NDEF application on DESFire. Writes and
creation require a second OK; BACK cancels. Type 2 reading remains available,
but does not create a Type 4 emulation profile.

Type 4 reads save numbered `t4t_*.nfc` profiles. The Flipper v4 codec preserves
UID/ATQA/SAK/ATS, empty NDEF and repeated 16-byte `NDEF Data` records. Optional
`Highboy CC` contains big-endian MLe, MLc, NDEF FID, full file capacity, then
read/write access bytes. Fork files without that extension default to a 2048-byte
file, expanded when needed to hold the imported message. The implementation
supports 4/7-byte UIDs and up to 32766 payload bytes (32768 including NLEN); larger files fail
explicitly. CC parsing searches bounded TLVs, including extended TLV lengths,
with a 1024-byte CC limit.

The listener handles NDEF application/file selection and READ/UPDATE BINARY,
checks access permissions and bounds, and resets selection on field/session
restart. It uses the existing ISO-DEP target fragmentation engine. Accepted
session writes are saved to a new profile when emulation stops, including on
transport failure; failed SD persistence is reported and data remains in RAM.
This models NDEF file contents, not vendor authentication, SDM or secure storage.

Physical writing checks target CC permissions and capacity, clears NLEN before
payload writes, and commits NLEN last. Completion is reported only after reading
back and comparing NLEN and the entire payload. Interrupted writes can leave an
empty/incomplete target; cancellation is checked before writing and during
verification, while the bounded payload-write primitive finishes its current
operation before cancellation is observed.

Creation follows the fork's DESFire application parameters: native AID EEEE10,
ISO DF E110/name D2760000850101, CC E103 and a 2048-byte NDEF file E104. It checks
GetVersion before mutations, does not delete applications or alter keys, and
creates missing files or resumes a matching partial application. Existing file
type, communication/access settings and size must match before proceeding. A
matching CC is preserved; a blank CC can be initialized, while a nonblank
incompatible CC is rejected. Existing NDEF contents are never cleared by this
action. Denied creation is reported; interruption can leave a partial application. Creation is not generic formatting of
NTAG, arbitrary Type 4 chips or ISO14443-B.

Host validation: `tools/nfc_api/test_t4t_profile.py` covers codec/listener,
permissions, reset, creation command sequences and failure gates, CC TLV parsing,
NLEN capacity, chunking and interrupted writes. The shared UI test covers explicit
confirmation and cancellation; archive tests cover repeated NDEF fields. Actual
RF read/write/emulation and creation still require validation on Highboy hardware.

### Reader mapping primitives

- Reader primitives support mappings 1/2/3, 2/4-byte NLEN and extended offsets.
- Keep bounded CC TLVs, exact response lengths and interrupted-write handling.
- The saved-profile workflow still requires a 2-byte NLEN and its existing size limit.
- Tests: `tools/nfc/test_t4t_reader.py` and `tools/nfc_api/test_t4t_profile.py`.

### Target scope

- Remove the placeholder DESFire responder from generic A/B targets.
- Preserve identity-only DESFire/NTAG4xx and the existing NDEF/Plus listeners.
- Generic Type 4A rejects unsupported classes/instructions explicitly.
- Tests: `tools/nfc_api/test_t4t_blocks.py`, `test_desfire_identity.py`.

## EMV inspector

The bank-card screen reads up to eight PPSE applications, performs SELECT,
PDOL/GPO and AFL record reads, then queries optional metadata and transaction
logs. It displays PAN, cardholder/application names, dates, AIP, country/currency,
PIN tries and counters only when obtained. `read` means the required application
flow succeeded and a PAN was obtained; `partial / failed` retains acquired data
and shows the APDU status/error. Optional fields may legitimately be unavailable.

Controls after reading: **UP/DOWN** changes the detail/log page, **LEFT** changes
application, **RIGHT** opens a filename from `/sdcard/nfc/dumps`, **OK** scans
again, and **BACK** exits. Each application is automatically saved as
`emv_NNNN.nfc`; failure to save is shown while the data remains available in RAM.
Opening a file performs no card communication. Imported and exported files use
the fork's EMV format, with Highboy extensions for availability and log records.

Acquisition now lives in the [EMV inspection service](../nfc_emv/README.md);
the native screen only owns presentation and copied results.
The worker releases the RF field and the no-sleep lock on success, cancellation
and failure. It sends SELECT, GPO, READ RECORD and GET DATA, without payment
completion, PIN verification or emulation. Metadata is not printed to serial logs.
PDOL uses the reference terminal profile, including its synthetic amount/date values.

Run `python3 tools/nfc_api/test_emv.py` for the synthetic host regression suite.
Physical card and RF validation is still required. EMV, NTAG4xx and Type 4 share the ISO-DEP text header encoder to avoid
duplicating serialization code and the generated license notice. No partition
migration is introduced.

### Metadata validation

- Validate selected AID and bounded PDOL descriptions before updating metadata.
- Retain PPSE priority and sanitize display labels.
- Keep the existing read-only EMV workflow and record limit.
- Test: `tools/nfc_api/test_emv.py`; no payment or card emulation is added.

## Persistent profile memory

The Type 4 profile (32,824 bytes) and the eight EMV application profiles
(9,184 bytes) reside in external BSS/PSRAM on P4. These task-context data models
are not DMA buffers or interrupt state. Keeping them out of internal BSS
recovers 42,008 bytes of internal RAM even when the NFC screens are closed.
The board profile requires PSRAM and enables external BSS. Transport DMA buffers,
task stacks and synchronization objects retain their existing placement.

## Discovery deadlines and target DMA

The ST25R3916 TX wait retains receive status consumed alongside TXE, so a
fast tag response remains visible to the subsequent RX wait. Clearing IRQs
before a new exchange also clears this software latch. IRQ reads propagate
SPI failures. TX, RX and FIFO waits use monotonic elapsed-time deadlines,
including SPI transfer time, rather than counting polling iterations.
Automatic discovery still cycles NFC-A/B/F/V: each technology needs its own
RF configuration. No-card probes now respect their configured time budgets.

The Classic transparent TX DMA buffer holds 832 symbols (3,328 bytes), enough
for the maximum 162-bit response, framing and DMA alignment without a
mid-frame refill. The three card serialization scratch buffers live in PSRAM;
they are task-context storage buffers, not DMA memory. The RMT DMA allocation
remains internal. Type 2 ACK/NACK uses a separate short target preparation:
the SOF, four data bits and termination occupy 26 symbols plus the RMT EOF,
within one 48-symbol hardware block. This path does not allocate a DMA buffer
or refill during the reply. Short mode rejects longer frames and NFC-V/Texkom
calls; full target mode retains its existing DMA configuration. Both modes
restore SPI routing on allocation/transmission failure and release the channel
on frontend deinitialization. `tools/nfc_api/test_irq_wait.py` covers simultaneous TX/RX
interrupts, error handoff, stale-state clearing and deadlines with slow SPI;
`test_transparent.py` checks waveform generation and allocation cleanup.

## Classic authentication latency

NFC SPI transactions use synchronous polling while retaining the shared-bus
lock and RF ownership checks. Register and FIFO transfers no longer require
an interrupt-driven task wake-up for each operation in the nonce/response
exchange. The reader does not print the nonce between receiving it and sending
the encrypted reader response. This removes avoidable latency; it does not
make an unknown sector key valid. A silent card after the reader response can
still mean a rejected key or lost RF communication.

`test_classic_auth.py` now checks the outgoing 72-bit response and its encrypted
parity with a separately initialized simulated card, then generates At from
that card state rather than copying the reader's state. It also retains invalid
At/parity and SPI-failure checks. Physical dump validation remains necessary.

### Authentication verification

- Verify encrypted At and parity before accepting a sector session.
- Clear failed authentication state; retain nonce timing and scoped CRC handling.
- Stop printing recovered sector keys in dump progress logs.
- Test: `tools/nfc_api/test_classic_auth.py`.

## Integration regression coverage

- Run the Python test entry points in `tools/nfc/` and `tools/nfc_api/`.
- Cover crypto vectors, malformed frames, storage compatibility and injected bus failures.
- macOS fixtures avoid the system `strlcpy` macro; production code is unchanged.
- Tests use simulated peers. Passing them does not establish RF interoperability or range.
- Existing AES/I2C, Plus, SLIX, profile/archive workflows and NFC UI remain in place.


## Classic block reads and reader key recovery

The native Read Tag flow now offers Mini (20 blocks), 1K (64) and 4K (256),
including 16-block sectors 32–39. Authentication uses the final four UID bytes
for seven-byte cards. Key B exposed by valid trailer access conditions is
preserved even when that key cannot authenticate. Keys from the cache are always
verified against the physical card before being marked known.

Block reads retain their result in RAM without creating dump files. BACK from
results/errors returns to the identified card's options; BACK during a read
requests cancellation, waits for RF cleanup, then returns to those options with
any verified partial data. **View read blocks** reopens the retained result at
the last selected block without RF activity. **Read blocks again** explicitly
starts a new read; a failed attempt with no data leaves the previous result
available. A new scan or leaving the Read Tag session discards unsaved data.

**Save card and dump** (also OK in the block viewer) opens the name editor and
saves identification plus the current result. Without block/key data the action
remains **Save identification**. Dump storage runs in a worker; navigation waits
for completion. A failed dump save reports the failure and keeps the RAM result
for retry; the saved identification remains in the library. Repeating Save on an already saved result does not
create another dump. Complete and partial results save a Flipper v4 `.nfc` under
`/nfc/dumps`. Unknown bytes and unknown trailer keys are `??`; incomplete data is
never exported as a complete binary. Complete blocks plus both keys also produce
an image of 320, 1024 or 4096 bytes. Names are selected without replacing older
profiles. The shared dump saver holds the microSD access lease from directory/path
selection through all writes, closes and failure cleanup. USB Storage ownership
or an unavailable card rejects saving without opening files; the RAM result stays
available for retry. Host fault injection checks lease refusal, binary-open failure
and close failure, with lease release and preservation of older captures.
The strict emulator loader still rejects incomplete profiles. Known
keys persist for a subsequent read; merging prior partial block data is not yet
implemented.

The protocol service also has owner-scoped Classic capture and explicit-save
operations. A capture reserves the NFC frontend across selection and reading,
retains its identity and block/key validity in PSRAM, and publishes progress.
Stop preserves partial data; owner release discards it after the worker drains.
Idle page queries format a temporary PSRAM snapshot outside the state lock.
Save requires a matching owner's retained data and can be retried after failure.
HostLink START selector 42 starts the capture; selector 43 plus its current
little-endian ticket saves it. Both return a new ticket. Detail pages accept idle
Classic DONE/ERROR/CANCELLED results while other technologies retain the DONE gate.
The browser adds Classic full capture to Read NFC tag and exposes pages plus
explicit save/retry after completion or Stop. Close releases the idle capture with
START selector 44 and the current ticket; the server echoes that ticket and
accepts repeated release requests until a newer operation invalidates it. A lost
or malformed acknowledgement leaves Close retryable rather than silently
abandoning the retained allocation. Active captures must stop first.
Host tests cover ownership, partial-save retry, release retries and acquisition failure cleanup;
physical capture via Companion remains unvalidated.

After identifying a Classic card, **Extract reader keys** starts a capture-only
listener using its identity. Remove the card and present High Boy to the reader
repeatedly, then press OK. BACK cancels. The worker stores two independent fresh
authentication transcripts per sector/key type, excludes nested authentication,
stops RF, and runs MFKey recovery offline. Verified results are added to the user
dictionary; the UI reports validated and persisted counts separately. A fresh
card authentication is still required to establish that a reader key belongs to
the card. Reader attempts are not guaranteed to yield recoverable pairs.
Flipper-compatible capture logs stay on SD under `/nfc/mfkey`; no secret keys or
transcripts are printed to the console by this workflow.

The prior `mf_nested.c` constructed reader responses using a different key and
passed them into MFKey as if captured. This cannot recover an unknown target key.
Its legacy entry points now return `ESP_ERR_NOT_SUPPORTED`, clear outputs and do
not send RF commands. Card-only nested/static-nested/hardnested recovery remains
unimplemented. MFKey reader recovery is not a substitute for these algorithms.

### MFKey algorithm origin and local adaptation

State-recovery construction is derived from GPL-3.0-or-later CRAPTO1 by bla
(2008–2014) and Proxmark3 contributors. References are:

- `flipperdevices/Flipper-iOS-App`, revision
  `2c1c8531953110631ca471251280a1602d118011`, package `MFKey32v2`,
  `Sources/CCrapto1/{crapto1.c,crypto1.c}` and the package's published XCTest vector.
- `noproto/FlipperMfkey`, revision
  `9928b2ee117f0ed6e5e202f7c06f8ce5797382fa`, `dev/mfkeymin.c` and
  `dev/standard_tests/a0a1a2a3a4a5_only.log`.

This local algorithm adaptation is necessary because the reference iOS recovery
allocates approximately 50 MiB including buckets and candidate states; High Boy
has 32 MiB PSRAM. The adaptation uses two bounded 8 MiB PSRAM tables, in-place
feedback grouping, streamed candidate verification and cooperative cancellation.
It has no internal-memory fallback. Failure and cancellation clear output keys.
It does not import upstream app/UI/runtime dependencies. To update, compare the
pinned recovery/rollback construction, preserve GPL attribution, and rerun the
independent vector, failure and cancellation tests before hardware qualification.

Host validation: `tools/nfc_api/test_mfkey.py` checks two published vectors and four
vectors generated independently using the pinned CCrapto1 implementation,
including zero/all-one keys and equal card nonces with independent reader nonces.
It also checks corruption, duplicate/invalid inputs, each allocation failure and
cancellation at several stages. `test_mfc_dump.py` exercises production reader
logic with a scripted RF adapter; `test_reader_capture.py` exercises the actual
capture path, byte order, unknown-key behavior, bus-release callback ordering,
short/failed frames and nested exclusion. These host tests do not establish RF
interoperability or full Flipper parity. Device qualification is recorded with
the build/test artifacts; the earlier door-reader failure remains unresolved.

The adapted CRAPTO1 construction retains the original attribution:

> Copyright (C) 2008-2014 bla <blapost@gmail.com>
> Copyright (C) Proxmark3 contributors. See the upstream AUTHORS.md for details.

GPL-3.0-or-later redistribution, modification and warranty terms apply; the
project's GNU GPL license supplies the license text. The upstream source above
retains its complete original notice. `test_mfkey_workflow.py` additionally
checks orchestration, duplicate/mixed-UID rejection, antenna release before
recovery, busy ownership, startup/allocation/persistence failure and cancellation.


### Hardware qualification and read follow-up (2026-11-18)

`parity03` was installed and byte-verified on the P4 with no new backup and no
changes outside its application. A public Proxmark3 1K fixture produced 63/64
blocks on the first run and 64/64 on a repeated run with RF recovery passes; all
1024 bytes of the complete `.nfc` profile matched the fixture. The first partial
file retained exactly the unread block as unknown.

A fresh reader-authentication capture using a public test key then recovered one
key on the P4 in approximately 28 seconds. The saved dictionary entry matched
the reader's key exactly. Recovery allocated its 16 MiB PSRAM tables and released
them afterward. BACK and no-tag timeout navigation were observed on the device.

A 4K fixture with a seven-byte UID was identified, but its initial `parity03`
read failed to obtain blocks. Independent trace verification confirmed correct
CUID and reader cryptograms. Selection failures caused the common A-key attempt
to be missed; B authentication could succeed while the fixture denied data reads
under its readable-Key-B access conditions. This is not a qualified 4K read.

The follow-up reader now revisits the missing A key immediately when B grants no
readable blocks. Its UI has no field animation during block reads and redraws
progress only when changed, at most five times per second, reducing shared-SPI
traffic. A fault-injection test requires a readable first sector to be preserved
before moving on. The generic worker groups callbacks/context in a configuration
structure; the existing 1K entry point remains an adapter.

Dictionary append commits to SD before adding a new in-memory entry. Every
write and `fclose` is checked, including delayed flush failures; a leading newline
isolates a previously interrupted line. A failed append cannot become a falsely
successful duplicate on the next retry. `test_key_persistence.py` covers failure,
retry and durable duplicates; `test_key_append.py` injects open, write and close
failures into the production append function.

With approximately 1 cm antenna separation, `parity04` selected the seven-byte
UID and saved all 256 blocks and 80 keys. One block differed from emulator RAM:
block 128 was all zero. The matching Proxmark3 revision `9f1423553` has a boundary
error in [SectorTrailer](https://github.com/RfidResearchGroup/proxmark3/blob/9f1423553/armsrc/mifareutil.c#L993):
`SectorTrailer(128)` returns 131 instead of 143. Its
[data-read permission check](https://github.com/RfidResearchGroup/proxmark3/blob/9f1423553/armsrc/mifaresim.c#L114)
therefore uses ordinary block 131 as access bits and masks the reply to zero for
this fixture. All other 4080 bytes matched. A separate public fixture changes
only bytes 7–8 of data block 131 so this simulator error allows the read; the
actual trailer 143 and High Boy firmware are unchanged. Final comparison and
installation evidence are recorded in the verification artifacts. On `parity05`,
the adjusted fixture read 256/256 blocks in approximately 17 seconds, with all
4096 bytes matching. A fresh reader capture at block 128 (sector 32) with this
seven-byte identity recovered a second public test key in approximately 40
seconds and durably appended the exact key to SD. The 16 MiB recovery workspace
was released, and the device returned to Home with the NFC listener idle.


The `parity06` application adds the compact saved-state layout without changing
the radio/recovery algorithms. It was app-only flashed and fully verified, with
PSRAM self-test and the paired C5 handshake passing. A final 4K read after a
Proxmark reset matched all 4096 fixture bytes in approximately 49 seconds.
Earlier runs in both orientations had selection timeouts and partial results;
a successful complete read is not a claim of stable operation in every attempt.
Initial Mini identification/read attempts were also intermittent. Independent CCrapto1 verification of 71 captured Mini reader responses
confirmed the four-byte UID and generated cryptograms for the dictionary keys
actually attempted. Missing standard-key attempts coincided with selection or
nonce-reception failures. These results do not establish the physical cause.


After the Proxmark failed to reappear on USB, connecting it directly to the Mac
restored the connection. The same public Mini fixture (UID `AABBCCDD`) then read
20/20 blocks and 10/10 keys on `parity06` in approximately 1.6 seconds; all 320
saved bytes matched. The failed attempts remain in the evidence. The connection
change and subsequent success do not prove the hub was the sole RF cause.

The Mini read was repeated in landscape with Cyber Blue: 20/20 blocks and all
320 bytes matched in approximately 1.6 seconds. Portrait Default and landscape
Cyber Blue result screenshots show the saved-state text and block data without
overlap. The original display settings were restored after these checks.

The central NFC listener sets a periodic info LED while RUNNING and clears its
activity source only after RF cleanup. Radio callbacks never perform LED I2C.

### Legacy key dictionary migration

MIFARE Classic initialization migrates legacy `nfc_dict` NVS keys into the user
dictionary. It retains the legacy namespace if any recorded key cannot be read
or appended to microSD; a partially successful migration is retried on the next
initialization. Namespace cleanup is attempted only after every recorded key is
persisted, and erase/commit failures are reported. This avoids destroying the
only stored copy when SD is absent or a write fails.
