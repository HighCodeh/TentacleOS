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

End-to-end companion-app link, spanning **both firmwares**. This document is the
single cross-firmware view: how the pieces fit, who owns what, and where to look.
It deliberately does **not** repeat the per-file reference tables - those live in
the component READMEs, and the byte-level wire format lives in the protocol spec.

- Companion app implementation guide: [`app-guide.md`](./app-guide.md)
- Wire spec: [`protocol.md`](./protocol.md)
- PSK authentication and ephemeral keys: [`pairing.md`](./pairing.md)
- WiFi command reference (per-command payloads): [`wifi-commands.md`](./wifi-commands.md)
- Bluetooth command reference (per-command payloads): [`bluetooth-commands.md`](./bluetooth-commands.md)
- System command reference (housekeeping, data pipe, OTA): [`system-commands.md`](./system-commands.md)
- IR command reference (transmit/capture/torch): [`ir-commands.md`](./ir-commands.md)
- Sub-GHz command reference (CC1101 rx/tx/spectrum): [`subghz-commands.md`](./subghz-commands.md)
- Audio command reference (speaker/tone/chime): [`audio-commands.md`](./audio-commands.md)
- LED command reference (RGB status LED): [`led-commands.md`](./led-commands.md)
- BadUSB command reference (Ducky script run/abort/status): [`badusb-commands.md`](./badusb-commands.md)
- LoRa command reference (radio config + broadcast chat): [`lora-commands.md`](./lora-commands.md)
- App manager command reference (install/list/start/stop/remove/grant): [`app-commands.md`](./app-commands.md)
- NFC/RFID capture reference (native P4 antenna ownership): [`rf-commands.md`](./rf-commands.md)
- Reference tester (all groups over USB CDC): `tools/host_link/cli.py`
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
before and after relay initialization. Relay storage is retained with the workers; closing the Companion screen does not destroy an authenticated session.
Initialization failures release queue storage before a retry where no worker
owns it. This moves approximately 10.6 KiB of payload storage out of internal
RAM without reducing queue depths. Build verification does not establish runtime
heap headroom; measure with USB Ethernet and the authenticated BLE relay active.
`python3 tools/host_link/test_queue_memory.py` exercises PSRAM allocation failure,
queue/task creation failure, cleanup, retries and idempotent initialization.

File response staging, captured console text, Sub-GHz file lists and the IR RAW
copy are CPU-only external BSS. Internal locks, task stacks and SPI DMA storage
are unchanged. These buffers remain bounded and preserve their existing ownership.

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
- **USB** terminates on the P4 (CDC-ACM in the TinyUSB composite, alongside the
  BadUSB HID).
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

`host_link_init()` defers worker startup until transport use. Workers use the
central scheduling macros, with radio/transport tasks on `SYS_CORE_RADIO`.
Canonical Muse tests do not execute the host-link transports; physical USB/BLE
streaming, reconnects and authorization require separate acceptance tests.

This integration adds quiescent unregister for runtime app command handlers.
The ABI 1.28 API table layout is unchanged and existing apps remain compatible.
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

SYSTEM `0x4E` accepts PC telemetry on P4 over USB or the existing C5 BLE relay. See [setup and wire format](../pc_monitor/README.md).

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
