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

# Authentication

Highboy exposes **HID → Authentication** for TOTP/HOTP accounts and a USB FIDO2
security key with discoverable credentials (passkeys). 2FA and MFA describe how
these methods are used by a relying party; they are not additional code formats.
This feature does not implement SMS/email authentication or biometric matching.

## Layers and navigation

- `Service/authenticator`: OTP parsing/calculation, encrypted vault, CTAP backend,
  serialized worker and copied snapshots. It has no LVGL dependency.
- `Drivers/tusb_desc`: exclusive runtime FIDO HID/CDC profile, bounded report queue.
- `Applications/ui/screens/hid`: vault/account/passkey screens and physical
  confirmation. The existing HID submenu also retains BadUSB.
- `Service/host_link/host_link_auth.c`: the same authenticated command contract for
  USB, BLE and embedded HTTP. `companion_web/src/authenticator.mjs` uses that
  contract, with no separate HTTP-only authenticator endpoint.

Unlock/create → accounts or passkeys → BACK returns to Authentication. Leaving
Authentication locks a locally owned vault and waits for cleanup. A second BACK
while cleanup is pending may return to HID; the worker retains its resources.
Date, region, time zone and automatic NTP belong to **Settings → Date & time**.
The Authentication shortcut locks the vault, opens these settings and returns to
Authentication; reopening the vault requires its password. TOTP uses UTC, never
the selected display time zone. HOTP and random passkey generation do not depend
on synchronized time. See [system time](../sys_time/README.md).

In **TOTP / HOTP accounts**, LEFT selects the previous account and RIGHT the next,
wrapping at both ends. The small arrows beside the account name provide the same
actions by touch; there is no separate Next account menu row. The footer shows
`L/R Codes`. Navigation never advances a HOTP counter. One pending direction is
coalesced while a service request is in flight, then retired on BACK or screen
replacement. Empty lists do not repeatedly wrap. The Companion has Previous and
Next controls using the same service and stable record IDs.

**FIDO2 / Passkeys** is a status view with one USB toggle: physical OK or tapping
the USB symbol starts/stops the authenticator. The footer changes between Start,
Stop and Wait. Green Active distinguishes Waiting for USB from USB connected;
red Stopped means the profile is inactive, and amber identifies pending work.
Failures remain visible with Stop available for cleanup. BACK during startup
waits for admission before requesting Stop; BACK while active stops it and keeps
the status view, and BACK after confirmed stop returns to Authentication.
Physical approval remains a separate prompt; starting USB never approves a
registration or login. The Companion also uses one checked toggle and live status.

The native screen refreshes at 200 ms, requests TOTP at most once a second and
shows remaining validity. HOTP is generated only by an explicit action. Entry
labels and issuer are bounded UTF-8; add accepts an `otpauth://` URI. The browser
provides the same account operations and live status. It never approves physical
presence through a wire command. A Companion- or console-owned request opens a native
confirmation over the current screen without navigating away from Companion.
Simulated button presses do not advance the driver's physical-press counter.
Opening/held gestures, old tickets and late responses cannot authorize another
request; Approve requires a fresh physical OK press after the opening guard.

## OTP URI compatibility

All interfaces import through the same `auth_otp_parse_uri` implementation. The
URI follows the [Key URI format](https://github.com/google/google-authenticator/wiki/Key-Uri-Format):
`otpauth://totp/LABEL?secret=BASE32` or `otpauth://hotp/LABEL?secret=BASE32&counter=N`.

| Field | Supported values |
| --- | --- |
| Label / issuer | At most 64 UTF-8 bytes each; percent escapes such as `%3A`, `%20` and `%2B` are decoded. Encode spaces as `%20`; a literal `+` remains a plus. |
| Secret | 1–64 decoded bytes of canonical Base32, uppercase or lowercase, with omitted or complete trailing `=` padding. Spaces, hyphens, invalid lengths and nonzero unused bits are rejected. |
| Algorithm | `SHA1` (default), `SHA256`, `SHA512`. |
| Digits | 6 (default), 7 or 8. |
| TOTP period | 15–120 seconds, default 30; `counter` is not accepted for TOTP. |
| HOTP counter | Required unsigned decimal 64-bit value; `period` is not accepted for HOTP. |
| URI | At most 1024 bytes; known parameters cannot repeat. Malformed text, escapes, numeric values or bounds fail before any vault write. |

For example, the reported URI with `batman%3Auser`, SHA1, six digits and a
30-second period is supported **when its secret is valid Base32**. `FEIJAO` is
not valid: six unpadded symbols cannot encode a whole number of bytes in
[RFC 4648 Base32](https://www.rfc-editor.org/rfc/rfc4648.html#section-6).
The [TOTP demo](https://totp.gauravnegi.in/) reviewed on 2026-12-20 silently
discards leftover bits for this input; its accepting the input does not establish
URI validity. Use its **New secret** button for a fresh test secret and copy the
complete URI. Its SHA1/SHA256/SHA512, 6/8-digit and 30/60-second choices are
covered by the production import/code tests. The demo uses form encoding for
query fields, so an issuer containing spaces appears with literal `+` unless
those query spaces are percent-encoded; this affects metadata, not OTP codes.

Rejected imports leave saved accounts unchanged. Native UI reports `Invalid URI`
with guidance to check Base32 and OTP parameters; the Companion provides the
same guidance for an acknowledged ADD failure with `ESP_ERR_INVALID_ARG`.
Storage, transport and other failures remain distinct. The raw wire contract and
vault format are unchanged; invalid secrets are never truncated or repaired.

## Persistent microSD vault

The files are `/sdcard/authentication/vault0.bin` and `vault1.bin`, plus temporary
files used by the existing atomic writer. Ordinary firmware/OTA updates do not
remove or rewrite this directory. The password is not stored in NVS. Unlock
requires the original password (8–128 UTF-8 bytes) and the card. There is no
password recovery or automatic reset on a read, authentication or version error.
Formatting/replacing the card or explicitly deleting these files loses its data.
Keep a backup and other recovery methods with the account provider.

Format version 1 uses a 64-byte authenticated header, 96 fixed records of 1036
bytes and a 16-byte AES-256-GCM tag. The header carries the version, generation,
16-byte salt and fresh random 12-byte nonce. PBKDF2-HMAC-SHA-256 (210000 iterations)
derives the 32-byte vault key. PSA supplies the cryptographic primitives and RNG;
no time-based key generation is used. PBKDF2 uses the same 210000 SHA-256 HMAC
rounds and one 32-byte output block as the original SDK derivation. The service
executes at most 64 HMAC rounds between checkpoints, blocks for one RTOS tick
outside locks and checks cancellation before/after the delay. This lets the
core-0 monitor and idle task run while core 1 renders. The SDK's monolithic
PBKDF2 call does not provide these checkpoints; splitting the standard derivation
preserves existing vault keys and file format. Cancellation at a derivation
checkpoint wipes the partial key and releases SD/power ownership before any
new vault write, without publishing READY. Stack-watermark scanning likewise
happens outside the shared spinlock.
The capacity is shared by OTP entries,
resident FIDO credentials, FIDO PIN metadata and counters; it is not 96 passkeys
plus 96 OTP accounts. Credentials are encrypted at rest but available to the
owned worker while unlocked; this is not secure-element isolation.

Writes alternate generations and use checked write/flush/close/rename followed
by authenticated readback. Startup considers both committed and temporary slots,
rejects ambiguous generations and fails closed on corrupt committed data. A
failed commit blocks further mutations until close/reopen. A malformed temporary
file is not a valid replacement. HOTP advances and persists its counter before
publishing the code; FIDO counters likewise persist before a successful response.
Loss of a response can consume a counter, so clients never retry a mutation
automatically. Restoring an older external card backup can roll counters back;
the filesystem does not provide hardware monotonic rollback protection.

The SD lease stays held until the vault is closed. Vault/staging, CTAPHID messages,
request copies and USB reports use bounded PSRAM allocations without bulk
internal fallback. The worker has a 16 KiB internal stack on `SYS_CORE_RADIO`,
uses the background priority policy and retains its no-sleep lease while unlocked.
Snapshots expose its measured minimum free stack; host tests cannot establish the
actual hardware stack/heap margin. A 30-second controller lease, transport
retirement, USB removal after connection, close or resource revocation cancels
work. USB, route, grant and power failures retain cleanup ownership for retry.

## Manage vault: password, deletion and backup

While unlocked, **Manage vault** offers Change password (entered twice), Export
backup and Delete entire vault (separate Cancel/Erase confirmation). BACK from
confirmation returns to maintenance, then to Authentication. These operations
run in the existing worker, with live pending/completion/error state; they do
not block LVGL. Stop the USB authenticator before using maintenance. Changing
password preserves every record, including the FIDO PIN, credential IDs and
counters. It does not change the PIN itself.

Password replacement derives a new salt/key, writes and authenticates a complete
snapshot in `/sdcard/authentication.next`, then renames the current directory to
`authentication.previous` and the staged directory to `authentication`. The old
directory is removed only after the replacement is installed. Cancellation is
checked during derivation and before the rename pair, never halfway through that
pair. A failure before replacement leaves the old vault; after the first rename,
reopening restores the old directory if there is no current directory. After the
second rename, opening validates the new vault before cleaning the previous one.
An unconfirmed replacement requires lock/reopen; try the new password first, then
the old one if replacement never committed. Orphaned staging without a current or
previous vault is refused rather than overwritten by Create.

Delete renames the active directory to `authentication.deleted` before removing
its known vault files. That tombstone lets the next open finish an interrupted
deletion without resurrecting older slots. Cleanup errors remain errors and may
be retried; unknown files are never recursively removed. This is filesystem
deletion, not guaranteed physical erasure of flash cells. Exported backups are
separate and are **not** deleted or re-encrypted by either action.

Export writes a checked, self-contained **99536-byte version-1 encrypted snapshot**
to `/sdcard/authentication.backups/NAME.bin`. Names have 1–48 ASCII letters,
digits, hyphens or underscores; do not include `.bin`. Existing destination or
`.tmp` files are refused. A failed export leaves the active vault usable; use a
new name after investigating/removing an incomplete export. No decrypted export
is created. The Companion exports and then downloads this exact file through the
existing bounded Files transport; a failed/cancelled download never repeats the
export. The SD copy remains available through Files. Verify the browser actually
saved the complete download before relying on it.

To restore on a replacement microSD:

1. Keep Highboy's vault locked and USB authenticator stopped. Prepare the new
   card normally, without formatting a card containing the only backup.
2. Create `authentication` at the card root and copy the exported file there as
   **`vault0.bin`**. Do not mix it with old `vault1.bin`, `.tmp` files or transaction
   directories from another vault. On an existing card, preserve the old complete
   directory separately before attempting replacement; there is no in-place
   import/overwrite command.
3. Insert the card and unlock using the password in effect **when the backup was
   exported**. Header, authentication tag and records are validated on open.
   A newer firmware must still support this vault format.

The snapshot contains OTP secrets and HOTP state, resident passkeys, FIDO PIN
metadata and FIDO counters; it is not tied to the old card serial number. Changes
made after export are absent. An older backup restores older HOTP/passkey counters,
which can cause provider desynchronization or rollback warnings; some providers
require account recovery/re-registration. A password change does not revoke older
backup copies. Physical SD power-loss durability still requires hardware testing;
the host suite injects failures and process interruption around filesystem calls.

## Terminal / UART

`auth help` lists the same service operations; see [console commands](../console/README.md#authentication-auth).
Create/unlock return a ticket immediately. Poll `auth status` to distinguish
accepted work from completion and renew the 30-second controlling lease. Console
sessions use their own owner value and cannot take over a native/Companion vault.
Passive status of another owner does not renew that owner's lease, and an unrelated
Companion disconnect does not cancel a console session. No command approves
physical presence. A FIDO2 client/site registers passkeys after `auth passkey start`;
it is not possible to register an arbitrary passkey by importing an OTP URI.
The CP2105 UART is preferable for this workflow: USB Companion cannot start the
conflicting FIDO USB profile, and without status polling the console lease expires.

## FIDO2 compatibility and dependency provenance

Passkeys use standard ES256 / NIST P-256 through the pinned SDK PSA implementation.
This release does **not** advertise post-quantum passkeys. It uses interoperable
FIDO2/CTAP2, including discoverable credentials, client PIN protocols 1/2 and
physical presence; supported options are reported by GetInfo. It does not claim
FIDO certification, hardware attestation, biometrics or U2F support. The computer's
FIDO2 client manages PIN setup/change and credential management. Reset requires
physical confirmation and erases FIDO records/PIN only, preserving OTP accounts.

The USB profile is `CAFE:4006`, FIDO usage page `F1D0`, usage 1, 64-byte IN/OUT
reports, no report ID, plus CDC. It is mutually exclusive with keyboard/mouse,
MSC, USB Host and voice profiles, and uses the normal mux/resource managers.
Changing this profile disconnects USB Companion, so `PASSKEY_START` explicitly
returns `SPI_STATUS_UNSUPPORTED` on that transport. Status explains the conflict.
Start from native UI, BLE Companion or embedded WebUI while USB is available;
OTP/vault management remains supported on every Companion transport. USB passkey
transport itself is USB HID, not CTAP over BLE or HTTP.

The production CTAP engine is a pinned, minimal local adaptation of
[LionKey](https://github.com/pokusew/lionkey/tree/c1518f2bed07eca4ab3736beaf9177b7e18d1a45)
(MIT), using its pinned
[TinyCBOR](https://github.com/pokusew/tinycbor/tree/8c72b3e9e3f47d81616f9f9d76358ec2fe619b5c)
source and original licenses. This is a scoped Component Manager exception:
the upstream STM32/demo platform is not an IDF component, and its demo crypto and
RAM-only storage must be replaced by the SDK PSA, checked SD vault and Highboy
presence/USB adapters. The subset is explicitly registered by `sources.cmake`;
no generated `managed_components` source is modified. `upstream.json` records
original hashes, pinned revisions and the reviewed Highboy AAGUID patch. A separate
TinyCBOR compatibility patch preserves the SDK's C23 `unreachable` macro. The AAGUID is
`b03c31e8-7639-48a9-b276-763125455c09`.

To update, fetch the pinned upstream revision, preserve notices, review upstream
API/record-layout changes, explicitly migrate persistent records if necessary,
reapply/review the patches listed in `upstream.json`, update hashes and run the production core,
interop, worker, native UI and client tests. Do not silently replace versions or
change the vault/PIN/credential representation without a migration.

## Companion wire contract (category `0x16`)

All integers are little endian. A single controller owns a vault ticket. These
operations run only after the existing Host Link authentication envelope. There
is deliberately no remote physical-confirmation opcode.

| Operation | Request | Response |
| --- | --- | --- |
| `01 OPEN` | create byte 0/1, password UTF-8 bytes (no NUL) | nonzero `u32` ticket; work is asynchronous |
| `02 STATUS` | `u32` ticket | 436-byte snapshot |
| `03 CONTROL` | ticket `u32`, operation `u8`, record ID `u32`, optional text bytes | snapshot after admission |
| `04 CLOSE` | ticket `u32`, or empty to retire an uncertain open | snapshot; keep polling until LOCKED |

CONTROL operations: NEXT=1 (ID is the previous cursor), ADD=2 (URI up to 1024
bytes), CODE=3 (TOTP), HOTP=4 (advance), DELETE=5, PASSKEY_START=6, PASSKEY_STOP=7,
PREVIOUS=8 (ID is the exclusive upper cursor; zero selects the last OTP entry),
PASSWORD=9 (new password, 8–128 UTF-8 bytes), BACKUP=10 (basename, 1–48 ASCII
letters/digits/`-`/`_`), ERASE=11 (entire vault; explicit client confirmation).
IDs are bounded to 0..96; PASSWORD/BACKUP/ERASE require ID zero. Only ADD,
PASSWORD and BACKUP accept text. Stop USB before vault/account mutations.
Successful ERASE increments the revision and releases the session: completion is
LOCKED with the matching operation/revision and error zero, not its initial
busy acknowledgement. NEXT/PREVIOUS return NOT_FOUND
(`0x105`) at the respective boundary; the client may retry that navigation once
with cursor zero. An empty list is not retried. Record gaps and FIDO records are
skipped. Other requests are not replayed on failure. Existing operation IDs and
the snapshot size are unchanged; older firmware rejects newer operations explicitly.

| Snapshot offset | Format / meaning |
| --- | --- |
| 0–3 | version 1; phase LOCKED=0/OPENING=1/READY=2/CLOSING=3; owner native=0/Companion=1/console=2; last operation |
| 4 | flags: busy=1, passkey=2, USB connected=4, presence=8, reset=16, USB Companion conflict=32, UTC synchronized=64 |
| 5–7 | reserved zero |
| 8,12,16 | ticket `u32`, completion revision `u32`, signed `esp_err_t` |
| 20,24,28 | presence ticket, code seconds remaining, minimum free worker stack bytes (`u32`) |
| 32,36,40,41 | record ID `u32`, period `u32`, type TOTP=0/HOTP=1, digits 6–8 |
| 42,107 | label and issuer, each zero-padded UTF-8 `[65]` |
| 172 | code, zero-padded ASCII `[9]` |
| 181 | relying-party ID, zero-padded UTF-8 `[254]` |
| 435 | reserved zero |

READY alone does not confirm a mutation: wait for busy=false, the matching last
operation and an advanced revision; inspect its error. A lost OPEN reply leaves
uncertain ownership and requires CLOSE, never an automatic second OPEN. CLOSE
waits for pending admission and actual resource release. Disconnect permanently
retires the client session, including after reconnection. Do not render old
account/code/PIN state into a new session.

## Validation and remaining acceptance

The maintenance/terminal extension is covered by the existing registered core,
runtime, UI, console-editor and WebUI runners. Core tests include 57 injected
filesystem failure/process-interruption boundaries, allocation/cancellation,
record-preserving password replacement and encrypted restore. Independent
`python-fido2` verifies real credential signatures and PIN/UV after both password
replacement and restoration. Runtime tests compile the actual console command
and Host Link handler against the production service, checking owner isolation,
no replay and confirmed cleanup. The browser tests cover password/deletion
confirmation, lost replies, cancellation, exact-size download and disconnect;
LVGL renders cover both orientations and three palettes. These are host tests
with explicit filesystem/peripheral fixtures, not measurements on the device.
The extension still needs full firmware compilation and physical UART/USB,
PSRAM/stack and SD interruption validation after deployment. Prior hardware
acceptance below predates this extension.

Registered Host tests: `test_authenticator.py` compiles production OTP/vault/CTAP
with the SDK PSA backend, RFC 4226/6238 vectors, SD failures and independent
`python-fido2` registration/assertion signature verification, resident reopen,
PIN v2, UV, cancellation and failed persistence. Its local WebAuthn RP checks
complete registration/login with the independent `python-fido2` client and
server, packed self-attestation signatures, discoverable credentials, persisted
PIN/counters after restarting the C process, consumed challenges and rejection
of invalid responses. The RP and device adapter communicate over loopback HTTP;
SD and physical presence remain explicit fixtures. `test_authenticator_runtime.py`
exercises the actual worker, CTAPHID and Host Link with explicit RTOS, USB and
storage fixtures. `test_usb_descriptors.py` checks actual TinyUSB descriptor
macros and report queue functions. Registered LVGL tests render the production
screen in both orientations and multiple themes, checking navigation, live codes,
physical confirmation and cleanup. Coverage also includes previous/next cursors,
empty and single-account boundaries, navigation during code refresh, touch,
BACK retirement, USB toggle/deferred Stop and live connection state. Theme fixtures
include configurable selection borders and menus without selection chevrons.
Browser tests exercise real client code with fake transport/DOM, not hardware.
The same registered core runner imports `authenticator_otp_test.py`: 802
URI-to-code cases compare actual production parsing/PSA calculation with Python
Base32/HMAC, including every supported secret length, padding/case, UTF-8 limits,
duplicate parameters, 64-bit counter bounds, TOTP step boundaries and the reported
`FEIJAO` rejection. Invalid parser output is zeroed; a rejected import is also
checked against the real vault for no write and unchanged account enumeration.
Native LVGL and Companion tests cover the invalid-import guidance, no automatic
retry, BACK/Close and retained error after refresh.
These UI changes require a P4 application update; Companion changes are embedded
in the C5 application. No vault format, credentials or counter migration is needed.
The latest UI/selection changes have host validation only, pending full gated
firmware builds and a user-performed flash before physical acceptance.

The OTP import follow-up on 2026-12-20 (local date) used the connected firmware
through UART; its image hash was not captured. SNTP reported synchronized UTC.
A temporary `otpcheck` account with the public RFC test secret imported through
the native keyboard using default SHA1/6-digit/30-second settings. Its displayed
codes matched independent Python HMAC at UTC 2026-12-21 01:00:43 and 01:01:02,
covering adjacent time steps without leaving the screen. Only that temporary
account was removed afterward. This checks the installed import/code behavior;
the new invalid-URI message remains host-tested until built and flashed.
The demo's downloaded calculation code also matched an independent HMAC
reference for 84 valid parameter/time combinations. Browser UI automation was
unavailable, so this is not a claim of entering a code into the live web form.

The core runner also compares the cooperative derivation with the original SDK
PBKDF2 output for short, block-sized and maximum vault passwords, counts every
round/checkpoint and injects cancellation, HMAC failure and truncated output.
It verifies that cancelled create/unlock releases storage without replacing
saved data. Worker fixtures pause initialization at checkpoints while another
thread queries status or requests cancellation/disconnect, expire the controller
lease and reject a late READY publication. They also reject blocking checkpoints
or stack scans inside a critical section. These deterministic fixtures do not
measure physical scheduling latency; the physical results below cover the tested
image and scenarios with the normal watchdog configuration.

### Physical validation 2026-12-20

Highboy V2.03, P4 image ELF SHA-256
`d51c4c53331c4e880e43b97dc47fa5b8400669b6d4c61b8474d8d5582aca6f86`,
tested through the CP2105 UART and native USB on macOS after a user-performed
flash. The boot-reported ELF hash prefix matched the local canonical build.
The five-second watchdog and both watched idle tasks remained enabled.

- Native create completed in 19.09 seconds; single-slot unlock took about
  19 seconds. Reading both saved generations took about 36–37 seconds, including
  with Wi-Fi connected. UART UI/task queries remained responsive; no watchdog
  reset occurred during these operations. BACK cancelled opening, retired the
  worker and allowed reopening with the existing vault intact.
- A synthetic HOTP account matched an independent Python HMAC reference, then
  survived a requested software reboot and produced the next persisted counter.
  The synthetic account was deleted afterward; the encrypted vault was retained.
- Connecting with the existing saved Wi-Fi credential allowed SNTP synchronization
  through C5. A synthetic TOTP account matched independent Python HMAC results in
  consecutive 30-second periods while the same native screen stayed open, then
  was deleted. The configured South America / America/Sao_Paulo display zone was
  preserved; no manual clock value was substituted for NTP. A later reboot and
  Wi-Fi reconnect also synchronized automatically without selecting Synchronize
  now. Final state: Wi-Fi connected, clock synchronized, vault locked, USB
  authenticator stopped and all synthetic OTP/FIDO accounts and the test PIN
  removed.
- Real USB `CAFE:4006` GetInfo, PIN protocol v2 setup, resident registration,
  allow-list login and discoverable login passed using `python-fido2` against
  the physical firmware. An independent local RP verified packed attestation,
  assertions, challenges, UP/UV and increasing counters. The user approved each
  request with the physical button. This was not a browser/OS credential dialog
  or a named public service.
- After a controlled reboot, the temporary FIDO PIN still authenticated and
  credential management reported the one saved resident credential. A physically
  approved CTAP reset cleared that test credential and PIN; GetInfo confirmed
  the PIN was unset. The vault password and encrypted vault were retained.
- The authenticator's measured minimum free stack after the FIDO paths was
  11836 bytes of its 16384-byte allocation; LVGL reported 9852 bytes free and the
  system monitor 2136 bytes after the network/TOTP round. Closing retired the
  authenticator worker and its bulk allocations. The shared TinyUSB task remains
  installed after first use, so post-USB internal heap is not expected to equal
  the pre-install baseline.

A second USB activation on this image returned to Locked before enumeration.
The new driver regression reproduces the stale TinyUSB mounted flag across soft
disconnect: the subsequent bus reset was interpreted as loss of the new session.
The correction drains old callbacks and requires a fresh SET_CONFIGURATION mount
generation. Descriptor/queue tests with ASan/UBSan, real power callbacks and the
canonical P4 compiler syntax check pass; the old predicate fails that regression.
This later correction is **not** in the image tested above and still requires a
new build/flash and repeated physical start/stop acceptance. The locked screen's
generic vault-open error does not distinguish this USB-session failure.

### Browser emulation without the Highboy

The same registered Host runner can additionally open a local relying-party
page in a real Chromium browser:

```sh
python3 tools/highboy/tests/test_authenticator.py \
  --browser "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" \
  --artifacts /tmp/highboy-webauthn-evidence
```

Use the project's prepared test Python environment (see
[host test setup](../highboy/README.md#host-regression-tests)). The explicit
browser mode also requires Node and the selected Chromium executable; a missing
dependency or failed browser scenario fails the command. The normal registered
runner always executes the HTTP/RP scenarios without requiring Chromium. It
does not silently substitute another authenticator when a browser is requested.

The page drives registration, allow-list and username-free login, a complete C
process restart followed by login, and replay rejection. A JSON result and PNG
capture record the browser execution. A temporary browser profile, synthetic
account/PIN and temporary encrypted vault are discarded after the test. The
server accepts only its loopback Host/Origin and per-run request token, bounds
requests and consumes each pending RP challenge once.

An explicit test adapter invokes `python-fido2`'s WebAuthn client against the
production C CTAP implementation; the independent RP verifies the results.
This is **not** native `navigator.credentials`/OS USB integration and does not
use Chrome's virtual authenticator in place of Highboy code. It validates the
software authentication flow, not USB enumeration, hardware timing or a named
public service's acceptance policy. See the
[python-fido2 client/server documentation](https://developers.yubico.com/python-fido2/)
and [Chrome virtual authenticator documentation](https://developer.chrome.com/docs/devtools/webauthn)
for that distinction.

Remaining acceptance includes the corrected USB warm reentry, native browser/OS
credential dialogs and named services, other host systems, SD removal/power loss,
additional runtime/latency stress and the updated paired firmware build/size.
No separate desktop/mobile client is identified for this scope. There is no
certification result.
