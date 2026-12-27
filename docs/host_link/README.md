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

# Host Link - unified overview

Quartermaster control/status operations `0x8B`/`0x8C` are documented in
[quartermaster-commands.md](quartermaster-commands.md).

End-to-end companion-app link, spanning **both firmwares**. This document is the
single cross-firmware view: how the pieces fit, who owns what, and where to look.
It deliberately does **not** repeat the per-file reference tables - those live in
the component READMEs, and the byte-level wire format lives in the protocol spec.

- Companion app implementation guide: [`app-guide.md`](./app-guide.md)
- Authentication / vault contract (`0x16`): [authenticator](../authenticator/README.md#companion-wire-contract-category-0x16)
- Regional clock / NTP contract (`0x17`): [system time](../sys_time/README.md#shared-time-protocol-0x17)
- Wire spec: [`protocol.md`](./protocol.md)
- Embedded WebUI acceptance matrix and physical-test gaps: [`webui-acceptance.md`](./webui-acceptance.md)
- PSK authentication and ephemeral keys: [`pairing.md`](./pairing.md)
- WiFi command reference (per-command payloads): [`wifi-commands.md`](./wifi-commands.md)
- Bluetooth command reference (per-command payloads): [`bluetooth-commands.md`](./bluetooth-commands.md)
- System command reference (housekeeping, data pipe, OTA): [`system-commands.md`](./system-commands.md)
- Diagnostics / boot map / crash reference: [`diagnostics-commands.md`](./diagnostics-commands.md)
- IR command reference (transmit/capture/torch): [`ir-commands.md`](./ir-commands.md)
- Sub-GHz command reference (CC1101 rx/tx/spectrum): [`subghz-commands.md`](./subghz-commands.md)
- Audio command reference (speaker/tone/chime): [`audio-commands.md`](./audio-commands.md)
- LED command reference (RGB status LED): [`led-commands.md`](./led-commands.md)
- BadUSB command reference (Ducky script run/abort/status): [`badusb-commands.md`](./badusb-commands.md)
- LoRa command reference (radio config + broadcast chat): [`lora-commands.md`](./lora-commands.md)
- App manager command reference (install/list/start/stop/remove/grant): [`app-commands.md`](./app-commands.md)
- NFC/RFID capture reference (native P4 antenna ownership): [`rf-commands.md`](./rf-commands.md)
- [Host tester](../../tools/host_link/cli.py) for USB CDC, with
  [RFID library maintenance](./rf-commands.md#rfid-maintenance-client) on USB and BLE
- SPI bridge (P4↔C5 transport this rides on): [`../spi_bridge/README.md`](../spi_bridge/README.md)
- P4 component reference: the [`# P4`](#p4) section below.
- C5 component reference: the [`# C5`](#c5) section below.

## P4 queue memory

The log relay queue (24 entries) and incoming command queue (64 entries) allocate
payload storage explicitly in PSRAM, with no internal-memory fallback. Their
`StaticQueue_t` controls and task stacks remain internal. Both queues are used
only from task context with the cache enabled. The command worker can access
flash, so its stack must remain internal.

The P4 log worker and its PSRAM queue are created only when the command worker
or native MSC diagnostics are requested, not during a normal UART-mode boot.
This avoids its 6 KiB internal stack before first use. Initialization is guarded
against concurrent transport startup; failures unwind the queue and permit retry.
No task/queue allocation occurs inside the logging hook. Once started, relay
workers remain resident; this change defers startup rather than forcibly deleting
a worker that may still own a transport operation. UART logs remain active
before and after relay initialization. Relay storage is retained with the workers; BACK in the exclusive Companion screen closes authentication and waits for transport and peripheral cleanup before returning local control.
Initialization failures release queue storage before a retry where no worker
owns it. This moves approximately 10.6 KiB of payload storage out of internal
RAM without reducing queue depths. Build verification does not establish runtime
heap headroom; measure with USB Ethernet and the authenticated BLE relay active.
`python3 tools/host_link/test_queue_memory.py` exercises PSRAM allocation failure,
queue/task creation failure, cleanup, retries and idempotent initialization.

File response staging, captured console text, Sub-GHz file lists and the IR RAW
copy are CPU-only external BSS. Internal locks, task stacks and SPI DMA storage
are unchanged. These buffers remain bounded and preserve their existing ownership.

## Browser Companion

The file browser keeps downloads available for binary captures, applications,
assets and archives, but does not offer text editing/preview for their recognized
extensions or AppleDouble metadata. Text formats (including `.sub`, `.ir`,
`.nfc`, Lua and JavaScript) retain their text actions. Unknown extensions still
require valid UTF-8 without NUL bytes before opening the editor; the existing
64 KiB edit limit and bounded preview remain in force. This is browser action
selection; shared FILE operations and native/BLE/USB contracts are unchanged.

Configuration action buttons use the shared interactive admission gate. A click
while another request or owned dialog is active explains that the device is busy;
it does not queue a second action or silently discard the click. Background
refresh contention remains silent. This changes browser feedback only, not the
shared native/BLE/USB service ownership or command contract. The settings action
fixtures in `companion_web/tests/action_lifecycle.test.mjs` exercise contention
and recorder admission after the previous operation drains.

Wallpaper preferences and validation belong to one browser connection. A
transport disconnect permanently retires that controller, rejects queued work
and ignores late responses even if the link reconnects. Reopen the wallpaper
editor to use a new session. Closing a connected editor still drains validation
and waits for checked cleanup; firmware session teardown owns cleanup after
transport loss. Dialog disposal removes its connection listener.

The browser display settings offer the native brightness levels (20, 40, 60,
80 and 100 percent). Any other saved brightness is shown as a separate saved
value rather than rounded or overwritten when opening settings. Only a user
change queues a persistent settings update.


HTTP startup failures retain queues and the AP lease if stopping the server fails.
A new start first completes the previous teardown; resources are freed only after
`httpd_stop` succeeds. `python3 tools/host_link/test_web_lifecycle.py` exercises
allocation/start/route-registration failures, failed teardown and retry with
ASan/UBSan and explicit HTTP/network fakes.

The browser protocol client lives under
`firmware_c5/components/Applications/companion_web/src/protocol.mjs`. It uses the
existing Host Link v2 pairing handshake and frame envelope, including MAC coverage
starting at the VER byte (the two magic bytes are excluded). Keys exist only in
memory; session closure clears the client's owned byte buffers. Browser-managed
copies cannot be guaranteed to be erased. Pairing does not encrypt application
payloads; it provides authentication and integrity, as on the existing transports.

WebUI uses a separate username/password account: initial credentials are
`octobit` / `octobit`. The login dialog opens on page load. Configuration →
WebUI account changes both fields; usernames contain 1–32 ASCII letters, digits,
`_`, `-` or `.`, passwords contain 1–128 UTF-8 bytes (spaces are significant).
The P4 stores one atomic NVS blob (`hostlink/web_account`), containing the username
and a password-derived credential, never the plaintext password and never an SD
file. Only a missing record initializes defaults; malformed records or NVS errors
fail closed. App-only updates and SD replacement do not reset the account.

The browser derives 32 bytes using PBKDF2-HMAC-SHA256, 100000 iterations, salt
`highboy-web-login-v1:` followed by the case-sensitive username. That credential
replaces the PSK only for the Web transport's existing X25519 handshake. The
transport identity is selected by the P4's reserved writer, not a client flag.
BLE/USB continue to require their original random PSK. Web HELLO attempts have a
one-second retry floor. The Web client waits until at least one second after its
previous session closes before opening another session. Cancellation aborts this
wait without transmitting a late HELLO. This is client pacing, not a relaxation
of the P4 authentication limit; a different client can still encounter that
shared limit. The address QR contains only the URL, with no credential.
Account changes are available over the shared authenticated protocol, including
BLE/USB for recovery; see [pairing](pairing.md). Save succeeds only after NVS commit;
the current connection remains valid and subsequent logins require the new account.

The browser cryptography exception uses pinned npm dependencies rather than the
IDF Component Manager because these modules execute in the browser, not on either
MCU. `@noble/curves` 1.9.7 and `@noble/hashes` 1.8.0 (MIT) supply X25519, SHA-256,
HMAC, PBKDF2 and HKDF; esbuild 0.25.12 (MIT) is the build-time bundler. Their exact npm
integrity values are retained in `package-lock.json`. No CDN or runtime module
fetch is intended. Keep upstream license notices in the resulting bundle and
redistribute the dependency notices alongside it. Updates must change the pinned
versions and lockfile together and rerun the independent crypto interoperability
tests before rebuilding the firmware asset. The JS implementation permits local
HTTP operation without relying on secure-context-only WebCrypto APIs; randomness
still comes from `crypto.getRandomValues()`.

Run `npm ci --ignore-scripts` and `npm test` in that directory. Tests compare
pairing and directional frame MACs against Node/OpenSSL, and cover fragmentation,
replay, corruption and oversized messages. These are host tests, not a claim of
hardware validation. The Companion screen offers Bluetooth and WebUI transports
using the shared action-list rows, with Bluetooth/Wi-Fi symbols and an open
indicator rather than file-browser folder icons. This selection is local to
the device; it does not change transport commands or session ownership. Both reserve the
controller session before accepting connections and keep local navigation locked
until BACK has completed cleanup. Other transports cannot take over that reservation. Teardown also retains it
while the power-manager wake lease fails to release: the supervisor retries in
STOPPING and unlocks local controls only after transport and power cleanup both
finish. A temporary cleanup failure does not overwrite the original startup
error. `tools/host_link/test_companion_session.py` runs the real supervisor with
ASan/UBSan and injected BLE, Web and wake-lease failures, including reentry and
partial startup. It also delays BLE reservation release across three supervisor
polls and checks the wake lease and exclusivity on every attempt. If the physical pairing view cannot allocate its LVGL objects,
the Companion screen requests shutdown and waits for exclusive ownership to be
released before returning to the menu. PC Monitor does not start its BLE worker
when that shared view cannot be created. The real-LVGL host test
`tools/highboy/tests/test_psk_qr_ui.py` injects each of the five pairing-view object
failures and checks cleanup and navigation; it does not simulate device-wide
heap exhaustion.

The C5 `host_web` service starts a dedicated port-80 listener only on request.
It starts or leases the configured Highboy AP and reports its local IPv4 address;
users join that hotspot to access the embedded interface. Existing station
connectivity is preserved through APSTA mode. No desktop server is needed.
The dashboard invalidates cached device/radio indicators when a current status
query fails or returns malformed data. Radios then show Unavailable rather than
retaining a previous On/Off indication. A delayed failure from a retired session
cannot overwrite the newly connected device's state.
It rejects Host/Origin mismatches and does not enable CORS. `/`, `/app.js` and
`/app.css` serve immutable gzip assets directly from the firmware image; no
runtime decompression buffer is required. The source and compressed-asset SHA-256
manifest is checked at CMake configuration. `node build.mjs` regenerates the
bundle and license notices with the pinned tools; firmware CI verifies the
result without needing Node. These public page assets contain no device PSK.

The WebUI test suite also runs that same verifier against the checked-in assets.
Changes to browser sources, package metadata or the generator require regenerating
and committing `bundle/` with them. Unit tests rebuild some JavaScript in memory;
that alone does not refresh the compressed files embedded by C5. The registered
`tests/bundle.test.mjs` catches stale sources, inventory changes, damaged assets
and missing outputs before the firmware configuration step. Regenerate with
`node build.mjs` from `companion_web`, then rerun the WebUI tests; do not bypass
the CMake verifier or automatically bless stale artifacts from a test.

After building C5, verify that its application actually contains the current
bundle with:

```sh
python3 firmware_c5/components/Applications/companion_web/verify_bundle.py --image firmware_c5/build/TentacleOS_C5.bin
```

This also verifies the source manifest, requires each complete compressed asset
exactly once in the image and prints the image SHA-256. It does not establish
installation, HTTP routing or device acceptance. The optional image check is
not used during CMake configuration, when the new image may not exist yet.
`python3 tools/host_link/test_web_image.py` checks intact synthetic images and
missing, duplicated or corrupted HTML, CSS and JavaScript assets.

The December 10 static audit of C5 build `0x23dac0` found each generated gzip
asset exactly once in the application binary and in `.rodata.embedded` in its
linker map: HTML 627 bytes, CSS 7,450 bytes and JavaScript 149,121 bytes
(157,198 bytes total). Their decoded sizes are 990, 32,947 and 521,756 bytes;
decoding occurs in the browser. The pinned IDF `httpd_resp_send()` sends the
provided body through the socket callback without allocating a body-sized copy;
it does allocate a small temporary response-header buffer. Network/TCP buffers
still have their own costs. ELF debug-type inspection reports 45,108 bytes for
`host_web_buffers_t`, allocated explicitly in PSRAM while the server is running.
The configured HTTP task stack is 6,144 bytes. These are static placement/budget
observations, not a measured runtime heap peak or throughput guarantee.

The HTTP lifecycle fixture now imports the production queue types, frame limit
and WEB constants instead of allocating a one-byte stand-in and supplying stale
stack/timeout constants. It checks the exact 45,108-byte SPIRAM-only allocation,
6,144-byte server stack, two-second socket timeouts, core/priority and three-socket
limit. Allocation/start/route-registration/stop failures and retained cleanup pass
with ASan/UBSan. Companion AP restoration, transport bounds/origin/expiry and P4
relay credit/stale-session fixtures also pass. These are host doubles, not runtime
heap measurements or a physical AP/SPI acceptance test.

`POST /api/companion/open` reserves one browser transport and returns a random
128-bit bearer token. `/tx`, `/rx` and `/close` require that token, and application
commands still require the independent P4 Host Link handshake/MAC. The transport
token is not command authorization. Input POSTs are at most 512 bytes; each RX
response carries at most one 4096-byte Host Link frame. Both queues have eight
slots in explicit C5 PSRAM. SPI ingress fragments reserve the response status byte:
246 data bytes plus the eight-byte chunk header and one-byte status fit the
255-byte response payload. P4-to-C5 request fragments can carry 247 data bytes.
Queue overflow invalidates the session rather than
dropping bytes into another frame. HTTP inactivity expires after 10 seconds,
missing P4 polls after 5 seconds, and incomplete authentication after 30 seconds.
P4 authentication status is applied only to the matching HTTP session number.
A C5 status mutex timeout returns `SPI_STATUS_BUSY` with no payload, rather
than a successful all-zero snapshot that falsely reports the server stopped.
The P4 polling worker applies its existing bounded failure policy; the frame
writer retries only a validated peer BUSY status query within its existing
three-second credit deadline. Local bridge errors are not treated as BUSY, and
A BUSY status does not reissue a Web TX/RX application command. The SPI transport can retransmit a lost Web TX/RX REQUEST only with identical bytes, peer/session and sequence; C5 duplicate admission returns the cached response without enqueueing or consuming twice. `tools/host_link/test_web_replay.py` combines the production C5 request classifier and Web queues to verify duplicate TX/RX admission, missing cache, transport recovery and browser cancellation. The transport test also covers lost requests, delayed responses and peer recovery for these operations. Host fault-injection tests
verify preserved session/authentication state, recovery after contention and
bounded failure if the peer remains busy; hardware contention is not proven. The P4 records the first relay I/O failure with its stage (input, output status/credits or output chunk) and original error before cleanup; repeated failures in the same pending interval are deduplicated.
HTTP send buffers are freed only after `httpd_stop()` joins the server task. BLE scanning while this AP lease is held uses the bounded airtime policy documented in `docs/bluetooth/README.md`, instead of continuous default scanning.

The browser rejects oversized replies, uses bounded per-request timeouts, and
allows only one outstanding command because the existing command envelope has
no request ID. Reconnect invalidates pending requests and old callbacks. Tests
cover failed opens, bounded input, failed first writes and idempotent close.
The HTTP connection fixture also performs the production browser handshake
against independent Node/OpenSSL X25519/HKDF/HMAC calculations, reassembles a
1100-byte command from at-most-512-byte POSTs, checks its signature/counter,
and returns a signed response. Closing during an unanswered command rejects
the promise and retires the HTTP session once. This is a mocked HTTP peer, not
an ESP-IDF server or physical P4/C5 test.
Browser connection completion also rechecks the transport generation and
current authenticated state after READY resolves. A READY followed by a replayed
frame in the same HTTP response previously retired the session but still resolved
open successfully and emitted connected. The regression first reproduced that
failure, then passed with the completion guard. The OpenSSL-backed HTTP fixture
checks one disconnect, no connected event and rejected open. This changes browser
lifecycle only, not the shared wire protocol or native BLE/USB authentication.
`python3 tools/host_link/test_web_transport.py` compiles the production C5 queue,
origin, token and expiry functions with ASan/UBSan. It checks contiguous full-size
frames, stale session rejection, input chunking, overflow invalidation and expiry.
It also executes the production asset handler for the HTML, JavaScript and CSS
routes, checking that it sends the embedded byte ranges unchanged with gzip and
the matching content types, and rejects an unrelated Origin. The fixture uses
synthetic embedded bytes and HTTP response doubles; it does not prove the build's
asset contents or browser rendering.
It does not simulate the ESP-IDF HTTP server, Wi-Fi or physical SPI timing.

The P4 relay task reserves `RES_WIFI`, retains a no-sleep lease, and sends STOP
on cleanup even when the initial START response was lost. It retries a failed
C5 stop while retaining ownership. A local UI must keep showing this stopping
state instead of permitting another operation to claim the same radio.

## The model

```
                          USB CDC-ACM (P4-native)
 ┌──────────────┐  ◄───────────────────────────────►  ┌─────────────┐
 │ Companion app│                                      │  ESP32-P4   │
 │   (PC/phone) │  ◄───────────────────────────────►  │  (the brain)│
 └──────────────┘     BLE      ┌─────────────┐  relay  └─────────────┘
                  ◄───────────►│  ESP32-C5   │◄────────────────┘ SPI bridge
                               │ (BLE radio) │
                               └─────────────┘
```

- **The P4 is the single brain.** It terminates the security envelope, dispatches
  every command (locally or relayed to the C5 over SPI), and owns SD/flash and
  device state. Identical behavior on both transports - one place for crypto.
- **USB** terminates on the P4. [Native CDC](./app-guide.md#11-usb-cdc-acm)
  uses `CAFE:4004` by default. Storage mode only sends logs over CDC.
- **BLE** terminates on the **C5** (it owns the radio). The C5 is a transparent
  byte relay - it never parses companion payloads; all auth is on the P4.
- **One companion session at a time.** The first transport to attach owns the
  session; a second attach is rejected until it releases.

## Frame envelope (summary)

```
[MAGIC 'H''B'][VER][FLAGS][COUNTER u32][LEN u16][BODY][MAC 16 if FLAGS.auth]
BODY = [type][category][op][payload]
```

`category`/`op` reuse the `spi_protocol.h` ids (`SPI_CMD(cat, op)`) - one HAL
shared by app, P4 and C5. Types: `CMD`, `RESP`, `STREAM`, `LOG`, `HELLO`,
`HELLO_ACK`, `HELLO_FINISH`, `HELLO_READY`. Full field semantics: see the wire spec.

## Security (P4 only)

The [v2 pairing contract](pairing.md) combines the existing out-of-band PSK with
fresh X25519 keys and transcript-bound HKDF direction keys. The PSK is the only
user credential; signed FINISH/READY completes automatically without a PIN,
physical OK or pairing window. Pending keys expire after 30 seconds and do not
authorize commands or logs. Both USB reference clients verify response MACs and
replay counters.

The HMAC frame envelope remains version 1 and provides integrity; payloads remain
visible on the underlying transport. BLE Secure Connections is separate.

## Module map

**P4 (`firmware_p4/components/Service/host_link/`)** - core + both transports +
all local handlers: framing/dispatch/session arbitration, USB CDC, BLE relay,
security, the P4 log tee, the C5 log relay, file ops, device state/settings/
console-exec, and the streaming/heartbeat proxy.

**C5 (`firmware_c5/components/Service/host_link/`)** - BLE GATT server (NimBLE
NUS-style), the chunking transport to/from the P4, and the C5 log tee.

New SPI ids backing all this live in `spi_protocol.h` under `SPI_CAT_HOST = 0x06`
(BLE relay) plus P4-local `SPI_CAT_SYSTEM` ops (`SYSTEM_LOG`, `FILE_*`,
`DEVICE_STATE`, settings, console-exec). Per-file detail: the component READMEs.

## Command routing (P4)

After auth, each `CMD` is routed by id: file ops → local; device-state/settings/
console-exec → local; `SPI_CAT_SESSION` (heartbeat/stop) → stream proxy (local,
**not** relayed - the P4 keeps heartbeating the C5 itself); session-start ops
(sniffer) → `spi_session`; everything else → relayed to the C5.

## Logs & two consoles

Both chips tee their `ESP_LOGx` (without losing the local dev console). P4 logs
are emitted directly; C5 logs stream to the P4 (`SPI_ID_SYSTEM_LOG`) and are
re-emitted. Each `LOG` frame carries a `source` byte (P4 / C5) so the app renders
two separate consoles. Console-exec output is delivered as console LOG frames.
While the calling task captures stdout, its log tee does not also enqueue those
lines: the captured output supplies the single copy over Web, BLE or USB. This
guard is task-local; other tasks continue forwarding their background logs.

The embedded WebUI preserves a terminal draft on command failure or when the
originating view/session has changed. Only a successful acknowledgement in the
same connection epoch can clear the unchanged submitted text. This uses the
shared console command contract; it does not add a Web-only console endpoint.

The P4 relay recursion guard is task-local: a frame writer keeps its transport
logs on UART without feeding them back into the relay. Concurrent tasks still
enqueue their logs while Bluetooth/SPI is transmitting, including Ethernet
errors. The bounded queue can drop older entries under sustained overload.
`python3 tools/host_link/test_log_concurrency.py` checks concurrent logging and
recursive UART logging using host threads; hardware capture remains necessary.

## Toggles (NVS, default on)

| Setting | Off behavior |
|---------|--------------|
| `console_exec` | app can't run raw console lines (structured `CMD`s still work) |
| `log_over_ble` | no background logs over BLE; **USB always carries logs**; console-exec output always delivered |

## Boot order

**P4 (`kernel.c`):** `host_link_state_init` → `host_link_stream_init` →
`host_link_init` → `host_link_cdc_init` (deferred while the mux is on UART).
`host_link_log_init` runs from first transport use; BLE relay/advertising starts
on demand (`hostlink ble on`). C5 log relay is not started by the kernel.

**C5 (`kernel.c`):** `c5_log_init` right after `spi_bridge_slave_init`. The GATT
server is started on demand by the P4, not at boot.

## Phase status

All 8 phases (core+CDC, P4 log tee, security, BLE relay, C5 log forward, file ops,
device state+toggles+console-exec, streaming+heartbeat proxy) are **implemented
and build-validated on both firmwares**. See §15 of the wire spec for the
per-phase breakdown.

## Caveats (not yet hardware-tested)

- The transport layer is unexercised: the dev board's native USB pads are
  unsoldered and BLE hasn't been run. Everything is build-validated only.
- **NimBLE is single-owner**: host-link BLE, MeshCore and Meshtastic are mutually
  exclusive.
- **One `spi_session`**: the on-device UI sniffer and the companion sniffer are
  mutually exclusive (a start preempts the other).
- Device→app frames larger than the BLE MTU are split across notifications and
  reassembled by the app via `LEN`.

---

# P4

Terminates the companion-app protocol on the **ESP32-P4**. The P4 is the single
brain: it owns the security envelope, dispatches commands (locally or relayed to
the C5 over the SPI bridge), and owns SD/flash storage and device state. The same
behavior is exposed over **two transports** - USB CDC-ACM (P4-native) and BLE
(terminated on the C5, relayed here). Only **one** companion session is active at
a time.

- Unified cross-firmware overview: [`README.md`](./README.md)
- Wire format (envelope, types, ids): [`protocol.md`](./protocol.md)

This README is the **P4 component reference** - the file map and P4-side wiring.
The frame envelope, BODY types and the `SPI_CMD(cat, op)` id scheme are defined in
the wire spec; the end-to-end (app↔P4↔C5) picture is in the unified overview.

## Files

| File | Role |
|------|------|
| `host_link.c` | Core: reassembly, frame encode/decode, dispatch, single-session arbitration, `emit_frame` (RESP/LOG/STREAM). |
| `host_link_cdc.c` | USB CDC-ACM transport (TinyUSB composite). Claims the session on DTR; drops bytes when no app is attached. |
| `host_link_ble.c` | BLE transport relay: chunks frames to the C5 (`SPI_ID_HOST_TX`), reassembles inbound (`SPI_ID_HOST_RX` stream), drives the C5 GATT on/off and connection status. |
| `host_link_sec.c` | Security: PSK in NVS, ephemeral X25519, automatic key confirmation, HKDF direction keys and MAC/replay checks; libsodium + public PSA Crypto. |
| `host_link_log.c` | P4 log tee (`esp_log_set_vprintf`): ANSI strip, level, drop-oldest ring, worker → `LOG` frames `source=P4`. |
| `host_link_c5log.c` | Consumes the `SPI_ID_SYSTEM_LOG` stream from the C5 → `LOG` frames `source=C5`. |
| `host_link_files.c` | P4-local `FILE_*` ops over `/assets`, `/littlefs`, `/sdcard` (POSIX VFS), path-sandboxed, chunked. |
| `host_link_state.c` | Device state (battery/versions), the two settings toggles (NVS), and raw console exec (captured stdout → console LOG frames). |
| `host_link_stream.c` | Streaming + heartbeat proxy: starts session ops via `spi_session`, pushes records as `STREAM` frames, app-liveness watchdog, link-loss teardown. |

## Command routing (in `host_link.c`)

After authentication, `process_frame` routes each `CMD` by id:

1. `host_files_is_file_op` → local file ops (bypass the 256 B relay cap).
2. `host_state_is_local_op` → device state / settings / console exec.
3. `category == SPI_CAT_SESSION` → heartbeat/stop handled by the stream proxy
   (**not** relayed; the P4 keeps heartbeating the C5 itself).
4. `host_stream_is_session_op` → start a session-based stream (sniffer).
5. otherwise → relayed to the C5 via `spi_bridge_send_command`.

## Security model

- Only `HELLO` is accepted before keys exist. Every other inbound frame must be
  authenticated (valid MAC, fresh counter) or it is dropped + logged.
- Per-direction HKDF keys bind both ephemeral public keys, nonces and device
  identity; a valid PSK proof and signed FINISH are required. See [pairing](pairing.md).
- The PSK is provisioned out-of-band: shown as QR/hex on the P4 Companion
  screen (Bluetooth → Companion) and PC Monitor waiting screen and via the `hostlink psk` console command.
- BLE bonding is "just works" (LE Secure Connections, no MITM) on top of the PSK
  envelope, which is the real trust boundary.

## Toggles (NVS, default on)

| Setting | Effect when off |
|---------|-----------------|
| `console_exec` | the app cannot run raw console lines (structured `CMD`s still work) |
| `log_over_ble` | background logs are not sent over BLE; **USB always carries logs**, and console-exec output is always delivered |

## Boot wiring (`kernel.c`)

```
host_link_state_init();   // load toggles
host_link_stream_init();  // streaming proxy
host_link_init();         // core + PSK
host_link_cdc_init();     // USB transport
// P4 log tee and BLE relay workers start from transport use, not here.
```

## Status

All phases implemented and build-validated. **Not yet hardware-tested** - the
dev board's native USB pads are unsoldered and BLE is unexercised. Known runtime
caveats: NimBLE is single-owner (host-link BLE / MeshCore / Meshtastic are
mutually exclusive); the UI sniffer and the companion sniffer share one
`spi_session` (mutually exclusive); large device→app frames split across BLE
notifications and are reassembled by the app via `LEN`.

---

# C5

The companion app's **BLE transport terminates on the ESP32-C5** (it owns the BLE
radio). The C5 is a **transparent byte relay**: it ferries opaque host-link frames
to/from the P4 over the SPI bridge and forwards its own logs up. **All
crypto/auth lives on the P4** - the C5 never parses companion payloads.

Mirrors the proven Meshtastic/MeshCore phone-bridge pattern.

- Unified cross-firmware overview: [`README.md`](./README.md)
- Wire format: [`protocol.md`](./protocol.md)

This README is the **C5 component reference** (BLE relay + log tee).

## Files

| File | Role |
|------|------|
| `host_link_gatt.c` | NimBLE GATT server (NUS-style): a **write** char (app→device) and a **notify** char (device→app). "Just works" LE Secure Connections (no MITM). Splits notifications by ATT MTU; the app reassembles by frame `LEN`. |
| `host_transport.c` | Chunk/reassembly between BLE and SPI. BLE write → `SPI_ID_HOST_RX` stream (C5→P4). `SPI_ID_HOST_TX` chunks (P4→C5) → reassemble → BLE notify. Reuses `spi_mesh_chunk_hdr_t`. |
| `c5_log.c` | C5 log tee (`esp_log_set_vprintf`): keeps the local dev console, ANSI strip + level, drop-oldest ring, worker → `SPI_ID_SYSTEM_LOG` stream (C5→P4) as `[level u8][utf-8 text]`. |

## SPI ops (category `SPI_CAT_HOST = 0x06`, in `spi_protocol.h`)

| Op | Id | Direction | Purpose |
|----|----|-----------|---------|
| `SPI_ID_HOST_BLE_INIT` | `0x06A0` | P4→C5 cmd | start GATT + advertise (`spi_host_init_t { name_prefix }`) |
| `SPI_ID_HOST_BLE_STOP` | `0x06A1` | P4→C5 cmd | stop GATT |
| `SPI_ID_HOST_TX` | `0x06A2` | P4→C5 cmd (push) | device→app bytes → BLE notify |
| `SPI_ID_HOST_RX` | `0x06A3` | C5→P4 stream | app→device bytes (BLE write) |
| `SPI_ID_HOST_STATUS` | `0x06A4` | P4→C5 cmd | poll `spi_host_status_t { ble_connected, ble_subscribed }` |

`SPI_ID_SYSTEM_LOG` (`0x0007`, C5→P4 stream) carries the forwarded log lines.

## Dispatch

`SPI_CAT_HOST` is routed to `bt_dispatcher_execute` (alongside `SPI_CAT_BT` /
`SPI_CAT_MCORE`) in `spi_bridge.c`. The handlers call into `host_transport` /
`host_link_gatt`.

## Boot wiring (`kernel.c`)

`c5_log_init()` runs right after `spi_bridge_slave_init()` (it pushes to the SPI
stream). The GATT server is started on demand by the P4 (`SPI_ID_HOST_BLE_INIT`),
not at boot, so it doesn't hog NimBLE from the BLE attack features.

## Caveats

- **NimBLE is single-owner**: host-link BLE, MeshCore, and Meshtastic each refuse
  to init while another holds NimBLE.
- The C5 log stream is always enabled on this side; the P4 drops the resulting
  `LOG` frames when no companion session is active, and the **log-over-BLE**
  toggle (P4) gates BLE delivery. Build-validated; **not yet hardware-tested**.

## Integrated session generations and asynchronous ingress

P4 transport callbacks enqueue bounded input chunks; the host-link worker owns
frame reassembly, dispatch and teardown. Disconnect, reset and a new HELLO
invalidate the old session generation. Output producers retain their origin
generation, preventing late responses or stream frames from entering a new
session. Receive-queue overflow invalidates that session rather than splicing
incomplete frames. TX and security operations use recursive mutexes with the
TX-before-security lock order; transport callbacks do not wait for teardown.

`host_link_session_is_retired()` is a nonblocking core retirement barrier. It
stays false while a writer owns the session or until the worker has reset the
transcript and invoked the previous generation's teardown hooks. It does not
claim that asynchronous peripheral workers have finished: an exclusive UI must
also wait for their completion before reopening local tools. The check and the
worker's retirement generation share the session state lock. The native test
`python3 tools/host_link/test_session_retirement.py` covers deferred cleanup,
active ownership, repeated polls and another disconnect during teardown. The fixture
also checks that Ethernet, APDU and USB-route maintenance continue during
reconciliation, including pending/failed USB-route cleanup.
The same test runs the LF disconnect hook, ticket detachment, activity check
and result publication from production code. It advances a simulated worker
through cleanup and checks two writers, a stale release and a console job.
Only the session's own ticket is detached. An active LF job from any client
prevents `host_link_transport_unreserve()` from releasing an existing reservation.
The [USB route test](../../tools/host_link/test_usb_route.py) simulates this
busy indication and checks that STATUS remains readable and SET touches
neither the power lease nor the multiplexer.

`host_link_init()` defers worker startup until transport use. Workers use the
central scheduling macros, with radio/transport tasks on `SYS_CORE_RADIO`.
Canonical Muse tests do not execute the host-link transports; physical USB/BLE
streaming, reconnects and authorization require separate acceptance tests.

This integration adds quiescent unregister for runtime app command handlers.
The ABI 1.28 API table layout is unchanged and existing apps remain compatible.
The registry has 64 bounded internal-RAM slots. A build-time assertion checks
that all built-in ranges fit while leaving at least eight slots for dynamic
registrations; growing the built-in table beyond that budget fails compilation.
This avoids silently losing later handlers when a larger WebUI command catalog
exceeds the previous capacity.
Dispatch claims a fixed registry slot before releasing the table mutex, invokes
the callback, then releases that claim. Unregister removes eligibility immediately
and waits for existing invocations before returning, so app code and buffers can
be freed only after successful unregister. Concurrent unregister callers share
the retirement, and the slot cannot be reused until all have completed. A callback
trying to unregister itself or an active ancestor returns `ESP_ERR_INVALID_STATE`
without removing the handler. Callbacks must be short and may not wait for the app
task that is unregistering them; UI work belongs in that app task, not the Host
Link callback. Overlapping command ranges and response capacities above the
3072-byte shared response buffer are rejected. Each invocation also passes the
actual caller capacity and rejects an oversized returned length.
The app API refuses new Host Link registrations when its cleanup ledger is full,
and only unregisters handlers recorded for that app. A successful explicit
unregister also removes its ledger entry, so the app's later automatic cleanup
cannot remove a replacement handler registered under the same command range.

`python3 tools/host_link/test_dispatch_lifetime.py` runs the production registry
with pthread-backed FreeRTOS synchronization and UBSan. It checks concurrent
initialization, allocation failure, overlapping/full registries, response bounds,
two in-flight callbacks with concurrent unregister, continued service of unrelated
commands, recursive self-removal rejection, slot reuse and app-cleanup ownership.
This is a host lifetime
test, not a physical BLE throughput measurement.

## Native NFC and LF RFID capture

Categories NFC `0x12` and RFID `0x13` are P4-local authenticated commands with
bounded synchronous capture and task-owned antenna reservations. The existing
Muse category `0x11` is explicitly reserved. READ, STATUS and RECOVER wire layouts,
cleanup behavior and CLI examples are in [rf-commands.md](./rf-commands.md).
LF also provides the [native asynchronous commands](./rf-commands.md#asynchronous-native-lf-rfid).
The P4 service owns the ticket and radio through shutdown. The C5 browser
workbench uses the same operations exposed to BLE and USB clients. LF commands
include fixed ASK/PSK selection, read progress, record details, signal statistics,
protocol-only memory plans, public EM4305 settings, passive field detection,
active carrier tuning, manufacturer labels, suggested filenames and microSD
editing, renaming and browsing in existing subfolders. Prepare checks
or creates the fixed library root on request. List and Locate are read-only.
RawList, RawAnalyze and RawPair use the same authenticated storage worker to browse
`.raw` files and show [aggregate statistics](../rfid/README.md#raw-file-statistics)
without radio activity. RawAnalyze POLL v8 adds byte progress and the
offset of a malformed field or incomplete block. RawPair checks the
matching ASK and PSK files in order. Its v8 reply adds the part number
to the same progress fields. FileInfo reports
[file metadata](../rfid/README.md#file-information) for either file type.
Search matches part of a basename across the [library tree](../rfid/README.md#search-library).
CreateFolder adds a single subdirectory. Move [relocates a file](../rfid/README.md#organize-files)
without replacing a destination or changing its name.
RawRename and RawDelete operate on regular RAW files without loading
the contents. Clients confirm the full path before submission. The worker
updates any corresponding favorite under the same storage lease.
Favorites lists, pins, unpins and reorders [shortcuts on the card](../rfid/README.md#favorites).
Locate and RawLocate return the page and row of an exact basename in the
record or RAW list with its preceding cursor. Reassemble up to 632 bytes including the authenticated envelope
before validating this [response](rf-commands.md#asynchronous-native-lf-rfid).
Screen, UART and Host Link share admission and retain
independent terminal results. Disconnect discards the host result after cleanup.
All native LF POLL versions reject inconsistent snapshots. A record on a
failed or stopping write is diagnostic. The workbench leaves the editor
unchanged and never reports verification from those bytes.
Read tickets support an optional v2 POLL with the last receiver mode and
cumulative ASK, PSK, signal and candidate counts. Tune v2 POLL adds the
quantized timer frequency and duty alongside target and CL feedback.
Tune v6 adds the first sample eligible for the latest adjustment. The
browser negotiates v6, then v2 and v1 on explicit refusal. It confirms a
change only after an eligible sample with matching settings.
TIMER returns a separate preview. Its two timer counts supply the
four-decimal estimates in the browser without starting or adjusting a job.
Read and Load support v3 POLL for a short format description on Done.
Read also keeps the activity counts in v3. Read v4 appends the number of
events observed and up to eight recent event codes. The workbench requests
v7 for Read and v9 for Load and Edit. Load keeps the v7 display summary.
Load and Edit append the parser issue and line. The summary shows the same ID
as Info on FDX-A and FDX-B records while preserving the v4 Read history.
The older v5 omits the FDX-B number when the animal flag is clear.
On FDX-B, a trailing `?` marks a temperature code without the additional
block flag. Earlier versions retain their original descriptions. The WebUI
shows event ordinals and labels in the report area. It displays the summary
below the protocol until local editing invalidates it. Record details
uses Info. The reviewed path above the report comes from local state when
the folder, filename and editor still match the confirmed file. A normal four-byte
POLL continues to return v1. The browser keeps unsaved results until the user
confirms replacement or exit. It uses the original selector for Retry.
After confirmed release or disconnect, dismissal clears the editor and
returns control to the workbench caller even if the browser delays the
`close` event. An older dialog cannot clear a newly opened one.
The [workbench](../rfid/README.md) keeps Stop, Close and the operation
status outside the scrollable form. The file confirmation area shows the
current path and, when available, the last protocol confirmed at that path.
Checking deletion can preview the first seven bytes of an unmodified
local review. SUGGEST v1 keeps the original token. Version 2 adds date
and word styles in either order with the protocol name.
The existing START, POLL, STOP and CATALOG IDs remain stable. Both SPI
headers reserve ADJUST (0x24), SUGGEST (0x25) and TIMER (0x26) on the P4.
The browser's Timer preview converts Hz and duty to or from LEDC settings.
The estimate is separate from register feedback. No conversion submits
an adjustment or starts a job.
These categories are dispatched before the generic handler registry, preserving
the existing native app registration ABI. Disconnect/reset/HELLO cleanup also
retries any retained RF shutdown through the core worker.

## Trusted local RF callers

The existing core worker also executes queued internal NFC/RFID reads from the
native app ABI. The [local broker](../app_sdk/README.md#native-nfcrfid-api-abi-110)
copies its bounded request/response, serializes local calls and keeps antenna
ownership on the persistent worker. Local work uses an internal queue flag;
wire ingress always initializes that flag to false. It does not bypass the wire
MAC/generation checks or send a companion response. Session reconciliation still
runs before and after queued work, and the worker alone owns retained RF cleanup.

## Trusted local infrared calls

The existing local-call gate also routes decoded IR receive/send requests from
ABI 1.11 to a persistent-worker backend. IR uses a separate task-owned peripheral
lease and preserves native UI/companion ownership. These are internal queued
calls, not new unauthenticated wire commands; `IR_RX_FRAME` identifies the local
one-shot receive request only on the trusted queue. The wire handler retains
its existing stream semantics. See [IR ownership](../ir/README.md#app-worker-lease).

## ESP-IDF v6.1 compatibility

HMAC-SHA256 and the fixed 32-byte HKDF-SHA256 direction keys now use public
PSA APIs. PSK salt, transcript labels, truncation and wire encoding are unchanged.
The existing companion interoperability tests use real OpenSSL/libsodium at
an explicit adapter boundary; `tools/crypto/test_psa.py` separately validates
the production adapter against the actual SDK software PSA backend.

## PC Monitor

SYSTEM `0x4E` accepts PC telemetry on P4 over USB, the C5 BLE relay or the authenticated WebUI. Dev → PC Monitor uses the optional local collector on the browser computer; the website remains embedded in C5. See [setup and wire format](../pc_monitor/README.md).

## BLE handshake diagnostics

The C5 logs the first accepted write per connection as `First RX queued to P4`.
A write with an invalid length, failed mbuf copy or failed SPI enqueue returns
an ATT error instead of acknowledging bytes it could not relay. Queue acceptance
is not an acknowledgement of delivery to the P4; clients must still wait for
`HELLO_ACK` and must not replay a partially queued write automatically.

The P4 logs `BLE session acquired` and the first received chunk group per Host
Link generation as `First RX queued to Host Link`. Missing ownership or a full
Host Link receive queue produces a warning. These diagnostics include lengths
only, never PSKs or packet contents. A later `HELLO rejected` message identifies
security validation failure. BLE relay initialization is idempotent so reopening
PC Monitor can restart advertising after the screen previously stopped it.

## USB Storage diagnostic mode

When MSC is exposed, CDC interface 0 carries best-effort plain-text P4 logs from
the existing bounded log queue. Incoming CDC bytes are drained without companion
command dispatch; CDC session acquisition and binary writes are disabled in this
mode. The host-link command worker is not started solely for USB Storage.
After leaving MSC, normal native companion initialization starts that worker
if needed. Open `/dev/cu.usbmodem*` on macOS to inspect storage errors while the
USB mux hides the UART bridge. This diagnostic stream is not the console REPL.

## Native USB role changes

CDC is a restartable transport. USB host acquisition drains device callbacks and
uninstalls TinyUSB before running registered CDC cleanup. Cleanup invalidates the
companion session, stops its connection watchdog and deinitializes ACM. The shared
core/log worker remains available to other transports. CDC TX and watchdog reads
use device I/O leases; they skip access while the role is unavailable. Returning to
a native USB device function reinstalls TinyUSB and registers fresh CDC callbacks.
See [role ownership](../tusb_desc/README.md#explicit-ethernet-host-ownership).

## C5 transport memory

The 4 KiB reassembly buffer and 4 KiB transmit snapshot are explicitly allocated
in PSRAM on first transport initialization. Allocation failure unwinds the mutex.
These bounded buffers and mutex persist for the boot; reset clears assembly
state without freeing memory that asynchronous transport users may access.
The log forwarding task uses a checked, pinned PSRAM stack. Its queue remains
internal because producers include logging paths with stricter access contexts.

### Bluetooth input controls

The Bluetooth category exposes Bluetooth mouse and keyboard, using the same owned HID
service and dialog as BadUSB's mouse panel with BLE selected explicitly. It
waits for the current discovery pass to finish before opening and refreshes the actual radio state on
return. Movement, clicks, scrolling and optional circular jiggle keep the same
bounded input queue, inactivity timeout and retryable cleanup. The keyboard uses explicit key buttons and modifier toggles with US-layout semantics; these actions do not run scripts.

### Bluetooth signal tracking

Bluetooth discovery → Track signal follows the selected address using the C5
tracker and SPI `0x7B` snapshots. The browser polls every 300 ms and retains at
most 80 points locally. Samples older than 1500 ms are shown as missing, with
gaps in the graph; RSSI is not converted into a distance. Target mismatch or
malformed status stops polling and exposes a cleanup action.

Start, reads and Stop are serialized. Closing during start waits for its result
and then stops; lost start acknowledgements still require cleanup. Failed Stop
retains ownership and offers retry. Transport disconnection triggers P4 session
retirement, which retries tracker cancellation before releasing Companion.
The page does not launch a native LVGL tracker screen. Native polling and visual
and physical acceptance remain outstanding.

### Browser interface and deployment

The embedded page keeps `script-src 'self'` and `style-src 'self'`: presentation
markup must use the served CSS classes, not inline `style` attributes or event
handlers. Image/video previews, protocol text and LoRa graphs/identities follow
this rule. Dynamic spectrum heights and motion transforms are applied through
JavaScript style properties. Development previews must reproduce the style/script
policy when checking layout; a generic local server alone does not enforce it.

The entire website is embedded in the C5 application (HTML/CSS/JavaScript), served
by its HTTP server on port 80. Selecting Companion → Web browser temporarily
activates the configured Highboy hotspot. Join that SSID using the hotspot
password and open the local AP IP displayed by Highboy (normally 192.168.4.1).
No external server, computer or Internet connection is required. A desktop HTTP
server is used only to preview frontend changes during development.

Saved port scans retain the native network → host → port hierarchy. The return
control identifies its actual parent (Hosts or Networks). The location displays
the saved network/interval label and selected IP, retaining that context across
paging and Back; archive filenames remain available in the network list.
Below 600 CSS pixels,
archive and live-result rows become labeled cards so filenames, actions, port
states and banners remain visible without horizontal table scrolling; wider
displays retain columns. The scanner Close action stays visible while scrolling
on narrow screens and still drains the native stop before closing. Toolbar
checkboxes/radio buttons retain intrinsic width instead of the text-input minimum.

The AP lease preserves its existing SSID/password/IP and does not persist a new
radio preference. Commands that stop or replace this AP are rejected while the
HTTP server or its cleanup resources remain reserved. This includes both portal
start variants (`WIFI_APP_EVIL_TWIN` and `WIFI_EVIL_TWIN_TEMPLATE`), which otherwise
restart Wi-Fi and replace the AP configuration. Their native/BLE paths remain
available after WebUI teardown; web parity for a workflow that replaces the AP
requires an explicit transport handoff, not an unexpected loss of connection. It adds AP mode alongside an existing station connection and
restores the prior mode/power state when Companion stops. Cleanup failure retains
the lease for retry; it does not falsely report that Wi-Fi was restored. A lease
retained after partial startup or failed cleanup is not a ready AP: another
start returns `ESP_ERR_INVALID_STATE` until cleanup completes. Repeated start
of an already ready AP remains idempotent. The host AP fixture exercises both
paths with injected mode/start/stop failures.

For a dependent network service, the C5 Wi-Fi API provides an exclusive
`wifi_service_companion_ap_borrow/return` pair. Borrow requires a ready, active
Companion AP and rejects a second borrower. Companion AP stop rejects teardown
while borrowed without changing its ready state or radio mode. Return is
idempotent and retains ownership if the mutex times out. The borrower must
restore its DHCP/DNS/default-interface changes before returning the AP. This
primitive is consumed by the C5 Companion Ethernet start command; the P4 service has a capability-gated
Companion entry point, and the authenticated HostLink adapter exposes ticketed start/status/stop.
WebUI Wi-Fi → Share USB Ethernet exposes explicit start/stop and live status,
with Close waiting for cleanup. See [Ethernet sharing](../ethernet_share/README.md). Generic Wi-Fi stop/deinit must still be blocked by the
transport ownership guard.


System & firmware → Restart P4 requires explicit confirmation. Authenticated
SYSTEM `0x86` takes one byte: `1` arms a restart for 30 seconds, `2` arms
a handoff to native deep sleep, `3` arms native power off, and `0` cancels any pending action;
the successful response is empty. Only an exclusive connected Companion session
can arm it. The browser waits for acknowledgement before closing its session.
The supervisor restarts only after disconnection and successful transport and
power-lease cleanup. Physical BACK cancels the request. An arm that expires
while connected does not restart. Lost acknowledgements are not retried; the UI
reports the uncertain outcome and allows cancellation while still connected.
Host tests cover acknowledgement ordering, cancellation during an in-flight arm,
lost acknowledgement/disconnection, expiry and cleanup before restart. This is
not yet device acceptance evidence.

Power & battery → Deep sleep uses the same acknowledgement/disconnect sequence.
After successful cleanup, the supervisor publishes a one-shot UI request; only
then does the Companion screen navigate to the native deep sleep screen. The
service does not call LVGL or bypass sleep admission. USB power, busy radios,
resource leases and the native countdown still apply. The browser explains that
blockers appear on Highboy after disconnect and BACK cancels/wakes. Physical BACK,
explicit cancellation and expiry suppress the handoff. Host tests cover this
ordering, one-shot consumption, cancellation and expiry; device validation remains
pending.

Power & battery → Power off also waits for acknowledgement, disconnection and
successful cleanup before publishing a one-shot UI request. The UI invokes the
existing confirmed shutdown path: bridge maintenance admission, checked BATFET
request, output shutdown and microSD flush/unmount. With USB power present, the
device can remain on its shutdown screen until unplugged. The
[screen](../ui/README.md#companion-power-off-handoff) waits for RFID cleanup
and card release before displaying the unplug prompt. The transport has
already disconnected by then. Charger or bridge
errors remain visible on Highboy; the browser reports acceptance, not proof of
power loss. Physical BACK, expiry and cancellation suppress the request. Host
tests cover these gates and confirmation ordering; physical acceptance is pending.

System & firmware → C5 status reads installed and expected firmware with
SYSTEM `0x46`, then bridge state with diagnostics `0x61`. These are sequential
queries, not an atomic snapshot. Refresh clears old values before reading;
failed or disconnected queries never leave a previous successful result visible.
Closing drains the current query and does not issue a reset or synchronization
mutation. Host browser tests cover version framing, mismatch display, failed
refresh and close/disconnect while a query is pending; device acceptance remains.

Sub-GHz → Saved signals → Signal details reads at most the first 4 KiB of
the selected `.sub` through the shared bounded file reader. It accepts
`High Boy SubGhz File` and Flipper SubGhz Key/RAW headers. The browser lists
[format-only observations](subghz-commands.md#2-streams) by name and width,
and omits key, serial and button from their live summary. It displays complete
header fields (including protocol-specific keys), stops before `RAW_Data`, and
marks truncated previews. Captures and saved-file previews share hexadecimal key
formatting without numeric conversion or loss of high bits, plus MHz/µs units.
The saved-file view retains original values in an expandable field list; unknown
protocol fields are preserved as text. Derived protocol data is not synthesized
from a generic key. This is read-only metadata, not proof that a complete
file can be transmitted; the native sender remains the validator. Close and
disconnect cancel further chunks and drain the current read before releasing
the command gate. Browser host tests cover bounds, malformed headers, large RAW
files and late replies. A local Chrome fixture at 320 px verified a 128-bit key
wraps without clipping and leaves the timing fields and Close action visible.
This fixture does not validate radio transmission or the physical HTTP path;
device checks remain pending.

The WebUI includes Player and Lua/JavaScript; games and `.hb` apps are excluded.
The [acceptance matrix](webui-acceptance.md) records validation and remaining
work; sidebar entries alone do not establish feature parity.

Script status and pending-start replies are bound to their original connection
epoch and panel. A newer status request supersedes an older snapshot, preventing
stale interpreter permissions/output from returning after reconnect or refresh.
File selection, Stop and consent acknowledgements use the same connection guard.
Stop displays pending/error feedback; an unconfirmed consent decision disables
Allow/Deny until a fresh native status is read, avoiding blind resubmission.
Retired failures do not publish errors into a new session.

Scripts shows the selected language and byte size and provides **Review script**
before execution. Review reuses the bounded, read-only text viewer (64 KiB) through
the shared file-read contract; it does not start the interpreter or grant script
capabilities. Closing the viewer or disconnecting retires pending reads. Cancelling
a new file selection preserves the previous selection. BLE/USB clients can use the
same file-read contract; this WebUI presentation does not change that protocol.



The Saved networks dialog performs its initial query under the opening action's
existing command admission. Refresh and pagination acquire admission separately;
they do not nest the gate and silently skip the first read. Closing or reconnecting
retires the original listing response. This uses the existing shared saved-network
protocol without changing storage or transport behavior.

The shared microSD picker paginates results and keeps the command gate occupied
until an in-flight listing finishes, even if its dialog is dismissed. Navigation
stops active capture and screen streaming, closes the IR library, and requests
script cancellation before switching pages. A script that has not stopped keeps
its page visible so the user can retry; transport retirement still owns cleanup.

Infrared library commands in category `0x08` use operations `0x20`–`0x23`:
open accepts a UTF-8 `.ir` path under `/sdcard/ir/` and returns a little-endian
16-bit signal count; list accepts a 16-bit index and returns total/count followed
by up to 32 records (index u16, raw u8, protocol u8, frequency/address/command u32,
name length u8, name bytes). Send accepts a signal index; close has no payload.
File parsing uses bounded PSRAM storage, and transmission uses the native IR
service and its task-owned session. Files close on Companion retirement too.

Sub-GHz spectrum start (`0x09/0x06`) accepts center/span as two u32 values,
optionally followed by the native preset ID. Start failures propagate to the
browser; stop retains ownership while the native worker is still cleaning up.
The browser draws the measured 80-bin grid and retains 160 waterfall rows in its
canvas, with a fixed −110 to −30 dBm color scale. It does not allocate history on
the device or extrapolate unmeasured frequencies. This is a swept CC1101 RSSI view,
not simultaneous wideband IQ capture.

IR receive start optionally accepts byte `1` for extended capture frames. These
append NEC's extended-address flag and Sony's bit count to the legacy 10-byte
frame. Empty start payloads retain the old frame format; transmit accepts either
10 or 12 bytes. The browser requests the extended form and uses canonical `.ir`
protocol names when saving, including `Samsung32`, `Kaseikyo` and `SIRC20`.
Decoded export is rejected for protocols requiring RAW serialization rather than
writing a file the native parser cannot read.


The responsive dashboard includes actual P4/C5 firmware versions, battery and
radio state, recent browser-session activity, Wi-Fi survey, BLE discovery,
NFC/LF identification, Sub-GHz capture and saved-signal replay, infrared capture,
LED/speaker feedback, microSD files, a bounded UTF-8 text editor, console,
DuckyScript execution, display/sound settings and online OTA. Screen sharing is
read-only while the dedicated Companion screen owns local navigation. Native
`.hb` app starts return BUSY during this exclusive session; they cannot take over
the display behind the connection screen. Uploading `.hb` files remains possible.

Wi-Fi survey and BLE discovery retire their polling job and clear expired results
when the Companion connection closes. Both scan controls become disabled with
a reconnect message; login rebuilds the page and permits a fresh scan. An old
in-flight status response cannot restart polling or change the disconnected UI.
These browser lifecycle cases are covered by `radio_disconnect.test.mjs`; they
do not identify the transport cause of a physical disconnection.

The C5 measures only the `httpd_resp_send` call for Companion API responses.
A send taking at least 250 ms produces a warning with fixed route class, duration,
byte count, result and suppressed warning count. All API routes share one
five-second log gate, so slow RX/TX cannot flood the Companion log stream.
Tokens, payloads and raw URLs are never logged. This measures socket-send time,
not request arrival, HTTP-task scheduling, RF airtime or browser round-trip time;
a client timeout without a warning does not exclude transport latency.

The shared action wrapper binds success/error notifications and activity entries
to the originating connection epoch. Retired actions finish draining before the
shared busy gate reopens, but cannot publish feedback into a new session. Current
errors remain visible, including synchronous validation failures. Six host cases
cover current/retired success and failure, gate draining and synchronous failure.
This does not replace each workflow’s own cancellation and ownership checks.

The OTA form waits for a valid native status before enabling mutations. On a
failed or malformed status query, Check, Download, Install, Cancel and route/host
editing stay disabled. Refresh status remains available and only queries the
existing operation; it never starts or repeats an update. A valid reply restores
the controls appropriate to that native state. Three host regressions cover
query recovery and retired-panel refresh. This is not physical OTA acceptance.

The connection form owns a monotonically changing attempt identity. Cancel
invalidates that identity and clears the key/error; late success or failure cannot
hide a newly opened form or re-enable its pending submit button. Submitting with
Enter uses the form’s primary button when no submitter is provided, and duplicate
pending submissions are ignored. Four browser tests cover cancel/retry races,
current failure/retry and dismissed-form failure. The transport authentication
protocol is unchanged; these tests do not prove a physical AP pairing session.

Configuration reads each settings section only while its originating panel and
connection remain current. A failed initial read exposes Retry reading settings
and explains the failure in the panel; it does not enable incomplete controls.
The Configuration battery panel disables charge requests while reading telemetry.
A failed read replaces old values with an explicit unavailable status; a response
from a retired panel or disconnected session cannot populate a new panel or
reactivate its charge controls. This does not change the native charge policy.

Analyzer start snapshots its selected frequency/span and originating panel before
awaiting Stop. It rechecks the authenticated connection and panel after Stop and
Start replies, so a retired response cannot reveal or reset a replacement graph.
Radio Stop also captures operation identity: an older reply cannot clear a newer
operation or publish a stopped result into another page/session. Analyzer status
replies also check operation identity before stopping the radio or changing the
status label; a delayed failure cannot stop a replacement capture.
IR receive snapshots its mode and originating control before awaiting cleanup.
Only that live panel/session may start capture; late acknowledgements or failures
cannot change another operation. A current lost acknowledgement retains cleanup
ownership while closing admission to incoming capture events. All four IR send
operations clear cleanup ownership only if their own operation is still current;
an old acknowledgement cannot clear a replacement radio operation. The AC form
binds submission to its originating connection and form node, rechecks after Stop
and Send, and discards late success/failure rather than publishing to a new panel.
Universal and saved-file IR sequences treat connection/page/control retirement as
cancellation. They check before starting work after Stop and suppress retired
load/progress/completion output. Cleanup removes temporary listeners and disables
the original Stop control rather than looking up a replacement panel control.
IR library browsing/pagination, rename and captured/saved replay check the same
originating session before and after asynchronous stages. A retired picker/open
reply cannot initiate another library request; retired write/send replies do not
publish success. Existing live errors remain visible. Saving an IR capture exposes
checked write progress, success and errors in the capture panel. Session retirement
cancels further upload chunks and suppresses stale success; writes already
acknowledged may leave a partial microSD file, as with the shared upload API.
Declining replacement leaves the existing file unchanged. Sub-GHz capture detail
requests use a per-selection identity in addition to the connection epoch: a newer
selection retires earlier details and save controls even when reusing the panel.
Capture saves show progress/result/error locally and reject non-boolean native
completion flags rather than reporting malformed acknowledgements as success.
NFC/RFID read and antenna-status/recovery controls retain their originating page,
connection epoch and panel. Retired replies do not parse/publish tag data or send
follow-up status queries. The LF session library shares this guard for listing,
selection and mutations, including suppressing late save success.
Sub-GHz receive
also snapshots mode/hopping/frequency before cleanup and reserves its Stop
operation before Start, retaining cleanup after an acknowledgement failure.
RAW/hopping validation occurs before stopping the existing operation. Saved-signal
sending validates and copies the selected filename before cleanup; a later picker
change cannot substitute another file. Retired controls cannot send after cleanup
or report late success/failure into a replacement page/session. Hold transmission
binds release handlers to their own controller and checks connection epoch, panel
and operation before cleanup/status queries, preventing old cleanup from issuing
commands after reconnect. Current-session failures still retain retryable cleanup.

Navigation cleanup is bound to the originating connection epoch and page.
If a periodic status refresh owns the command gate, a navigation click waits for
that read to finish and then runs the normal cleanup. Only the latest destination
is retained; disconnect, replacement of the originating page, or selecting the
current page retires the pending click. Transfers, settings writes and interactive
operations still reject navigation while busy rather than queueing a later action.
After any pending stop/status reply, retired cleanup does not send subsequent
commands into a reconnected session or overwrite its page. Live cleanup failures
still block navigation and remain visible. Player stop polling requires a complete
status response before treating playback as stopped. Player status reads also bind
to the connection epoch: late success/error replies cannot change a reconnected
view or cancel its playlist. Automatic advance rechecks ownership after the
track-switch acknowledgement before arming the next track. File/library/video
selection and playback controls likewise reject replies from an earlier connection.
A cancelled track start sends cleanup Stop only in its original session, so a
late acknowledgement cannot stop playback after reconnect.

Remote screen retains stream cleanup ownership when Start/Stop acknowledgement
is uncertain. Stop shows pending/error state in the panel and remains retryable;
late failures from a retired stream cannot affect a restarted view. Its browser
assembler accepts only 240×320 or 320×240 RGB565 strips and retains at most one
307,200-byte RGBA assembly buffer. This does not unlock physical navigation.

LoRa telemetry reads clear the previous sample, show an in-progress message, and
check the originating connection epoch and panel before decoding RSSI/counters.
Retired successes/errors cannot repaint a new session; current failures expose a
retry without presenting old measurements as fresh.

Sub-GHz settings GET/SET bind to the connection epoch and mounted panel before
decoding or applying replies. Retired failures cannot refresh settings or publish
an error in a new session; current save failures still read back authoritative
settings before exposing retry.

Developer diagnostics binds memory, boot-map, crash and battery reads to the
originating connection epoch and mounted panel. Retired responses are discarded
before decoding, and retired failures cannot publish an error or continue the
query chain in the new session. Current-session failures remain visible.

APDU history and EMV records use single-column exchange cards: sequence/status/time, wrapped
TX/RX bytes, then outcome flags. Long exchanges keep their own bounded byte
viewer and do not squeeze the title or error text into narrow side columns.
Sub-GHz adjustment controls, mesh channels and node actions use wrapping action
rows, so multiple buttons cannot occupy the same grid cell.

Browser appearance follows `prefers-color-scheme` through centralized CSS color
variables; the default is dark. Light appearance covers panels, dialogs, form
controls, file lists, console/editor surfaces and status text. This is independent
of the device theme selected in Configuration and does not write settings to P4.
The spectrum redraws its last bounded 80-bin trace on browser appearance changes,
including after Stop, without advancing history or requesting another sweep.
Reset drops that trace; detached canvases are ignored. Remote-screen pixels and
the calibrated waterfall palette are not recolored.
Palette tests require 4.5:1 contrast for normal text/status colors on primary
surfaces and white text on primary buttons, including hover. Disabled controls
retain their disabled opacity and are excluded from that contrast guarantee.

Files exposes MicroSD and Internal assets volume buttons. List/grid switching
reuses the current rows without another device request. The chosen layout survives
folder, volume and pagination refreshes until leaving the panel. Asset browsing and
downloads use the existing read-only HostLink root; the asset list omits edit/delete
and disables upload/folder creation. Mutation handlers also reject that root when
invoked directly. Parent navigation stays at the selected volume root. Volume
changes reset pagination and retired-panel buttons cannot change the new view.
Previous-page, upload-picker and transfer-cancel controls also validate the
originating panel and authenticated connection epoch before acting. Old handlers
cannot change pagination, open a picker or cancel a transfer after navigation,
replacement or reconnect. Cancellation remains available during an active
transfer; the upload picker remains blocked for read-only assets and busy state.

Inside `/sdcard/rfid` and [`/sdcard/lfrfid`](../rfid/README.md#archive-on-microsd),
**RFID info** opens record metadata and **RAW statistics** checks the
selected file in place. Only the second directory uses RFID START v3.
The LF RFID workbench also offers **Search RFID files > Browse archive**.
It keeps the selected root with each results page. A blank archive filter
shows files of both types, including those in subfolders.
If a filename cannot fit the 255-byte UTF-8 field, Files explains the
limit and points to the RFID search for that directory tree. Previous
page stays available when there is an earlier page. The browser never
selects a shortened filename.
A refused archive request never switches to the library. A RAW format
error offers **File information** for the original path. **Analyze ASK + PSK**
checks both files in place and points to the affected part on failure. These actions
use the P4 storage worker and return no file contents. Neither action
opens the editor, downloads a file or enables RF. The file name remains
the download control. Recognized RAW rows omit the text tools.
The P4 [converts OEM names](protocol.md#browser-file-transfers) in these
two directory trees for the same UTF-8 selection in Files and LF RFID.
**Back to files** or Escape returns focus to the original row while the
page and connection are still current.

MP3/WAV rows offer Open in Player for both permitted volumes. The handoff drains
the previous page, checks its connection/panel again, then selects the exact path
in the existing Player. Playback starts only with its Play button. SD MP4/M4V/MOV
rows offer the existing Video details dialog; this is metadata inspection, not
video playback. The metadata service currently accepts SD paths only, so flash
video rows retain download without advertising an unsupported inspection action.

JPEG/PNG/GIF files also offer View image. The browser downloads at most 4 MiB,
checks the format and dimensions, then decodes locally; Highboy continues using
bounded file-transfer chunks. Dimensions are capped at 4096 per axis and 16 Mi
pixels. GIFs additionally allow at most 128 frames and 16 Mi cumulative full-canvas
pixels, with frame bounds/subblocks checked. Animated PNG is rejected explicitly.
Embedded PNG video covers share the same static-PNG chunk validation: truncated
chunks and animation control are rejected before creating the browser image.
Cover transfers retain their 4 MiB, dimension and pixel limits and read only
the indicated range of the video, never the entire movie.
Unsupported/oversized images remain downloadable. Close/Escape/disconnect cancel
further reads and drain the outstanding reply, detach image callbacks and release
the blob URL; decoder failures also release the URL and leave Close usable.

On narrow screens Files stacks name, size and actions per entry instead of
compressing three columns. Recognized image/audio/video extensions expose their
media actions without text-edit/preview buttons. Other file types retain bounded
text inspection. Files smaller than 1 KiB display their exact byte count.

The Files list offers a read-only text preview independently of the editor limit.
It reads at most 64 KiB in bounded transfer chunks, labels truncated files, rejects
binary/NUL and malformed UTF-8 data, and omits an incomplete trailing UTF-8
character when the preview ends mid-character. Close/Escape and transport loss
cancel further reads, drain the outstanding reply and remove the dialog. Reconnect
does not revive the previous preview. BadUSB picker results, execution consent,
mouse return, Stop and status requests are bound to their originating form and
connection epoch; stale replies and failures cannot update a later session.
This same dialog serves BadUSB file review;
it does not execute content or modify files.

File downloads are limited to 64 MiB in browser memory, transfers use 3072-byte
chunks, and text editing is limited to 64 KiB. The text-save, upload-overwrite and file-delete confirmations use an
asynchronous, themed dialog: the HTTP receive loop remains live while it is open.
Cancel, Escape and disconnect reject the decision; confirmation cannot survive
a disconnected session. New-folder name entry uses the same nonblocking dialog
lifecycle and rechecks the original folder/view before creating it. Infrared capture
naming, rename and overwrite confirmation also use asynchronous dialogs; they
retain the selected capture and recheck the originating view after each decision
before sending a command. Sub-GHz capture names follow the same rule. LoRa
channel naming and disable confirmation also check that the original channel
row still belongs to the current list, so refreshing the list retires a pending
decision. OTA installation and forgetting saved Wi-Fi credentials use the same
nonblocking confirmation; closing the originating dialog, changing pages or
reconnecting retires pending actions. Saved-network dialogs close on disconnect. Saving an open hotspot also requires
an asynchronous confirmation and is cancelled if its settings dialog closes.
DuckyScript execution, session-tag removal, scan-archive deletion and recording
replacement use this shared dialog too. Archive refresh invalidates old delete
controls; recorder status polling continues while awaiting replacement consent.
Editing overwrites only after user
confirmation. UTF-8 BOMs are retained. Saving unchanged text preserves the original
bytes, including mixed line endings. Edited files retain uniform CRLF, CR or LF;
files with mixed line endings use LF after an edit. The byte limit is checked
after that conversion. The editor reports byte progress and errors locally, disables
text changes during a save, and drains the current write when closed, cancelled
or disconnected. A successful save remains reported as successful if the later
folder refresh fails. An interrupted upload leaves a partial file; it is not reported as
successful. Cancellation is checked after local source reads and network replies,
including the final reply. The shared transfer helpers independently latch
transport loss for the entire operation, including local source reads and
progress callbacks. Reconnecting cannot resume an old upload/download, even
when the caller's cancellation callback stays false. Listeners are removed in
all success/error paths; interrupted writes remain partial rather than replayed.
A sent/acknowledged write cannot be recalled and may remain on the microSD. Short
local source reads fail before another write instead of looping without progress.
File listings are paginated views, not snapshots of a changing folder. A reply
is discarded after panel replacement, disconnection, folder edits or page-offset
changes; entry actions retain the folder that produced their listing. The shared tool
picker offers an explicit retry on listing failures, including at its source root.
Retry keeps the folder/page and cannot overlap a pending read. A disconnect closes
the picker, unregisters its listener and ignores late replies/errors; the pending
command is allowed to settle before the caller continues.
Logs retain at most 400 browser lines and activity retains 30 events. Radio
captures stop when leaving their tool page or when the authenticated session ends.
A bounded discovery scan can finish on the C5 after a browser disconnect; existing
radio power settings are not implicitly turned off by leaving the browser.

The client sends one command at a time. C5 output credits prevent the P4 from
pushing a new frame into a full browser queue. A three-second stalled reader ends
the transport instead of accumulating memory. The same three-second frame budget
bounds output chunks: a TX that times out before acquiring the local SPI mutex
keeps its offset and bytes and may retry only while the session generation is
current. Each attempt uses the remaining budget, capped at the existing one-second
SPI timeout. Cancellation stops retries. Any send/response uncertainty remains
fatal; failed STATUS/RX traffic is not hidden by this local-contention handling.
Host tests cover unsent first/middle chunks, cancellation, total deadline and
uncertain TX failure without retry. Physical reliability still requires device
validation. Ingress validates contiguous SPI
chunks and session identity. The P4 keeps its session reservation while asynchronous
peripheral shutdown is pending. C5 listener/queue memory is freed only after the
HTTP task has stopped; persistent Host Link worker storage remains allocated as
documented above. A C5 communication failure keeps the device on a visible
Stopping/error screen while retrying cleanup, rather than unlocking live resources.

Open Companion → WebUI to start the configured hotspot, join that network,
then use the AP IP address shown or its address QR and log in with the WebUI account. Both firmware
applications must be updated for this shared contract. The compressed WebUI is
embedded in the C5 application, so application-only updates of P4 and C5 install
it; no separate assets or microSD copy is needed.

HTTP is intended for a trusted local network. Host Link authenticates commands
and their integrity but does not encrypt payloads or authenticate the HTTP page
itself. A network attacker capable of replacing the page could steal an entered
password; do not expose this listener to the Internet or use it on an untrusted network.
Web passwords are not stored in localStorage/cookies or URL fragments. The browser
may offer its own password manager; browser-managed string copies cannot be
securely erased. Application payloads remain unencrypted except the account-update
credential, wrapped with a nonce-bound mask derived from the ephemeral session key.

### Validation scope

`npm test` exercises crypto interoperability, transport failures, bounded file
transfers, radio-record decoding and both screen orientations. Native tests in
`tools/host_link/test_web_transport.py`, `test_files.py`, `test_update.py`,
`test_session_retirement.py`, `test_web_relay.py` and `test_ducky_cancel.py` cover production adapters
with mocked hardware, including failures and cancellation. Firmware builds verify
the paired headers, assets and memory budgets. Browser layout inspection is a
local preview, not a physical-device throughput or radio acceptance test. Hardware
validation still needs repeated BLE/Web entry/exit, browser loss, simultaneous
connection attempts and operations under real traffic after both chips are flashed.

### Companion circular mouse movement

The Remote mouse panel adds an explicit Start/Stop circular jiggle control for
USB/BLE HID. It uses the native USB mouse view's 16-unit radius and 18-degree
steps (20 positions), sending relative differences through the existing mouse
input command. Each acknowledged report is followed by a 70 ms delay; network
latency can make it slower than the native LVGL timer. No extra firmware task or
unbounded command queue is created. Manual movement/click/scroll is disabled
while jiggle runs. Loss of focus, hidden tab, disconnect, Close, transport error
or a non-ready mouse status stops scheduling. Firmware's existing input timeout
and transport retirement remain the fallback if the browser disappears.

Browser tests check a complete zero-net-displacement circle, one report at a
time, stop/restart during a pending report and focus-loss cleanup. USB/BLE host
behavior and visual validation remain pending.

### Bluetooth master preferences

Opcode `0x7F` remains the C5 discovery-status operation and must relay unchanged.
Bluetooth category commands `0x7D` (GET), `0x7E` (SAVE) and `0x80` (STATUS)
are handled on P4. GET returns 38 bytes: version 1, name length, maximum peers,
visibility, saved enabled state, name limit, peer limit, then 31 name bytes.
SAVE accepts name length, maximum peers, visibility and the UTF-8 name bytes;
it preserves the enabled preference and returns a four-byte save ticket.
STATUS accepts that ticket and returns busy, applied and a little-endian signed
32-bit error. Deferred saves always leave applied false: they persist preferences
without changing the current radio session. Stale tickets are rejected after
another connection-settings operation replaces their result. Browser timeout or
navigation does not resubmit or cancel the accepted storage operation.

### WebUI USB routing

SYSTEM `0x87` accepts one boolean byte (native USB versus CP2105 UART).
It requires an exclusive connected WebUI session and idle peripheral tools.
SYSTEM `0x88` returns eight bytes: version 1, confirmed native route, session
ownership, pending cleanup/switch, and signed little-endian 32-bit error.
The asynchronous mux result precedes CDC initialization. While switching,
other commands return busy; status remains readable. Closing the USB dialog
keeps the selected route. Ending Companion restores the original route before
releasing ownership and its no-sleep lease. USB Host and exposed HID/MSC/voice
prevent a route change. This uses the embedded C5 HTTP interface and P4 driver;
it does not move the WebUI transport onto CDC. Cleanup preserves the first
failure for status reporting, even if restoring the original route succeeds.
A failed wake-lease release retains ownership and retries; duplicate failures
share one warning/LED event rather than blinking on each cleanup pass.


### NFC configuration session

NFC operations `0x40`–`0x43` reserve start/status/stop/submit for the shared NFC
configuration service. Start accepts no payload and returns a nonzero 32-bit
little-endian session ticket. It requires idle Companion peripherals. Status and
stop require that ticket; submit appends one operation byte: field off/on,
regulator auto, diagnostic, slow/normal/fast poll timing (values 0–6).
Stale tickets and malformed lengths are rejected without changing hardware.

Status is 32 bytes: ticket at 0, version 1 at 4, flags at 5 (running, ready, busy,
stopping, field on, valid diagnostic in bits 0–5), identity/amplitude at 6/7,
regulator mV u16 at 8, current-limit/manual booleans at 10/11, error i32 at 12,
revision u32 at 16, guard microseconds u32 at 20, minimum FDT u32 at 24 and FDT
validation boolean at 28. Remaining bytes are zero; multibyte values are LE.
Stop is asynchronous. Disconnect invalidates the ticket and requests stop;
Companion remains non-idle until radio cleanup completes. Other NFC/RFID commands
are busy while this session owns the frontend. The NFC configuration panel uses
this contract for confirmed field/timing/diagnostic controls and waits for cleanup
on Close. An unknown start acknowledgement closes Companion to retire ownership.
Host tests in `tools/host_link/test_nfc_config.py` check admission, wire bounds,
snapshot encoding, invalid operations and stale tickets; no hardware claim.

### NFC merged key dictionary

The browser dictionary session is bound to its original connection. A disconnect
permanently retires it, clears the entered key immediately and drains an in-flight
request before removing the dialog. Replies arriving after reconnection are
rejected; queued ADD/PAGE/STOP commands cannot target a replacement session.
Close retains retry behavior for ordinary transport failures while still on the
same connection. The shared NFC dialog style keeps Close visible when scrolling.


NFC operations 0x48–0x4c are start/status/stop/page/add for the native merged
MIFARE Classic dictionary. Start requires idle Companion peripherals and returns
a four-byte LE ticket. A worker loads flash plus SD keys into a checked 2304-byte
PSRAM snapshot (384 six-byte keys); its bounded 6144-byte stack stays internal
for filesystem operations. No bulk allocation falls back to internal RAM.

Status takes the ticket and returns 12 bytes: ticket, busy byte, duplicate byte,
count u16 and error i32. Busy responses zero result fields until the worker has
released storage/power. Page takes ticket + first index u16 and returns ticket,
first index u16, page count u16 and up to 16 six-byte keys. Add takes ticket + six
key bytes, executes the native duplicate-aware persistence, and reports completion
through status. A failed initial load cannot be followed by Add.

Stop takes a ticket and returns one byte indicating cleanup still pending. It
must be retried until zero. Disconnect uses the same cleanup through Companion
retirement. Snapshot memory is freed only after the worker completes; NFC/RFID
operations are blocked while this dictionary session is owned. The browser NFC
Key dictionary panel pages through the merged snapshot, accepts exactly six-byte
hexadecimal keys (including native whitespace/colon/dash separators), and waits
for confirmed completion before showing saved/duplicate feedback. Close drains
the current request and retries firmware cleanup. Input and transport key buffers
are cleared after submission/close; JavaScript string zeroization is not guaranteed.
Page selection changes only after a successful read, so a failed Next/Previous
request leaves the last confirmed page available for retry. Browser dialog tests
cover navigation failure, malformed input and Close during a pending addition. `tools/host_link/test_nfc_dictionary.py` executes the adapter with
allocation/task/storage doubles and sanitizers; this is not hardware validation.

### Compatible NFC dump catalog

NFC `0x58` starts a bounded asynchronous directory batch, `0x59` polls it,
and `0x5a` cancels/releases it. These commands run on P4 through the authenticated
Companion bridge; the HTTP server remains on C5. START is 16 bytes:
protocol u8, UID length u8, UID[10], directory cursor u32 LE. It returns a fresh
u32 ticket. Supported protocols are Classic, Plus, Ultralight/Type 2 and
ISO15693/SLIX. Other operations must be idle before starting a batch.

STATUS and STOP take the ticket (u32 LE). STATUS has an 18-byte header:
version=1 u8, running u8, ticket u32, error i32, next cursor u32, count u8,
has-more u8, rejected-file count u16. Each of at most four entries follows as
filename byte length u8 plus that many bytes (no NUL). All multibyte fields are
little endian. An empty batch with has-more is not end-of-directory. Rejection
means the selected protocol parser did not accept the file; it may belong to
another protocol. I/O/allocation errors are returned separately.

STOP returns one byte: 1 while the worker is cancelling, 0 after its SD lease
and PSRAM allocations are released; retry the same ticket until 0. A completed STOP is
idempotent until another START or disconnect invalidates that ticket. Disconnect
requests release even without a browser STOP. Active catalog work participates
in the Companion busy/lifecycle checks and blocks competing NFC/RFID operations.
The idle page remains owned until replacement or release. Catalog selection is separate from loading and emulation. NFC protocol START
selector 45 binds a file load to an expected identity: selector 45 u8, native
loader selector u8 (10/23/25/27), protocol u8, UID length u8, UID[10], then
filename bytes without NUL (1–109 bytes). The reported operation remains the
native loader selector. Expected protocol must match that loader; the UID is
checked against the actual parsed session copy before publication. No RF listener
starts during catalog selection or load. The browser exposes this flow from
saved Classic, Type 2 and Plus identities.

Host tests: `tools/nfc_api/test_profile_catalog.py` exercises worker ownership,
replacement, cancellation and allocation/task failures; `tools/host_link/test_nfc_catalog.py`
checks admission, wire capacity, ticket retirement and error deduplication.

### SLIX reader credentials

The protocol reader accepts optional passwords in separate Read, Write, Privacy,
Destroy authentication and EAS/AFI fields. Each is empty or exactly eight hex
characters. Clear passwords only clears browser input; it does not alter the card.
START selector 6 accepts the original one-byte unauthenticated request or 22 bytes:
`[6, mask, read[4], write[4], privacy[4], destroy[4], eas_afi[4]]`. Mask bits 0–4
select candidates; other bits and wrong lengths/reader types are rejected.
Credentials are copied into the owned worker and its temporary copy is wiped on
completion/failure/release. The existing native reader saves a `.nfc` capture with
these credentials for later restore/emulation; no global configuration is changed.
The browser wipes input values on submission/change/close/disconnect and its
serialized request buffer on both success and failure. Loaded restore uses only
its profile credentials, not those from the native screen.

### Type 4 application creation

NFC → Protocol readers → Create Type 4 application opens a dedicated confirmed
workflow. It calls the existing native application creator, not the loaded NDEF
profile writer. No RF operation starts on opening the dialog. START `0x20`
accepts exactly `[46, 1]`: selector 46 plus explicit confirmation. It rejects a
missing/invalid confirmation, a small output buffer or busy RF/mutation owner,
then returns the normal fresh four-byte ticket. STATUS reports operation 46;
STOP and disconnect use the existing owned protocol lifecycle.

The dialog shows native result lines, supports Stop and waits for non-running
cleanup before Close. Existing applications are not erased by the native
creator; failed/cancelled creation may be incomplete. The user must reopen the
dialog to start another creation. Dispatcher and browser tests cover validation,
confirmation, busy state, ticket, delayed stop, cleanup retry after transport
failure and disconnect during start. The dialog uses the shared responsive NFC
layout with sticky Close controls; failed cleanup retains Stop/Close for retry.
Physical card compatibility and visual acceptance remain unverified.

### NFC P2P transfer

The browser session permanently retires on transport loss. Late acknowledgements
and cleanup retries cannot cross into a reconnected transport. The dialog cancels
polling, disables actions and drains the pending command before closing; retired
connection listeners are removed on completion and close.

The embedded NFC page exposes the native text/URI NFC-DEP + LLCP + SNEP transfer.
NFC commands 0x50/0x51/0x52 start, read status and stop. START takes one payload
selector (0 text, 1 URI) and returns a four-byte little-endian session ticket.
STATUS and STOP require that ticket. STATUS is 20 bytes: ticket at 0, version 1
at 4, running at 5, native state at 6, payload at 7, signed error at 8, MIU at 12,
attempt count at 14, NDEF length at 16, SNEP response at 18, reserved zero at 19.
The three numeric transfer fields are uint16 little-endian. STOP returns one byte:
1 while cleanup remains pending, 0 when ownership has been released.

Completed transfers retain their Host Link session until checked STOP; the
browser requests it on completion before enabling Send again. Unrelated NFC
and LF operations are rejected meanwhile. Disconnect invalidates the ticket,
requests cancellation, and retirement keeps retrying until the worker releases
its frontend and power lease. No blocking service Stop runs on Host Link.
Unknown start acknowledgement makes the browser retire Companion rather than
guess a ticket. Browser polling shows actual attempts, MIU, NDEF size and SNEP
response. Cleanup failures leave Close available for retry. Text and URI contents
match the native screen; this is not an arbitrary file-transfer protocol.

Host adapter tests cover ticket/buffer validation, status encoding and deferred
cleanup. Browser tests cover wire validation, close during start, ambiguous start
and failed-close retry. Physical interoperability and rendered layout review are
still pending.

### C5 maintenance after Companion disconnect

Authenticated system command `0x86` uses one action byte: `0` cancels, `1`
restarts P4, `2` opens deep sleep, `3` powers off, and `4`–`7` request C5 link
sync, C5 restart, C5 ROM download or the native C5 log console respectively. The latter displays SPI log events on the
Highboy screen; it is not a UART command terminal. Action `8` installs the local
`/sdcard/c5/TentacleOS_C5.bin` through the service-owned C5 updater after cleanup.
The native screen shows transfer and verification; closing that screen does not
cancel an active flash. See [C5 updater](../c5_flasher/README.md).
Arming only acknowledges the request. The browser closes its transport afterward;
the supervisor drains Companion ownership before publishing the native UI handoff.
An explicit local stop cancels the request. The C5 serves the web interface, so
maintenance results appear on the physical display after the connection ends.
The status dialog opens confirmation before arming and does not retry uncertain
requests automatically. The log-console action opens the native screen; it is not a
remote C5 shell.

Native C5 maintenance publishes its result through an atomic mailbox consumed by
an LVGL timer. Closing the screen deletes that timer and cancels subsequent
relink attempts; an already issued hardware command is allowed to return.
Reentry retains ownership until the worker finishes and consumes the result once.
Task/timer allocation failure prevents a new operation. The host test
`python3 tools/host_link/test_c5_maintenance_ui.py` exercises task creation failure,
close/reentry, cancellation during relink delay, bounded retries and publication
ordering with address/undefined-behavior sanitizers. This is not hardware evidence.

### Classic full capture transport

The embedded Companion reader includes MIFARE Classic full capture, separate from
its single-block inspector. NFC PROTOCOL_START selector 42 (one byte) starts the
owned capture; selector 43 followed by its current little-endian u32 ticket saves
retained data. Both return a fresh u32 ticket. The existing bounded status packet
reports selector 42/43, native progress, coverage and storage results. PAGE uses
its existing ticket/u16-page framing; only Classic permits idle ERROR/CANCELLED
results as well as DONE. Owner checks and retained-result validation still apply.
Stop retains partial data for inspection/save. START selector 44 followed by the
current little-endian u32 ticket releases an idle Classic result and echoes the
same ticket. It rejects active work and stale tickets; repeating the current
release after a lost reply succeeds without releasing twice. It does not create
a new status operation. Close waits for this acknowledgement; a missing or
malformed reply keeps the dialog open for retry. Transport disconnect retires the
allocation after worker cleanup. A subsequent NFC protocol operation retires the
previous capture. The browser exposes manual save and retry after failed saving;
no automatic dump is created by this capture workflow. Host tests cover this
contract; physical card/transport acceptance is still pending.

## Web background refresh and interactive admission

The embedded Web client serializes device requests. An interactive action arriving
while the periodic status refresh is running waits for that refresh to finish;
only one pending click is retained. Navigation, replacement of the page content,
or a session change discards the pending action. An existing foreground operation
still reports busy rather than being interrupted or queued. No wire contract or
native/BLE/USB service behavior changes. NFC/RFID entry controls, antenna status
and cleanup, identification, session-library actions and Terminal submission use this same admission
gate; they must not silently discard clicks during telemetry. Background polling
remains silent. Tests: `interactive_action.test.mjs` and
`rf_session_lifecycle.test.mjs`;
rendered hardware observations are tracked in the WebUI acceptance matrix.

### WebUI license notices

The WebUI keeps the full project notice in source comments. The bundle generator
reuses its own header for JavaScript; HTML and CSS retain their source notices
inside gzip. No adjacent `.license` files are generated. The component README
notice covers its JSON package metadata and bundle manifest, which cannot carry
comments. npm metadata declares `GPL-3.0-or-later`. Third-party notices remain
in `bundle/THIRD_PARTY_NOTICES.txt`.
