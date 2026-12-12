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

# LoRa command reference (host link)

Byte-level contract for the two **P4-native LoRa categories**, handled on the P4
and never relayed to the C5. Read [`app-guide.md`](./app-guide.md) first.
Little-endian; responses are `[status u8][data...]`.

- **LoRa radio config** - `category = 0x0D` (`SPI_CAT_LORACFG`): read/write the
  stored SX1262 radio parameters (`g_config_lora`), applied live when a MeshCore
  session is running.
- **LoRa broadcast chat** - `category = 0x0E` (`SPI_CAT_LORACHAT`): join the
  MeshCore group, send text, and receive messages as `STREAM` frames.

---

## 1. Radio config (`category = 0x0D`)

| op | name | request | response |
|----|------|---------|----------|
| `0x10` | `LORACFG_GET` | none | `[freq u32][sf u8][bw u32][tx_power i8][sync_word u8][enabled u8]` (12 B) |
| `0x11` | `LORACFG_SET` | `[freq u32][sf u8][bw u32][tx_power i8][enabled u8]` (11 B) | none |

`freq` in Hz, `sf` spreading factor (7-12), `bw` bandwidth in Hz, `tx_power` in
dBm (signed), `sync_word` the network sync byte (returned by `GET`, not set by
`SET`). `SET` persists to the LoRa config and, if a MeshCore session is active,
retunes the radio live (coding rate 4/5).

---

## 2. Broadcast chat (`category = 0x0E`)

| op | name | request | response |
|----|------|---------|----------|
| `0x10` | `LORACHAT_START` | optional node `name` (<= 23 bytes) | `[local_node_id u32]` (`BUSY` if a session is already up) |
| `0x11` | `LORACHAT_STOP` | none | none |
| `0x12` | `LORACHAT_SEND` | UTF-8 `text` (1..159 bytes; queue acceptance) | none |

`0x60` (`LORACHAT_RX`) is the op tag on pushed `STREAM` frames, not a command.

`LORACHAT_START` brings up a MeshCore session, sets the node name (if given), and
starts a poll task that pushes received messages. `local_node_id` is the low 4
bytes of the node's public key. `STOP` requests relay and radio teardown for the session owned by Companion.
It never adopts or stops an independently started native session. Poll `STATUS`
until ownership clears before starting another protocol.

### RX stream (`STREAM` cat `0x0E` op `0x60`)

```
[type u8][sender_id u32][rssi i16][snr i8][name_len u8][name][text]
```

`type` is `0` (message). `sender_id` is a hash of the sender name; `rssi`/`snr`
are the sender's last-known values from the node list (`0` for an unknown sender
- MeshCore group text carries no per-sender identity). `name` is `name_len`
bytes; the rest of the frame is the message `text` (no length prefix).

---

Source of truth: `spi_protocol.h`, P4 `Service/host_link/host_link_lora.c`
(driving `lora_session` + `meshcore`).

## Browser mesh extensions

`0x0E/0x13` joins with `[protocol u8][optional name]` (1 Meshtastic, 2 MeshCore).
The name applies to MeshCore; Meshtastic retains its native identity. Legacy
`START` remains MeshCore. Names are at most 23 UTF-8 bytes and text is 1–159 bytes;
embedded NUL and oversized requests are rejected, never silently truncated.

`0x0E/0x14` lists nodes from `[offset u16]`: response `[total u16][count u8]`,
then up to 16 records `[index u16][name_len u8][identity_len u8][flags u8]`
`[rssi i16][snr_centidB i16][seen_age_seconds u32][name][identity]`.
Flag 1 means RF metadata exists; flag 2 means age is known. Identities are the
native 4-byte Meshtastic ID or 32-byte MeshCore public key. Saved contacts without
RF evidence are not presented as recently received nodes.

`0x0E/0x15` reports `[protocol u8][owned u8][receiving u8][queued u16]`
`[processing u8][completed u32][last_error u32]`. Completion counts backend
submissions, not acknowledgments from peers. `0x16` accepts direct messages as
`[identity_len u8][identity][text]`; `0x17` queues a node advertisement. Both
require the active Companion-owned radio session.

The browser direct-message composer shows the protocol and full recipient identity,
uses a live UTF-8 byte count (1–159 bytes, no embedded NUL), and preserves the draft
on an unconfirmed response. It submits once per successful composer session and
never retries automatically. Close remains available during a pending request and disables further input
while that request drains before releasing browser navigation. Disconnect follows
the same drain rule. Closing cannot recall a queued radio message; a confirmed
submission remains reported as queued even when Close was requested first. This is a direct-message interface, not a claim that every contact
has a verified encryption key.

`0x0E/0x20` reads stored peer-key metadata from `[identity_len u8][identity]`.
It requires the current Companion-owned mesh and returns `[has_key u8][key 32B]`.
Unknown-key Meshtastic contacts return a zero key with `has_key=0`; unknown contacts
and database failures return errors, not an invented no-key status. The lookup
uses copied native database snapshots. The composer reads this before enabling
submission and offers Read key to retry failures. Public-key presence is not
independent identity verification or a guarantee of encryption at transmission
time. Native Secure DM conversation/history parity still requires review.

`0x0D/0x20` reads the canonical MeshCore saved radio preferences and `0x21`
saves them: `[frequency u32][bandwidth u32][sf u8][cr u8][power i8]` (11 bytes).
These use the same validated NVS preferences as the native MeshCore settings;
they apply at the next session start. Save failures propagate to the browser.
The old generic config operations remain available for existing clients, but
are not used by the new browser MeshCore settings form.

## Meshtastic region, preset and role preferences

`0x0D/0x22` reads one native catalog from `[kind u8]` (0 region, 1 preset, 2 device role).
The response is `[kind u8][selected_id u8][count u8]`, followed by contiguous
`[id u8][name_length u8][name UTF-8 bytes]` records. Names are 1–32 bytes;
insufficient output space fails instead of returning a partial catalog.
`0x0D/0x23` saves `[kind u8][id u8]` using the native checked preference API.
A successful response means the NVS write and commit completed. These operations
require a running, Companion-owned Meshtastic session, matching the native
configuration workflow and ensuring its NVS namespace is already initialized.
They never initialize/erase NVS merely to inspect settings.

The browser reads all three catalogs before enabling their save controls. Each field
is saved separately, reports errors on the panel and is reloaded after success.
The controls are disabled when status reports the owned Meshtastic session has
ended; a new session must reload its preferences before editing.
Region/preset changes apply at the next session start, without retuning the active
mesh. Device role is read live by the stack and also selects the native default
rebroadcast policy. Both NVS writes/commits must succeed before reporting success;
they are not atomic. On failure the browser warns that the pair may be partially
saved, and the user can reread/retry. Retrying a role also resets its policy to that
role's default, matching the native role control.
Catalog entries reflect firmware capabilities; a region choice is not a guarantee
that every frequency is supported by the installed RF hardware. Position and
telemetry controls remain pending.

`test_meshtastic_catalog.py` checks the production adapter's output bounds,
selected IDs, ownership and failed saves with ASan/UBSan. Browser tests cover
malformed catalogs, disabling all writes after a partial reload failure, and
revoking edit controls after stop or switching protocols.
Actual RF configuration changes remain untested on hardware.

## Meshtastic channels

`0x0D/0x24` reads a single slot using `[index u8]` (0–7). The response is
`[index u8][used u8][role u8][hash u8][id u32 LE][name_length u8][name bytes]`.
Names occupy 0–31 bytes; role is disabled/primary/secondary (0/1/2). The PSK is
never serialized. Each slot is a synchronized snapshot; the eight-slot page is
not an atomic snapshot across independent reads.

`0x0D/0x25` accepts `[index u8][action u8][optional name bytes]`. Action 0 disables
and requires exactly two bytes. Action 1 renames/creates and requires 1–31 UTF-8
bytes without embedded NUL. Renaming an active slot preserves its current key,
role and ID inside the serialized service update. An unused/disabled slot receives
a random 16-byte key and becomes secondary, matching the native channel screen.
Peers need the matching key to communicate; creation alone does not provision peers.

Both operations require the authenticated Companion-owned Meshtastic session.
Save success means the candidate table was persisted and published. A conflicting
writer returns BUSY; failed persistence leaves the active table unchanged. The
browser shows per-slot Create/Rename and confirmed Disable actions, reloads only
a complete eight-slot read, and exposes errors without a false success notice.
The native screen calls the same rename service. These operations do not mutate MeshCore.

MeshCore uses separate `0x0D/0x26` GET and `0x0D/0x27` SET commands with the same
bounded layouts and actions. Its GET reserves role and ID as zero; the browser
shows Enabled/Disabled and hash instead of Meshtastic role/ID. These commands
require an authenticated Companion-owned MeshCore session and never initialize
another stack implicitly. Rename preserves the existing 16-byte secret; an unused
slot gets a random secret. Secrets are never serialized. Disable clears the slot.
The same checked persistence, BUSY and snapshot semantics apply; the WebUI has a
separate MeshCore channel panel and revokes controls after leaving that session.

`test_meshtastic_channel_wire.py` checks production payload bounds, owner gates,
error propagation and PSK exclusion. Browser fixtures exercise the actual page
loader/actions, failed saves and navigation while reading. These are host checks;
physical mesh interoperability and rendered layout validation remain pending.

## On-device MQTT screen

The on-device MQTT settings screen reports the network transport as unavailable.
Editing a broker or pressing Connect does not establish a connection or display
a successful connection notification. The P4 MQTT client has no active C5 IP
transport; the publish implementation is not a working mesh MQTT bridge. Receive
subscription, transport integration and end-to-end validation remain pending.


### Queued chat submission

`CHAT_SEND` now shares the native mesh text queue: the message must contain
1..159 bytes, and success confirms only that a copied message was accepted into
the four-entry queue. An inactive session, full queue, busy lock or invalid text
returns the existing error status. Submission is asynchronous; native backend
failure is logged and is not a delivery confirmation. Other chat/configuration
commands retain their existing contract. See the
[LoRa queue semantics](../LoRa/README.md#queued-mesh-text-submission-abi-114).

## Radio telemetry

`0x0E/0x18` accepts no payload and returns ten bytes:
`[version=1 u8][flags u8][RSSI i16 LE][received u16 LE][CRC errors u16 LE][header errors u16 LE]`.
Flags are running=1, RSSI valid=2, counters valid=4. Reads touch the radio only
while Companion owns an active mesh session. Each driver read can fail independently;
missing fields are unavailable, not zero measurements. These are sequential reads,
not an atomic radio snapshot. Counters are native 16-bit values and can wrap.

The WebUI Radio telemetry card reads on explicit refresh, never starts a radio,
and discards late results after navigation. Errors remain visible in the card;
previous measurements are cleared before each request. Production encoder host
checks and browser parser tests cover bounds, ownership and partial failures;
physical RF measurements and rendered acceptance remain pending.

## Meshtastic fixed position

`0x0D/0x28` GET accepts no payload; `0x0D/0x29` SET accepts and returns
`[enabled u8][latitude_e7 i32 LE][longitude_e7 i32 LE][altitude_m i32 LE]` (13 bytes).
GET returns the same layout. Both require the Companion-owned Meshtastic session.
Latitude is bounded to ±90°, longitude to ±180°. Altitude uses signed integer meters.
SET disabled removes the fixed position; coordinates are ignored in that case.

The browser requires an owned Meshtastic session and an initial successful read before editing, shows coordinates
in degrees and altitude in meters, and clears edit access on save/read failure or
loss of the Meshtastic session. Requests never start a mesh implicitly. Persistence
errors are exposed instead of reporting success. No automatic save retry is made.
Late replies are discarded after navigation or a session change, including a stop
followed by rejoin. Disconnect revokes editing, and rejoin requires a fresh read.
Lifecycle tests exercise these races and a failed reload; empty coordinate fields
are rejected before sending.
The native service serializes writers and publishes a coherent snapshot only after
NVS persistence succeeds. Removal checks erase and commit (including already-absent
keys); failed commits do not change the runtime snapshot. NVS failures are not a
promise of atomic rollback of pending storage writes. Periodic transmissions use
one coordinate snapshot and the native device-role interval.

The native position screen reads this same snapshot on entry and reports failed
saves. Host service tests exercise coordinate bounds, failed writes/erase/commit,
reinitialization without stale state, writer exclusion and broadcast timing.
Browser parser tests cover signed coordinates and malformed payloads. Rendered
editor, physical persistence and on-air behavior still need device acceptance.

### MeshCore advertisement coordinates

`0x0D/0x2A` GET and `0x0D/0x2B` SET use the same 13-byte position layout but
require the Companion-owned MeshCore session. MeshCore has no altitude: enabled
SET requires altitude zero. Degrees are carried as e7 and converted toward zero
to the native e6 precision; the response contains the actual stored coordinates.
The separate MeshCore editor shows only latitude/longitude and shares the tested
session/late-response handling with the Meshtastic editor.

Position saves now use one `adv_position` NVS blob containing enabled/latitude_e6/
longitude_e6. Legacy `has_latlon`, `adv_lat` and `adv_lon` keys are read only when
the new blob is absent; an unreadable or invalid new blob never falls back to an
older position. The first successful save writes the new format. Downgrading to
older firmware does not read this new key and may use its older legacy position.
The runtime snapshot and advertisement request change only after successful
persistence. Native position UI and MeshCore PhoneAPI propagate the checked result.
An advertisement request is not a peer-delivery acknowledgment. Migration/failure
fixtures and browser command/lifecycle tests pass; physical RF validation is pending.

## Shared message alerts

Authenticated `0x0D/0x2C` GET accepts no payload; `0x0D/0x2D` SET accepts one
boolean byte. Both return the persisted enabled flag as one boolean byte. They
use the native `lora_notify_ui` preference shared by Meshtastic and MeshCore,
under the UI lock. SET reports success only after the native checked NVS commit;
no radio session is started by either command. Companion input locking continues
to suppress native banners until the physical screen becomes available.

The browser requires a successful read before enabling changes. Disconnect,
reconnect and navigation invalidate that read and discard late replies. Browser
fixtures cover those races and malformed replies. The production adapter fixture
passes with ASan/UBSan, covering UI-lock denial, failed persistence, boolean
validation and success feedback only after checked persistence. Hardware validation
is pending.

## Receive-only Radio Lab

Authenticated LoRa-chat commands `0x0E/0x19` START (`frequency_hz u32 LE`),
`0x1A` STOP (empty, returns pending u8), `0x1B` STATUS (empty), and `0x1C` RESET
(empty) use the native receive-only SF7/BW125/CR4/5 private-sync diagnostic.
The browser offers the same 433.920, 868.100, 906.875 and 915.000 MHz presets.
START acknowledges worker creation, not successful radio initialization; STATUS
reports the resulting state/error. It never transmits or provides a KISS endpoint.

STATUS is 53 bytes, little-endian:

| Offset | Field |
| --- | --- |
| 0–3 | version=1, state (idle/starting/RX/failed), owned, stopping (u8 each) |
| 4, 8 | error i32, frequency u32 |
| 12, 16 | RSSI samples u32, received packets u32 |
| 20, 22, 24, 26 | RSSI now/min/max/average i16 |
| 28, 30 | CRC/header errors u16 |
| 32–35 | chip status, BUSY level, DIO1 level, packet length (u8 each) |
| 36, 38 | last-packet RSSI i16, SNR i8 |
| 39–50 | first twelve bytes of the last packet (use min(length,12)) |
| 51 | device errors u16 |

RSSI values are unavailable until sample count is nonzero. The WebUI polls serially
every 500 ms after the preceding reply, retains at most 60 plotted samples, and
keeps Stop/Close available on failure. Reset invalidates any in-flight snapshot
and retains exactly one polling loop; stale readings cannot refill the cleared
history. Close drains pending commands, requests
owned cleanup and waits for acknowledgment; failed cleanup can be retried.
The dialog holds the browser shared action gate until Close/disconnect cleanup,
so dashboard health polls cannot compete with its queued status/reset/stop commands.
A pending dashboard refresh must finish before the dialog opens. Host scheduling
tests verify refresh resumes after close and retired dialogs release the gate.
Disconnect invokes the firmware retirement hook. A session never adopts or stops
a native Radio Lab session. Ownership remains reserved until cleanup is acknowledged,
including worker creation/release failures. Counter reset is restricted to the owner.

Host tests cover service/adapter ownership, failed startup and cleanup, wire bounds,
parser metadata and dialog close races. Native Radio Lab lifecycle/layout fixtures
pass in both orientations/themes. These mocked checks do not establish RF operation
or actual browser rendering; device/visual acceptance remains pending.

## Meshtastic traceroute

Authenticated `0x0E/0x1D` START takes a destination node u32 LE; `0x1E` STATUS
and `0x1F` CANCEL take no payload. Start/status require the Companion-owned
Meshtastic session. Cancel only releases its traceroute wait, not the mesh radio
or a physical-screen request. Disconnect/mesh stop also cancels that wait.
Cancellation does not recall an RF packet already queued.

Start/status return 40 bytes: version u8 (1), pending u8, ready u8, hop count u8,
target u32 LE, then eight hop u32 LE slots (unused slots zero). Cancel has no
response payload. Source node identities in the node catalog are big endian;
the browser converts them when constructing this command.

The node list offers Trace route for Meshtastic identities. Its dialog starts
only on explicit action, polls serially, displays reported hops, and cancels its
wait after 15 seconds or Close. Lost start acknowledgment still requires a cancel;
failed cleanup leaves Close available for retry. Host sanitized fixtures cover
ownership, queue failures, parsing and encoding; browser fixtures cover parsing,
serialized cleanup and route rendering. RF and visual acceptance remain pending.
Responses require the source/destination and request ID of the active request.
The service registers the actual packet ID before enqueueing; replies with a
missing or earlier request ID are ignored, including repeated queries to the
same node. Canceling before ID registration rejects queue admission.
