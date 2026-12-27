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

# TentacleOS - P4 ↔ C5 SPI Bridge

## Retained SPI failure diagnostics

`c5 diagnostics clear` reads and clears P4-local diagnostic records before a test.
`c5 diagnostics` reads them afterward, over UART or a reconnected Companion,
without sending any SPI command. Each group retains the first failure since clear
and counts subsequent failures: board controls (0), Ethernet (1), other commands
(2). Records contain command ID, local/lock/send/receive/validate/peer phase,
ESP error, P4 uptime in microseconds and elapsed command time. Confirmed peer BUSY
responses and Ethernet STOP cleanup are excluded. Small synchronized control
records remain in internal RAM until clear or reboot; packet data and credentials
are never retained. These diagnostics do not change timeouts, retries or fail-closed
USB routing. A lock timeout is distinguishable from a sent command whose response
was lost. Host tests exercise record retention; hardware reproduction is still
needed to identify the Ethernet failure.

Receive failures also emit one `rx_wire` summary alongside `rx_fail`. The older
`rx_fail zero` counts the decoded output buffer, which is deliberately zeroed when
an outer envelope is rejected; it is **not** evidence that MISO was electrically
zero. `rx_wire` separately counts raw all-zero/all-one buffers, invalid envelopes,
valid replies for another session/sequence, other envelope kinds, oversized replies
and accepted envelopes. Counts include the short FETCH used between long stream
reads and reset for each receive operation, so they need not equal `rx_fail polls`.
No raw bytes, session IDs, credentials or payloads are retained or printed.

C5's rate-limited `RX drop reasons` line shares the existing rejection-log gate
and reports cumulative classification counts: invalid envelope, expected long
non-request read, request length mismatch, invalid whole-packet inner frame,
FETCH without cache, session mismatch, sequence mismatch and unexpected kind.
Valid long non-request frames reach the diagnostic classifier even before the
Ethernet packet cache exists. They count as `long_read`, not malformed `length`;
large requests still require the cache. This does not repair missed requests
or relax session/sequence validation.

A long FETCH reaching the next RX is deliberately dropped before a short FETCH
arms the cache; that counter alone does not indicate corruption. `last` in the
existing rejection summary remains the last accepted opcode, not the rejected
packet's identity. The `crc` counter now requires an actual failed inner CRC,
rather than merely recognizing an inner sync/type. Counter classification does
not change admission, recovery, clock speed, timeouts or retry eligibility.
Production host tests cover each reason, saturation, and actual `transport_read`
handling of corrupted versus valid stale responses. Hardware timing/ISR loss
still requires correlation with these summaries; neither rejection totals nor
raw-zero reads alone establish an electrical root cause.

`RX sequence reasons` further separates rejected FETCH packets behind or ahead
of the last accepted sequence, older REQUEST packets, same-sequence REQUESTs
without an exact cached match, and other envelope kinds. Counters saturate and
share the existing rejection log rate limit; no sequence values, sessions or
payloads are printed. An exact cached retry remains accepted and is not counted.
FETCH-ahead can occur when request delivery was missed; it does not by itself
establish why delivery failed. This diagnostic subdivision does not change wire
format, admission or retry policy. Production-classifier tests cover each class
and reset of the classification after an accepted cached request/session error.

The read-only `SPI_ID_WIFI_SCAN_STATUS` busy snapshot also permits bounded exact
request retransmission under the existing locked session/sequence. A lost status
request must not unnecessarily abort a local-network ping/port scan. This does
not retry scan starts, extend command deadlines, or replay commands across a
peer reboot. Host transport tests include lost delivery, delayed response and
peer reboot for this status operation; hardware acceptance remains separate.

The read-only `SPI_ID_SYSTEM_PING` liveness probe uses the same bounded exact
request retry as status queries: retransmissions at 20 ms intervals, within the
original receive deadline and locked session/sequence. This recovers a dropped
request without declaring a responsive peer unavailable solely for that loss.
Cached replies do not redispatch the request, and a rebooted peer cannot accept
a retry under the previous session. Host fault-injection tests cover lost
requests, delayed replies, expired cache and peer reboot. This does not establish
the cause of intermittent hardware delivery failures or replace hardware testing.

Evil Twin start, capture, and template commands use the same exact-request retry.
The C5 transport cache returns a duplicate response without redispatching the
operation, so a lost response does not leave the P4 reporting a failed start or
template transfer when the C5 already accepted it.

## V2.03 pin ownership

Bridge pins are unchanged. There is no IRQ connection: C5 defaults to POLL,
rejects other modes with `ESP_ERR_NOT_SUPPORTED`, and never configures GPIO3
for IRQ. The compatibility IRQ setter does not access GPIO. P4 initializes
GPIO0/1 low to release the C5 reset/boot transistors before starting services.
This stage does not implement automatic hardware recovery or change the v2
command contract / transport revision 1. See [pins](../pins/README.md).


How the two microcontrollers in TentacleOS talk to each other.

This document contains the **architecture overview** and the details for both
sides. For side-specific detail and migration recipes see:
- [P4 master](#p4): protocol spec, command reference, session lifecycle and stream transport.
- [C5 slave](#c5): dispatching, result delivery and session responsibilities.

---


## V2.03 remote IR extension

`SPI_ID_IR_REMOTE` (system 0x11) carries revision-1 IR backend requests. It is
separate from P4-local companion `SPI_CAT_IR` operations. Full frames are
uploaded before commit; IDs and session epochs prevent duplicate optical TX.
C5 dispatch is nonblocking; RMT execution/teardown belongs to the IR worker.
A new SPI master session or transport recovery cancels the old IR session.
Same-master HELLO/FETCH recovery does not repeat a commit. See [IR](../ir/README.md)
for serialization, limits, capture fragments and release acknowledgement.

## Current SPI-only transport revision 1

The paired command protocol remains v2. The physical P4/C5 link now wraps the
existing frame in a **32-byte envelope**; USB/BLE keep their existing framing.
Older v2 firmware without this envelope is incompatible: update both chips as
a pair. Package manifests require `spi_transport_revision: 1`; matching only
the protocol number is insufficient. Existing partition layouts are unchanged.

The envelope contains a magic, transport revision, message kind, inner frame
size, a 64-bit P4 session, a 64-bit C5 boot session, a 32-bit transaction number,
a CRC-16 and zero reserved bytes. Both sessions and the transaction number are
covered by the CRC. Sessions are random nonzero identifiers, not authentication
keys. CRC detects accidental corruption; it does not authenticate a hostile peer.
Normal transfers are **296 bytes** and stream reads **2080 bytes**, both DMA
word-aligned. The 264/2048-byte layouts below describe the inner frames.
P4 checks DMA capability and address/length alignment against the internal cache
alignment before a transfer. Direct DMA uses `SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL`
and does not require free heap for duplicate buffers. Only transfers that need
SDK bounce buffers retain the heap reserve check for their actual memory pool.
The normal P4 transport scratch buffers live in PSRAM and use
`SPI_TRANS_DMA_USE_PSRAM`; cache-alignment bounce buffers therefore also come
from PSRAM, rather than allocating internal DMA RAM on each stream poll.
The PSRAM reserve query uses `MALLOC_CAP_SPIRAM` alone: IDF normalizes
`MALLOC_CAP_DMA | MALLOC_CAP_SPIRAM` during allocation, but its heap information
queries do not, and would report zero for that combination. Host admission tests
model this distinction for both boot/control packets and stream packets.
A local `ESP_ERR_NO_MEM` can
therefore be distinguished from a peer timeout; it is not evidence of bad SPI
wiring. The paired protocol remains v2; see the Ethernet extension below for
whole-packet transfers and the current 10 MHz default.
Session START diagnostics distinguish a validated C5 rejection from a local or
transport failure. For sniffer START, the bridge additionally reports admission
state (`suspended`, `alive`, recovery permission) or a failed transport send.
`ESP_ERR_INVALID_STATE` alone is not a physical-link diagnosis: it also maps the
peer's BUSY response. A short RX at C5 startup must be correlated with later
traffic before attributing an application-start failure to it.

- `HELLO` establishes the peer boot/session before application traffic. Only this
  side-effect-free negotiation is automatically retransmitted during resync.
- `REQUEST` carries a command exactly once. The C5 checks the session and a
  strictly newer transaction number before dispatching it. An exact duplicate
  of the latest request returns its cached response; changed bytes with the
  same number and older requests are rejected.
- `FETCH` asks only for the cached response matching the current sessions and
  transaction. Polling therefore recovers a damaged/lost response without
  repeating the command or consuming another stream batch. After an invalid
  long stream read, P4 sends a command-sized FETCH (296 bytes) before the next
  2080-byte read: C5 accepts only short FETCH requests, including when its
  receive DMA buffer has capacity for a long Ethernet request. If a delayed response is still armed, this
  short transfer can truncate it; C5 retains the cache and subsequent FETCH/read
  cycles recover it without redispatch. The original absolute deadline applies.
- `RECOVER` asks the P4 to stop clocking for 50 ms and invalidate its session.
  The pause is honored under the bridge mutex, including across calls; a short
  caller deadline fails rather than extending the deadline to finish the pause.
- `RESPONSE` is accepted only for the current peer sessions and transaction,
  even if a stale response has a valid inner CRC and the same command ID.
  STREAM inner headers also echo `SPI_ID_SYSTEM_STREAM` (`0x0006`), including
  empty batches; a zero command ID is invalid and cannot satisfy that request.

Ethernet commands (`0x15xx`), Companion HOST_TX/HOST_STATUS, embedded WebUI
HOST_WEB_STATUS/TX/RX (`0x06A7`–`0x06A9`), SYSTEM_STATUS/PING/STREAM,
WIFI_SCAN_STATUS (`0x0150`) and board
NEGOTIATE/STATE/SET have bounded
transport recovery: while holding
that same bridge transaction lock and before its original deadline, the master
can retransmit the byte-identical REQUEST at 20 ms intervals until the original
command deadline. Retries never extend that deadline or allocate a new sequence;
peer/session changes still stop the operation. Failed-receive diagnostics include
the retry count. The host model covers an 85 ms admission gap (longer than the
former three-retry window) with exactly one dispatch, and an unavailable peer
that still expires at the original deadline. This model is not proof of the
physical cause of a runtime SPI failure.
The retained 296-byte request lives in PSRAM. Sessions and transaction number never
change during this recovery. A request lost before admission can execute once;
a duplicate admitted request returns the existing C5 cache without executing a
second operation. The C5 classifier already supports this exact-request cache hit.
A restarted peer rejects the old session; recovery never negotiates a new session
or resubmits the command after timeout. Other commands retain FETCH-only polling.
WebUI TX/RX use the same duplicate-safe request recovery; this does not
retry input consumption or output enqueue operations. If the matching C5 cache
is unavailable, only a still-new request in the same peer session may execute;
an older transaction or a changed peer session is rejected. No replay occurs
after the deadline or after a new HELLO session.

STREAM (`0x0006`) uses the same automatic cached-request recovery. The host
fixture executes the production stream encoder, classifier and master receive
loop with a lost initial request, delayed reply and peer restart. It verifies
one queue drain, unchanged sequence, bounded timeout, recovery after a short
transfer consumes a pending long response, and no redispatch after cache expiry
or session replacement. Physical regression acceptance is tracked separately in
[WebUI acceptance](../host_link/webui-acceptance.md).

IR_REMOTE (`0x0011`) remains FETCH-only. Its harness injects duplicate wire
requests through the production classifier/cache publication and IR dispatcher
with simulated RMT. These checks establish cache semantics, not automatic IR
retry scheduling or physical DMA/ISR timing.

The PHY fixture additionally models a one-time 1000 µs delay before a queued RX
becomes available after response TX. It drops the next request's clocks before
classifier admission, then lets subsequent FETCHs reach the production classifier.
The test confirms valid future-sequence FETCH rejections against the previous
cache. Existing protected Web TX recovers through its real byte-identical retry
loop with one execution and unchanged sequence; STREAM and IR_REMOTE retain their
current no-retry policy, reach the original 100/250 ms deadline and execute nothing.
No production allowlist or retry flag is overridden. This is a reproducible model
of a possible queue-to-hardware transition, **not** proof of the measured ISR delay,
electrical behavior, or the cause of current hardware rejection counts. IR side
effects are separately tested through the actual backend as described above.

The status extension addresses a host-tested delivery-loss path: a missing
REQUEST cannot be recovered by FETCH alone because there is no corresponding
cache entry. Hardware logs with all-zero response polls and rejected FETCHs
are consistent with this path, but do not establish why delivery was lost.
This does not diagnose electrical integrity or HTTP/task scheduling.
`tools/spi_transport/test_transport.py` tests lost delivery, delayed responses,
no duplicate execution and peer restart with the production master/classifier.
The host suite also runs 5000 mixed Ethernet/control transactions with injected
request loss, response corruption and response delays, checking at-most-once
execution and the absolute deadline. Hardware reliability under Ethernet traffic
still requires validation.

The master uses one absolute deadline for command lock acquisition, session
negotiation and response polling. A synchronous hardware transaction already
started may finish after that deadline; this is not a hard peripheral watchdog.
After a response timeout the next request first resynchronizes with HELLO. The timed-out
command is **not** replayed: its effects may already have happened, so callers
must reconcile application state rather than assuming timeout means no effect.
`spi_bridge_send_command_with_phase` additionally returns the final phase to the
caller in caller-owned storage. Only `ESP_ERR_TIMEOUT` with `SPI_BRIDGE_PHASE_LOCK`
proves that this call never acquired the mutex or submitted a request. A caller
may retry those unsent bytes within its own bounded operation deadline and after
checking cancellation. SEND/RECEIVE/VALIDATE failures do not grant that permission;
they can have uncertain effects. The original command API is unchanged. Production
host tests distinguish local contention, send failure, lost response and validation
failure; no shared last-error snapshot is used to decide whether to retry.

Counter exhaustion negotiates a new P4 session before reusing transaction IDs.
A C5 restart requires negotiation of its new boot session before more commands.

C5 keeps static DMA buffers and descriptors alive until completion. A short TX
whose descriptor was returned no longer halts the bridge: the next RX is already
queued and the response remains cached for FETCH. Invalid/short RX is discarded
without dispatch. Every accepted descriptor is tracked until the driver returns
that exact descriptor, including when only the TX half of a pair was accepted.
Response completion has a 2-second limit; an idle RX may wait indefinitely.

On failure the sole bridge task drains tracked completions for at most 2 seconds.
P4 polling supplies the clocks; received bytes during draining are discarded, never
dispatched. Buffers and descriptors are not touched while still owned by DMA.
Once all ownership is returned, C5 sends RECOVER, waits at most 2 seconds for its
completion, clears the old cache/session and rearms RX with a fresh C5 session.
The P4 then resumes with HELLO. A lost/corrupt recovery notice can delay negotiation,
but cannot cause command replay. The pause helps scheduling; safety does not depend
on the C5 running inside a particular timed window. This path never calls queue
reset, frees the driver or reallocates DMA memory while clocks might be present.

There are at most three recovery attempts per C5 boot. Unknown descriptor ownership,
a stalled drain/notice, or exhaustion escalates to an ESP-IDF software restart of
C5, temporarily interrupting its services. Two automatic recovery restarts are
allowed; a checked RTC counter survives software resets. Power-on or a non-software
reset starts a fresh budget. Successful traffic does not erase the restart budget.
After exhaustion the task parks with static buffers retained and logs that a
power-cycle is required. The P4 has no wired C5 reset pin; it cannot recover a C5
whose CPU itself is no longer executing. Application commands with unknown outcomes
remain the caller's responsibility, including across C5 restarts.

There is still no electrical ready signal on the polling boards. The 100 us CS
idle gap and initial 400 us response delay are scheduling margins, not readiness
guarantees. Four fast polls use 150 us gaps, then polling yields for 2 ms.
Framing/CRC/session checks and cached-response retrieval contain missed readiness
windows; they cannot guarantee timing under arbitrarily delayed interrupts.

Validation: `python tools/spi_transport/test_transport.py` executes the production
codec, master transport helpers and C5 admission logic with an explicit fake PHY
and clock, under ASan/UBSan. It covers duplicate requests, late replies, changed
requests with a reused ID, restarts, counter exhaustion, corruption, bounds,
response retrieval, bounded negotiation and the recovery pause. The fake PHY
requires exact command RX sizes, including during cache retrieval. Regressions
cover a corrupt stream response and a delayed response truncated by a short
FETCH, with both empty and populated batches, and assert no command reexecution
or second batch consumption. The separate
`python tools/spi_transport/test_recovery.py` executes the production ownership
tracker and supervisor against a fake IDF queue, including partial enqueue,
returned/unknown descriptors, short completion, stuck DMA, deadlines and retained
restart budgets, also with ASan/UBSan. Physical qualification still needs
SCLK/CS capture under radio and flash load, including peer resets and removed
power; host tests cannot establish electrical reliability or throughput.

## 1. Roles

TentacleOS runs on two chips with a clean split of responsibilities:

| Chip | Role | Owns |
|------|------|------|
| **ESP32-P4** | Main OS / "brain" | UI (LVGL display), apps, storage (micro-SD via SDMMC), USB, the SPI **master** |
| **ESP32-C5** | Radio co-processor | WiFi, Bluetooth (NimBLE), LoRa, the SPI **slave** |

The P4 has no native WiFi/BT radio, so every radio action (scan, connect,
sniff, attack, mesh, …) is a **command sent to the C5** over SPI. The C5
executes it on the radio and returns results / streams data back. Anything that
needs the micro-SD is routed from the C5 to the P4 over this same bridge - the
C5 stores only on its internal flash (LittleFS).

```
        ┌────────────────────┐   SPI (10 MHz, mode 0, DMA)   ┌────────────────────┐
        │      ESP32-P4      │  ── SCLK / MOSI / MISO / CS ──►│      ESP32-C5      │
        │   (master / OS)    │  ◄──────── IRQ ───────────────│  (slave / radio)   │
        │                    │  ── UART1 + RESET/BOOT ───────►│  (firmware flash)  │
        └────────────────────┘                                └────────────────────┘
```

---

## 2. Physical layer

Two independent links connect the chips:

### 2.1 SPI bridge (runtime data path)

Standard **4-wire SPI, 1-bit, full-duplex, mode 0, 10 MHz, DMA-driven**
(`SPI_DMA_CH_AUTO` on both sides). The P4 is master, the C5 is slave. A separate
GPIO line (**IRQ**) lets the slave signal "response ready" to the master.

| Signal | P4 GPIO | C5 GPIO |
|--------|---------|---------|
| SCLK   | 20      | 6       |
| MOSI   | 21      | 7       |
| MISO   | 22      | 2       |
| CS     | 23      | 10      |
| IRQ    | 2       | 3       |

- **DMA** is mandatory: frames are 264 B (and stream frames 2 KB), far above the
  SPI hardware FIFO (~64 B). DMA also frees the CPU during transfers.
- Because of DMA, **every transfer length must be a multiple of 4 bytes** - see
  the frame sizing notes below.

### 2.2 UART + control (firmware flashing only)

The P4 flashes the C5's firmware over a separate UART link using the official
`esp-serial-flasher` component. Not used at runtime.

| Signal | P4 GPIO | C5 |
|--------|---------|----|
| UART TX (P4→C5) | 46 | GPIO12 (U0RXD) |
| UART RX (C5→P4) | 47 | GPIO11 (U0TXD) |
| RESET  | 48 | EN |
| BOOT   | 33 | IO0 (GPIO0 strapping) |

---

## 3. Frame format

Every packet on the SPI bus starts with a fixed **7-byte header** (5 bytes of
framing + a 2-byte CRC-16):

```c
typedef struct __attribute__((packed)) {
  uint8_t sync;     // 0xAA
  uint8_t type;     // 0x01 CMD, 0x02 RESP, 0x03 STREAM
  uint8_t category; // spi_cat_t - subsystem
  uint8_t op;       // operation within the category
  uint8_t length;   // payload bytes that follow (0-255)
  uint16_t crc;     // CRC-16 over [type,category,op,length] + data
} spi_header_t;
```

`SPI_MAX_PAYLOAD` is **255** (not 256): the header's `length` is a `uint8_t`, so
256 was never representable. For a RESP, `length` also counts the status byte, so
its data maxes at 254.

`SPI_FRAME_SIZE` = header + `SPI_MAX_PAYLOAD`, **rounded up to a multiple of 4**
for DMA = **264 B** (unchanged: the header grew by 2 and the payload cap shrank by
1). The command/response path always transfers `SPI_FRAME_SIZE`.

### Frame-integrity CRC (SPI-1)

Every frame carries a **CRC-16/CCITT** (the ESP-ROM `esp_rom_crc16_le`
implementation) over the header's `[type,category,op,length]` plus the data bytes.
The `sync` byte (framing marker) and the `crc` field itself are excluded. Inline
helpers in `spi_protocol.h`:

```c
uint16_t spi_frame_crc(const spi_header_t *h, uint16_t data_len);  // compute
void     spi_frame_seal(const spi_header_t *h, uint16_t data_len); // stamp into a fresh frame
bool     spi_frame_valid(const spi_header_t *h, uint16_t data_len);// verify on receive
```

`data_len` is `header.length` for CMD/RESP frames, or `2 + batch_len` for STREAM
frames (whose `header.length` is 0 and whose real size lives in the leading `u16`
of the payload). The receiver drops any frame that fails `spi_frame_valid` - a
mismatch means the bus corrupted it. The CRC catches bus corruption; it does
**not** catch a drifted `spi_protocol.h` (intact bytes, different meaning) - that
is the job of the proto-version check (SPI-2, §8).

### Command identifier = `category` + `op`

A command is identified by two header bytes that pack into a single 16-bit value
in code via `SPI_CMD(cat, op)`. The C5 routes to a dispatcher by `category`
alone; `op` selects the operation within it.

| Category | Value | Routed to |
|----------|-------|-----------|
| `SPI_CAT_SYSTEM`  | `0x00` | inline system handlers |
| `SPI_CAT_WIFI`    | `0x01` | `wifi_dispatcher` |
| `SPI_CAT_BT`      | `0x02` | `bt_dispatcher` |
| `SPI_CAT_LORA`    | `0x03` | reserved for future raw LoRa (not yet handled on either chip) |
| `SPI_CAT_MESH`    | `0x04` | meshtastic (split BLE/WiFi transport) |
| `SPI_CAT_MCORE`   | `0x05` | meshcore → `bt_dispatcher` |
| `SPI_CAT_HOST`    | `0x06` | companion host-link BLE relay → `bt_dispatcher` |
| `SPI_CAT_SCREEN`  | `0x07` | P4-native screen sharing over the USB host link (handled locally, never relayed) |
| `SPI_CAT_IR`      | `0x08` | P4-native IR (handled locally by `host_link_ir`, never relayed) |
| `SPI_CAT_SUBGHZ`  | `0x09` | P4-native Sub-GHz (handled locally by `host_link_subghz`, never relayed) |
| `SPI_CAT_AUDIO`   | `0x0A` | P4-native audio (handled locally by `host_link_audio`, never relayed) |
| `SPI_CAT_LED`     | `0x0B` | P4-native status LED (handled locally by `host_link_led`, never relayed) |
| `SPI_CAT_SESSION` | `0xFF` | inline session handlers |

In C, the `SPI_ID_*` constants stay single named values (e.g.
`SPI_ID_WIFI_SCAN = SPI_CMD(SPI_CAT_WIFI, 0x10) = 0x0110`), so call sites and
dispatcher `case` labels are unchanged - only the wire carries the two bytes.
The full command table is `spi_protocol.h`; the app-facing per-command payloads
are in [`../host_link/`](../host_link/) (`wifi`/`bluetooth`/`system`/`ir`/`subghz`/`audio`/`led-commands.md`).

### Response status

A `RESP` frame's **payload byte 0 is the status** (`spi_status_t`): `OK (0)`,
`BUSY (1)`, `ERROR (2)`, `UNSUPPORTED (3)`, `INVALID_ARG (4)`; the rest of the
payload is the response data.

---

## 4. Command / response flow

The bridge is a master-driven request/response protocol with an IRQ handshake:

```
P4 (master)                                  C5 (slave)
   │  clock CMD frame (264 B)  ───────────►   receive into armed RX buffer
   │                                          route by category → dispatcher
   │                                          build RESP, arm TX buffer
   │  ◄────────── IRQ rising edge ──────────  pulse IRQ (~10 µs)
   │  clock again to read RESP (264 B) ───►   transmit RESP
   │  parse status + payload
```

- The P4 catches the IRQ via a **GPIO rising-edge interrupt** (ISR → semaphore),
  so the C5 only needs a short (~10 µs) pulse - no held level, no millisecond
  delay.
- The C5's `bridge_task` keeps a **receive transaction always armed in hardware**
  (it queues the next RX before the current response finishes), so a command is
  never missed in the gap between transfers, even under task preemption.
- A per-command **mutex** on the P4 serialises commands; long radio ops get
  longer timeouts (`SPI_TIMEOUT_WIFI_MS = 20 s`, default `1 s`).

### Handshake modes: IRQ vs POLL

The handshake is a physical-layer choice (`spi_bridge_mode_t`); the wire protocol
is identical either way. Both ends must be initialized in the **same** mode.

- **`SPI_BRIDGE_MODE_IRQ`** (default) - the C5 pulses the IRQ GPIO when a
  response/stream frame is armed; the P4 catches the rising edge. Needs the IRQ
  trace wired.
- **`SPI_BRIDGE_MODE_POLL`** - no IRQ line, so the P4 re-clocks the bus until the
  slave answers with a valid frame. Used on boards without an IRQ trace (the
  HighBoy V2 PCB has `GPIO_BRIDGE_IRQ_PIN == -1`, so `bridge_manager` initializes
  the master in POLL mode).

The integrated profile can recover a complete, unique, byte-aligned response
found later in the same fixed-size poll transfer for the existing Muse/startup
allowlist, Wi-Fi Quick Scan IDs `0x0151`–`0x0155`, and the existing normal AP
scan/status/data replies used by ESP SCAN. The command ID, response
type, bounded payload and CRC must all match. An observed Quick Scan START reply
at byte offset 11 is covered by host regression tests. Recovery never replays
a command, combines transfers or repairs truncated/corrupt data; ambiguous
candidates are rejected. This does not establish electrical link reliability.

```c
esp_err_t spi_bridge_master_init(void);                          // == IRQ mode
esp_err_t spi_bridge_master_init_mode(spi_bridge_mode_t mode);   // pick IRQ or POLL
```

---

## 5. Generic data pipe (pulling lists)

Operations that produce lists (scan results, etc.) don't push everything at
once. The C5 points the bridge at its result array via
`spi_bridge_provide_results(ptr, count, item_size)`, and the P4 pulls items with
`SPI_ID_SYSTEM_DATA` using special indices:

| Index | Meaning |
|-------|---------|
| `0xFFFF` | item count |
| `0..N-1` | one item |
| `0xEEEE` | live `spi_sniffer_stats_t` |
| `0xDDDD` | deauth counter |

This is also how the **Packet Monitor** works: it's a counter-only sniffer mode
that just polls the stats - it does not stream frames.

---

## 6. Streaming (live data, e.g. pcap)

Long-running ops that emit a continuous feed (WiFi/BLE sniffers, mesh phone
bridge) use a stream path. The C5 buffers records in a 64-deep ring; the P4
drains them by polling `SPI_ID_SYSTEM_STREAM`.

To keep throughput high, the transport **batches many records into one large
transfer** (`SPI_STREAM_FRAME_SIZE = 2048 B`) instead of one record per
round-trip:

```
STREAM frame payload (after the 7-byte header, type = STREAM):
  [u16 batch_len][record][record]...        record = [u16 op][u8 len][len bytes]
```

- `batch_len = 0` ⇒ no data pending ⇒ the P4 backs off and polls later.
- The P4 unpacks and dispatches **each record to its op's callback**, exactly as
  if it had arrived in its own frame - so session/`seq`/backpressure semantics
  stay **per record**.
- The command/response path is untouched (still `SPI_FRAME_SIZE`).

**Throughput:** the original one-record-per-frame + 1 ms IRQ pulse capped streams
at ~120 KB/s. Shortening the IRQ pulse (~3×) plus batching lifts the ceiling to
roughly ~1 MB/s at 10 MHz - enough for dense-AP / targeted capture. A saturated
data channel can still overrun it (physics on a 1-bit link), in which case
records are **dropped and counted** (capture is never blocked) - the right tool
there is a capture filter.

---

## 7. Session lifecycle (anti-zombie + backpressure)

Streaming/long-running ops are wrapped in a **session** so the C5 never keeps
running into the void if the P4 crashes or stops listening:

1. **Session ID** - the C5 returns a random 32-bit `session_id` on START; both
   sides track it, and stream records carry it so stale data is discarded.
2. **Heartbeat** - the P4 sends `SPI_ID_SESSION_HEARTBEAT` every **2 s** with its
   `last_acked_seq`. Passive RAW Wi-Fi observation opts into progress-driven ACKs
   every **100 ms** using the same packet; idle streams still use 2 s. A C5 watchdog
   (1 s tick) kills any session whose last
   heartbeat is older than **5 s** and emits `SPI_ID_SESSION_LOST`.
3. **Backpressure window** - each record carries `{session_id, seq}`. The C5
   refuses to emit when `seq - last_acked_seq >= SPI_SESSION_WINDOW (64)`,
   preventing overflow when the radio produces faster than the bridge drains.

| Direction | When | Packet |
|-----------|------|--------|
| P4→C5 | START | `op_id` + params |
| C5→P4 | START reply | status + `spi_session_resp_t { session_id }` |
| P4→C5 | every 2 s; observer progress every 100 ms | `SPI_ID_SESSION_HEARTBEAT` + `{ session_id, last_acked_seq }` |
| C5→P4 | data | batched STREAM frame (§6); each record = `op` + meta + payload |
| P4→C5 | STOP | `SPI_ID_SESSION_STOP` + `{ session_id }` |
| C5→P4 | watchdog kill | `SPI_ID_SESSION_LOST` + `{ session_id, cmd }` |

---

## Async scans (non-blocking)

A radio scan can take seconds. Rather than hold the per-command bridge mutex for
its whole duration, a scan is run **asynchronously**: fire the scan command (the
C5 starts it and returns immediately), then poll a lightweight status id until it
reports the scan finished. Results are fetched afterwards through the generic data
pipe as usual.

```c
esp_err_t spi_bridge_run_scan(spi_id_t scan_id, spi_id_t status_id,
                              const uint8_t *payload, uint8_t len);
```

Returns `ESP_OK` when the status id reports done, or `ESP_ERR_TIMEOUT` if it never
cleared. The status ids are `SPI_ID_WIFI_SCAN_STATUS` (`0x0150`) and
`SPI_ID_BT_SCAN_STATUS` (`0x027F`) - each responds `1` while its scan is running.

---

Session-manager initialization returns `esp_err_t`: mutex/watchdog creation
failures unwind partial state and prevent bridge startup. Kernel initialization
checks that result before enabling normal operation.

## C5 bridge memory

The task-context stream queue and compact AP scan snapshots live in PSRAM with
checked allocation before their workers start. They remain allocated until
reboot while the persistent bridge/result pipe can reference them. ISR stream
pushes are rejected. DMA buffers/descriptors and synchronization stay internal;
there is no bulk-allocation fallback to internal RAM. This preserves the C5 CI
RAM reserve after enabling the companion PM code.

## Companion power state

`SPI_ID_SYSTEM_POWER_STATE` (`0x004A`) accepts exactly two bytes:
`{state, SPI_POWER_REVISION}`. The P4 sends idle requests only after board
capability negotiation advertises `SPI_BOARD_CAP_SLEEP` (bit 4). The protocol
version remains v2; the existing transport and board revisions remain unchanged.

| State | Value | Behavior |
| --- | --- | --- |
| `SPI_POWER_ACTIVE` | 0 | Acknowledge; never start a radio. |
| `SPI_POWER_IDLE` | 1 | Park for up to 100 ms if all activity guards permit. |
| `SPI_POWER_SLEEP` | 2 | Display off: park for up to 1000 ms with the same guards. |

Busy operations return BUSY. Invalid sizes/revisions/states return INVALID_ARG;
unavailable sleep support returns UNSUPPORTED. Successful replies acknowledge a
permitted attempt, not a measured duration in sleep. Before suspending SPI, the
C5 completes its reply without publishing the next RX and rechecks its owners.
After a potentially successful request, the P4 uses retryable HELLO clocks on CS
to wake and confirm the peer before dispatching another application command.
Cached FETCH responses never repeat the sleep side effect. See
[power management](../power_manager/README.md) for wake sources and validation.

## 8. Firmware versioning & flashing

Two independent checks run at boot in `bridge_manager`, both **detection-only** -
the P4 never auto-flashes (the user updates explicitly with the `c5` console
command):

- **App version.** Query the C5's version (`SPI_ID_SYSTEM_VERSION`) and compare it
  against the P4's expected `FIRMWARE_VERSION` (generated from
  `common/metadata/version_info.txt`, currently **1.4.0**). A mismatch logs
  "update available"; a silent C5 marks the bridge down.
- **Wire-protocol version (SPI-2).** Read the C5's `SPI_ID_SYSTEM_PROTO_VERSION`
  (op `0x0D`) and compare it against `SPI_PROTOCOL_VERSION` (**2**). This catches a
  drifted `spi_protocol.h` that the per-frame CRC cannot (intact bytes, different
  meaning). A mismatch logs loudly and lights the error LED but keeps the bridge
  up. Bump `SPI_PROTOCOL_VERSION` in **both** copies of `spi_protocol.h` on any
  change to the contract (an id, a struct, or the header layout).

The integrated P4/C5 contract is numbered **v2**. This renumbers the previous
v8 identifier. Retained command IDs, payload structures and framing are unchanged;
the removed experimental app category `0x0F` stays reserved and has no handler.
Update both chips as a pair; a chip still running v8 will report a mismatch.
The number does not establish compatibility with older firmware also named v2.

### Update path

The everyday update is an **app OTA**: the C5 keeps running its app and receives a
new image into its inactive OTA slot. The image is **streamed from the SD card**
(`/sdcard/c5/TentacleOS_C5.bin`) - it is no longer embedded in the P4 binary for
this path. The OTA control plane (begin / status / per-chunk acks) always rides
this SPI bridge:

| Op | `spi_id_t` | Purpose |
|----|------------|---------|
| `SPI_ID_SYSTEM_OTA_BEGIN` | `0x0009` | begin OTA; payload `spi_ota_begin_t { size, transport }` |
| `SPI_ID_SYSTEM_OTA_STATUS` | `0x000A` | poll `spi_ota_status_t { state, bytes_written }` |
| `SPI_ID_SYSTEM_OTA_DATA` | `0x000B` | one firmware chunk (SPI transport) |

The image bytes travel over the transport chosen in `spi_ota_begin_t.transport`
(`spi_ota_transport_t`): `SPI_OTA_TRANSPORT_SPI` (as `OTA_DATA` chunks) or
`SPI_OTA_TRANSPORT_UART` (raw over UART). For a blank/bricked C5 that has no
running app, the P4 first sends `SPI_ID_SYSTEM_ENTER_DOWNLOAD` (op `0x08`) to boot
the C5 into ROM download mode, then reflashes over UART with `esp-serial-flasher`
using the **embedded** images (the fallback path):

| Image | C5 flash offset |
|-------|-----------------|
| bootloader | `0x2000` |
| partition table | `0x8000` |
| app | `0x10000` |

Full detail: [`../c5_flasher/README.md`](../c5_flasher/README.md) and
[`../bridge_manager/README.md`](../bridge_manager/README.md).

---

## 9. Key source files

**P4 (master)**
- `components/Service/spi_bridge/` - `spi_bridge.c` (send command, stream task),
  `spi_session.c` (session/heartbeat), `spi_protocol.h` (shared contract)
- `components/Drivers/spi_bridge_phy/` - SPI master PHY + IRQ edge ISR
- `components/Service/bridge_manager/` - bridge lifecycle, app + proto-version
  checks, C5 link monitor, OTA trigger
- `components/Service/c5_flasher/` - app OTA (SD image over SPI/UART) +
  `esp-serial-flasher` ROM fallback

**C5 (slave)**
- `components/Service/spi_bridge/` - `spi_bridge.c` (`bridge_task` routing +
  always-armed RX + stream batching), `wifi_dispatcher.c`, `bt_dispatcher.c`,
  `session_manager.c`, `spi_protocol.h`
- `components/Drivers/spi_slave/` - SPI slave driver (queued transactions)

`spi_protocol.h` is kept in sync between the two firmwares (the P4 copy is a
superset - it has port-scan commands the C5 doesn't implement).

---

## 10. Design constraints & limits

- **1-bit SPI** - dual/quad isn't wired, so the raw ceiling is the clock
  (~1.25 MB/s at 10 MHz). Higher clocks (20/40 MHz) are possible but limited by
  the SPI slave timing and trace integrity.
- **264 B / 2 KB frames must stay 4-byte aligned** for DMA.
- The two `spi_protocol.h` copies are maintained by hand - keep them in sync.
- Command `op` values currently reuse the legacy single-byte ids (e.g. WiFi ops
  start at `0x10`); renumbering to `0x01`-based per category is a safe cosmetic
  follow-up.

---

# P4

This component manages the high-speed communication link between the **ESP32-P4 (Main OS)** and the **ESP32-C5 (Radio Co-processor)**.

## Architecture
The P4 acts as the **SPI Master**. It is responsible for:
1. Generating the SCLK and managing the CS line.
2. Initiating all command transfers.
3. Handling the **IRQ (Handshake)** signal from the C5 to know when response data is ready (or re-clocking the bus in POLL mode on boards without an IRQ trace).
4. Managing the C5 lifecycle: reset/boot control, the app OTA (streamed from the SD image over the SPI bridge), and ROM serial-flash recovery over UART.

## Protocol Specification
Every packet follows a 7-byte fixed header (5 framing bytes + a 2-byte CRC-16):
- `Sync (0xAA)`: Packet synchronization.
- `Type`: `0x01` (Command), `0x02` (Response), `0x03` (Stream).
- `Category`: Subsystem selector (`spi_cat_t`: WiFi `0x01`, BT `0x02`, …). The C5
  routes a command to a dispatcher by this byte alone.
- `Op`: Operation within the category.
- `Length`: Size of the following payload (0-255 bytes; `SPI_MAX_PAYLOAD = 255`).
- `CRC`: CRC-16 over `[type,category,op,length]` + data (see §3, Frame-integrity CRC).

`Category` + `Op` together form the packed command identifier (`spi_id_t`),
built via `SPI_CMD(cat, op)`. Use `spi_header_cmd()` / `spi_header_set_cmd()` to
read/write the pair as a single 16-bit value.

## Command Reference

Every command's `spi_id_t` packs `Category` (high byte) and `Op` (low byte) via `SPI_CMD(cat, op)`. On the wire those are the 3rd and 4th header bytes; in code use the single 16-bit `SPI_ID_*` constant.

### System (`0x00`)

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_SYSTEM_PING` | `0x01` | `0x0001` |
| `SPI_ID_SYSTEM_STATUS` | `0x02` | `0x0002` |
| `SPI_ID_SYSTEM_REBOOT` | `0x03` | `0x0003` |
| `SPI_ID_SYSTEM_VERSION` | `0x04` | `0x0004` |
| `SPI_ID_SYSTEM_DATA` | `0x05` | `0x0005` |
| `SPI_ID_SYSTEM_STREAM` | `0x06` | `0x0006` |
| `SPI_ID_SYSTEM_LOG` | `0x07` | `0x0007` |
| `SPI_ID_SYSTEM_ENTER_DOWNLOAD` | `0x08` | `0x0008` |
| `SPI_ID_SYSTEM_OTA_BEGIN` | `0x09` | `0x0009` |
| `SPI_ID_SYSTEM_OTA_STATUS` | `0x0A` | `0x000A` |
| `SPI_ID_SYSTEM_OTA_DATA` | `0x0B` | `0x000B` |
| `SPI_ID_SYSTEM_INFO` | `0x0C` | `0x000C` |
| `SPI_ID_SYSTEM_PROTO_VERSION` | `0x0D` | `0x000D` |
| `SPI_ID_SYSTEM_POWER_STATE` | `0x4A` | `0x004A` |

`SPI_ID_SYSTEM_LOG` is a C5→P4 stream carrying log lines (`[level u8][utf-8]`) for
the companion's C5 console (see the host-link docs).

- `ENTER_DOWNLOAD` (`0x08`): P4→C5 - reboot into ROM serial-download mode for
  serial-flash recovery.
- `OTA_BEGIN` / `OTA_STATUS` / `OTA_DATA` (`0x09`-`0x0B`): P4→C5 app-OTA control
  plane (§8). BEGIN payload `spi_ota_begin_t { u32 size, u8 transport }`; STATUS
  response `spi_ota_status_t { u8 state, u32 bytes_written }`; DATA carries one
  firmware chunk on the SPI transport.
- `SYSTEM_INFO` (`0x0C`): P4→C5 - read chip identity (`spi_sys_info_t`:
  model / revision / MAC / free heap).
- `PROTO_VERSION` (`0x0D`): P4→C5 - read the C5's `SPI_PROTOCOL_VERSION` (u16).
  Checked at bridge init (§8).
- `POWER_STATE` (`0x4A`): P4→C5 - device power state (see Power management below).

System ops `0x40`-`0x49` (`FILE_*`, `SYSTEM_DEVICE_STATE`, `SYSTEM_CONSOLE_EXEC`,
`SYSTEM_GET_SETTINGS`, `SYSTEM_SET_SETTINGS`) are **P4-local host-link commands**:
they share the `spi_id_t` space so the companion app and P4 agree, but they are
handled on the P4 and **never travel over this SPI bridge**. They are documented
in [`../host_link/protocol.md`](../host_link/protocol.md).

### WiFi (`0x01`)

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_WIFI_SCAN` | `0x10` | `0x0110` |
| `SPI_ID_WIFI_SCAN_STATUS` | `0x50` | `0x0150` |
| `SPI_ID_WIFI_CONNECT` | `0x11` | `0x0111` |
| `SPI_ID_WIFI_DISCONNECT` | `0x12` | `0x0112` |
| `SPI_ID_WIFI_GET_STA_INFO` | `0x13` | `0x0113` |
| `SPI_ID_WIFI_SET_AP` | `0x14` | `0x0114` |
| `SPI_ID_WIFI_START` | `0x15` | `0x0115` |
| `SPI_ID_WIFI_STOP` | `0x16` | `0x0116` |
| `SPI_ID_WIFI_SAVE_AP_CONFIG` | `0x17` | `0x0117` |
| `SPI_ID_WIFI_SET_ENABLED` | `0x18` | `0x0118` |
| `SPI_ID_WIFI_SET_AP_PASSWORD` | `0x19` | `0x0119` |
| `SPI_ID_WIFI_SET_AP_MAX_CONN` | `0x1A` | `0x011A` |
| `SPI_ID_WIFI_SET_AP_IP` | `0x1B` | `0x011B` |
| `SPI_ID_WIFI_PROMISC_START` | `0x1C` | `0x011C` |
| `SPI_ID_WIFI_PROMISC_STOP` | `0x1D` | `0x011D` |
| `SPI_ID_WIFI_CH_HOP_START` | `0x1E` | `0x011E` |
| `SPI_ID_WIFI_CH_HOP_STOP` | `0x1F` | `0x011F` |
| `SPI_ID_WIFI_APP_SCAN_AP` | `0x20` | `0x0120` |
| `SPI_ID_WIFI_APP_SCAN_CLIENT` | `0x21` | `0x0121` |
| `SPI_ID_WIFI_APP_BEACON_SPAM` | `0x22` | `0x0122` |
| `SPI_ID_WIFI_APP_DEAUTHER` | `0x23` | `0x0123` |
| `SPI_ID_WIFI_APP_FLOOD` | `0x24` | `0x0124` |
| `SPI_ID_WIFI_APP_SNIFFER` | `0x25` | `0x0125` |
| `SPI_ID_WIFI_APP_EVIL_TWIN` | `0x26` | `0x0126` |
| `SPI_ID_WIFI_APP_DEAUTH_DET` | `0x27` | `0x0127` |
| `SPI_ID_WIFI_APP_PROBE_MON` | `0x28` | `0x0128` |
| `SPI_ID_WIFI_APP_SIGNAL_MON` | `0x29` | `0x0129` |
| `SPI_ID_WIFI_SNIFFER_SET_SNAPLEN` | `0x2B` | `0x012B` |
| `SPI_ID_WIFI_SNIFFER_SET_VERBOSE` | `0x2C` | `0x012C` |
| `SPI_ID_WIFI_SNIFFER_SAVE_FLASH` | `0x2D` | `0x012D` |
| `SPI_ID_WIFI_SNIFFER_SAVE_SD` | `0x2E` | `0x012E` |
| `SPI_ID_WIFI_SNIFFER_FREE_BUFFER` | `0x2F` | `0x012F` |
| `SPI_ID_WIFI_SNIFFER_STREAM_SD` | `0x30` | `0x0130` |
| `SPI_ID_WIFI_SNIFFER_CLEAR_PMKID` | `0x31` | `0x0131` |
| `SPI_ID_WIFI_SNIFFER_GET_PMKID_BSSID` | `0x32` | `0x0132` |
| `SPI_ID_WIFI_SNIFFER_CLEAR_HANDSHAKE` | `0x33` | `0x0133` |
| `SPI_ID_WIFI_SNIFFER_GET_HANDSHAKE_BSSID` | `0x34` | `0x0134` |
| `SPI_ID_WIFI_DEAUTH_STATUS` | `0x35` | `0x0135` |
| `SPI_ID_WIFI_DEAUTH_SEND_RAW` | `0x36` | `0x0136` |
| `SPI_ID_WIFI_ASSOC_REQUEST` | `0x37` | `0x0137` |
| `SPI_ID_WIFI_DEAUTH_SEND_FRAME` | `0x38` | `0x0138` |
| `SPI_ID_WIFI_DEAUTH_SEND_BROADCAST` | `0x39` | `0x0139` |
| `SPI_ID_WIFI_TARGET_SCAN_START` | `0x3A` | `0x013A` |
| `SPI_ID_WIFI_TARGET_SCAN_STATUS` | `0x3B` | `0x013B` |
| `SPI_ID_WIFI_TARGET_SAVE_FLASH` | `0x3C` | `0x013C` |
| `SPI_ID_WIFI_TARGET_SAVE_SD` | `0x3D` | `0x013D` |
| `SPI_ID_WIFI_TARGET_FREE` | `0x3E` | `0x013E` |
| `SPI_ID_WIFI_PROBE_SAVE_FLASH` | `0x3F` | `0x013F` |
| `SPI_ID_WIFI_PROBE_SAVE_SD` | `0x40` | `0x0140` |
| `SPI_ID_WIFI_EVIL_TWIN_TEMPLATE` | `0x41` | `0x0141` |
| `SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT` | `0x42` | `0x0142` |
| `SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION` | `0x43` | `0x0143` |
| `SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS` | `0x44` | `0x0144` |
| `SPI_ID_WIFI_CLIENT_SAVE_FLASH` | `0x45` | `0x0145` |
| `SPI_ID_WIFI_CLIENT_SAVE_SD` | `0x46` | `0x0146` |
| `SPI_ID_WIFI_AP_SAVE_FLASH` | `0x47` | `0x0147` |
| `SPI_ID_WIFI_AP_SAVE_SD` | `0x48` | `0x0148` |
| `SPI_ID_WIFI_HOST_PROBE_START` | `0x5C` | `0x015C` |
| `SPI_ID_WIFI_HOST_PROBE_STATUS` | `0x5D` | `0x015D` |
| `SPI_ID_WIFI_HOST_PROBE_BATCH_START` | `0x5E` | `0x015E` |
| `SPI_ID_WIFI_HOST_PROBE_BATCH_STATUS` | `0x5F` | `0x015F` |
| `SPI_ID_WIFI_UDP_SCAN_START` | `0x60` | `0x0160` |
| `SPI_ID_WIFI_UDP_SCAN_STATUS` | `0x61` | `0x0161` |
| `SPI_ID_WIFI_PORT_SCAN_TARGET_RANGE` | `0x49` | `0x0149` |
| `SPI_ID_WIFI_PORT_SCAN_TARGET_LIST` | `0x4A` | `0x014A` |
| `SPI_ID_WIFI_PORT_SCAN_NETWORK` | `0x4B` | `0x014B` |
| `SPI_ID_WIFI_PORT_SCAN_CIDR` | `0x4C` | `0x014C` |
| `SPI_ID_WIFI_PORT_SCAN_STOP` | `0x4D` | `0x014D` |
| `SPI_ID_WIFI_GET_MAC` | `0x4E` | `0x014E` |
| `SPI_ID_WIFI_GET_IP_INFO` | `0x4F` | `0x014F` |
| `SPI_ID_WIFI_GET_AP_CLIENT_COUNT` | `0x66` | `0x0166` |
| `SPI_ID_WIFI_GET_AP_CLIENTS` | `0x67` | `0x0167` |
| `SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN` | `0xA0` | `0x01A0` |
| `SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK` | `0xA1` | `0x01A1` |
| `SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR` | `0xA2` | `0x01A2` |

Port-scanner ICMP discovery uses HOST_PROBE_BATCH_START/STATUS on the C5 shared
radio worker. START takes `spi_wifi_host_probe_batch_req_t` (8 bytes: first IPv4
in network byte order, count 1–8, three zero reserved bytes). IPv4 overflow is
rejected. STATUS returns `spi_wifi_host_probe_batch_status_t` (12 bytes: 32-bit
error, first IPv4, 16-bit reachable mask, count and running bytes). Bit i maps to
first IPv4 + i. P4 checks the echoed range, idle state and mask bounds before
scanning ports. Each batch uses one socket and preserves per-address reply windows.
The original HOST_PROBE_START/STATUS operations retain their 16-byte IPv4 string
request and 8-byte error/running/reachable response for single-host callers.
While busy, overlapping scan starts are rejected before shared request mutation.
`SPI_ID_WIFI_SCAN_STATUS` observes runner completion;
`SPI_ID_WIFI_PORT_SCAN_STOP` cancels ICMP, TCP and UDP work. Both v2 header copies
reserve these IDs; update both applications to use batch discovery. See
[port scanner](../port_scanner/README.md) for timeout and cancellation semantics.


UDP_SCAN_START uses a 16-byte NUL-terminated IPv4, little-endian capacity/count,
and 1–32 little-endian nonzero ports. Exact length and capacity/count bounds are
validated before shared request mutation. UDP uses the same exclusive async runner;
wait for SCAN_STATUS idle, then UDP_SCAN_STATUS (8-byte packed uint32 error,
uint8 running, three reserved zero bytes) and SYSTEM_DATA for collected results.
The existing record layout carries protocol TCP=0/UDP=1 and status OPEN=0,
OPEN_FILTERED=1, FILTERED=2. Socket/allocation failures are explicit; partial results
remain readable. After socket cleanup, the C5 logs each collected UDP record at
INFO level with its IP, port, state and banner/reason; logging does not consume
probe reply windows. Both chips must be updated for these additive v2 operations.

### Bluetooth (`0x02`)

P4 uses a 10-second response budget for generic BLE init/start/stop/deinit,
scan start, application startup and HID lifecycle commands. Companion/mesh BLE
lifecycle commands share that budget; status polling retains the 1-second
default. These are response deadlines, not scan durations. Generic C5 teardown
bounds its wait for the SDK stop worker at 3 seconds plus 500 ms for host exit;
if incomplete, it returns an error and retains resources for a later retry.
INIT/START and application acquisition reject a competing active session or
async scan before attempting fault recovery. No wire layout or opcode changes
are involved. See [Bluetooth lifecycle](../bluetooth/README.md).

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_BT_SCAN` | `0x50` | `0x0250` |
| `SPI_ID_BT_SCAN_STATUS` | `0x7F` | `0x027F` |
| `SPI_ID_BT_CONNECT` | `0x51` | `0x0251` |
| `SPI_ID_BT_DISCONNECT` | `0x52` | `0x0252` |
| `SPI_ID_BT_GET_INFO` | `0x53` | `0x0253` |
| `SPI_ID_BT_INIT` | `0x54` | `0x0254` |
| `SPI_ID_BT_DEINIT` | `0x55` | `0x0255` |
| `SPI_ID_BT_START` | `0x56` | `0x0256` |
| `SPI_ID_BT_STOP` | `0x57` | `0x0257` |
| `SPI_ID_BT_SET_RANDOM_MAC` | `0x58` | `0x0258` |
| `SPI_ID_BT_START_ADV` | `0x59` | `0x0259` |
| `SPI_ID_BT_STOP_ADV` | `0x5A` | `0x025A` |
| `SPI_ID_BT_SET_MAX_POWER` | `0x5B` | `0x025B` |
| `SPI_ID_BT_TRACKER_START` | `0x5C` | `0x025C` |
| `SPI_ID_BT_TRACKER_STOP` | `0x5D` | `0x025D` |
| `SPI_ID_BT_GET_ADDR_TYPE` | `0x5E` | `0x025E` |
| `SPI_ID_BT_SAVE_ANNOUNCE_CFG` | `0x5F` | `0x025F` |
| `SPI_ID_BT_APP_SCANNER` | `0x60` | `0x0260` |
| `SPI_ID_BT_APP_SNIFFER` | `0x61` | `0x0261` |
| `SPI_ID_BT_APP_SPAM` | `0x62` | `0x0262` |
| `SPI_ID_BT_APP_FLOOD` | `0x63` | `0x0263` |
| `SPI_ID_BT_APP_SKIMMER` | `0x64` | `0x0264` |
| `SPI_ID_BT_APP_TRACKER` | `0x65` | `0x0265` |
| `SPI_ID_BT_APP_GATT_EXP` | `0x66` | `0x0266` |
| `SPI_ID_BT_SPAM_LIST_LOAD` | `0x68` | `0x0268` |
| `SPI_ID_BT_SPAM_LIST_BEGIN` | `0x69` | `0x0269` |
| `SPI_ID_BT_SPAM_LIST_ITEM` | `0x6A` | `0x026A` |
| `SPI_ID_BT_SPAM_LIST_COMMIT` | `0x6B` | `0x026B` |
| `SPI_ID_BT_SCREEN_INIT` | `0x6C` | `0x026C` |
| `SPI_ID_BT_SCREEN_DEINIT` | `0x6D` | `0x026D` |
| `SPI_ID_BT_SCREEN_IS_ACTIVE` | `0x6E` | `0x026E` |
| `SPI_ID_BT_SCREEN_SEND_PARTIAL` | `0x6F` | `0x026F` |
| `SPI_ID_BT_L2CAP_STATUS` | `0x70` | `0x0270` |
| `SPI_ID_BT_HID_INIT` | `0x71` | `0x0271` |
| `SPI_ID_BT_HID_DEINIT` | `0x72` | `0x0272` |
| `SPI_ID_BT_HID_IS_CONNECTED` | `0x73` | `0x0273` |
| `SPI_ID_BT_HID_SEND_KEY` | `0x74` | `0x0274` |

### LoRa (`0x03`)

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_LORA_RX` | `0x80` | `0x0380` |
| `SPI_ID_LORA_TX` | `0x81` | `0x0381` |

### Meshtastic (`0x04`)

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_MESH_BLE_INIT` | `0x90` | `0x0490` |
| `SPI_ID_MESH_BLE_STOP` | `0x91` | `0x0491` |
| `SPI_ID_MESH_WIFI_INIT` | `0x92` | `0x0492` |
| `SPI_ID_MESH_WIFI_STOP` | `0x93` | `0x0493` |
| `SPI_ID_MESH_FROMRADIO_PUSH` | `0x94` | `0x0494` |
| `SPI_ID_MESH_LOG_PUSH` | `0x95` | `0x0495` |
| `SPI_ID_MESH_STATUS` | `0x96` | `0x0496` |
| `SPI_ID_MESH_TORADIO_STREAM` | `0x97` | `0x0497` |

### MeshCore (`0x05`)

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_MCORE_BLE_INIT` | `0x98` | `0x0598` |
| `SPI_ID_MCORE_BLE_STOP` | `0x99` | `0x0599` |
| `SPI_ID_MCORE_TX_PUSH` | `0x9A` | `0x059A` |
| `SPI_ID_MCORE_RX_STREAM` | `0x9B` | `0x059B` |
| `SPI_ID_MCORE_STATUS` | `0x9C` | `0x059C` |

### Host Link (`0x06`)

Companion BLE relay (the C5 owns the radio; the P4 owns crypto). The C5 routes
this category to `bt_dispatcher`. See [`../host_link/`](../host_link/README.md).

| Command | Op | `spi_id_t` | Direction |
|---------|----|------------|-----------|
| `SPI_ID_HOST_BLE_INIT` | `0xA0` | `0x06A0` | P4→C5 cmd: start GATT + advertise |
| `SPI_ID_HOST_BLE_STOP` | `0xA1` | `0x06A1` | P4→C5 cmd: stop GATT |
| `SPI_ID_HOST_TX` | `0xA2` | `0x06A2` | P4→C5 push: device→app (BLE notify) |
| `SPI_ID_HOST_RX` | `0xA3` | `0x06A3` | C5→P4 stream: app→device (BLE write) |
| `SPI_ID_HOST_STATUS` | `0xA4` | `0x06A4` | P4→C5 cmd: poll BLE connection state |

### Screen (`0x07`)

P4-native screen sharing over the USB host link. These are **handled locally on
the P4 and never relayed to the C5**; they share the `spi_id_t` space so the
companion app and P4 agree on the ids. `START`/`STOP`/`KEY` are app→device
commands; `FRAME` is a device→app STREAM.

| Command | Op | `spi_id_t` | Direction |
|---------|----|------------|-----------|
| `SPI_ID_SCREEN_START` | `0x01` | `0x0701` | app→device: start streaming the live screen |
| `SPI_ID_SCREEN_STOP` | `0x02` | `0x0702` | app→device: stop streaming |
| `SPI_ID_SCREEN_KEY` | `0x03` | `0x0703` | app→device: inject a key (`spi_screen_key_t`) |
| `SPI_ID_SCREEN_FRAME` | `0x04` | `0x0704` | device→app STREAM: RGB565 row-strip |

- `spi_screen_key_t`: `UP` (0), `DOWN` (1), `LEFT` (2), `RIGHT` (3), `OK` (4),
  `BACK` (5) - mapped to the LVGL keypad.
- `SPI_ID_SCREEN_FRAME` payload starts with `spi_screen_strip_t { u16 y, u16 rows,
  u16 width }`, followed by `rows * width` little-endian RGB565 pixels. The screen
  is streamed as horizontal row-strips; `y == 0` marks the first strip of a new
  frame.

### Session (`0xFF`)

The Web Companion retains its exclusive Wi-Fi AP resource while its current-channel
packet monitor runs. Host Link passes that exact live resource handle to the scoped
`spi_session_start_ap_monitor` entry point: only SNIFFER with the five-byte
preserve-channel request (channel zero, dual-band selector, preserve flag one)
is accepted. The handle is checked before and after START; a lost grant causes a
STOP of the just-created C5 session. This borrowed session never releases the AP
grant on stop, failure or loss. Web teardown retires Host Link operations before
releasing its grant, and the getter stops publishing it during teardown. Normal
BLE/USB/native sessions and every other Wi-Fi operation still acquire their own
exclusive resource; channel-changing scans/attack sessions cannot use this path.
The native SD capture service uses the same scoped loan through
`wifi_sniffer_start_current_channel_with_lease`; the Wi-Fi application layer
accepts an explicit handle and does not depend on Host Link. BLE/USB/native
callers without an AP loan retain the ordinary exclusive acquisition path.
Host tests cover ownership-preserving STOP, invalid parameters/old handles,
failed START, lease invalidation during START and dispatch isolation.

The passive BLE monitor opts into checked cleanup. Failed controller cancellation
keeps its C5 session reserved, suppresses new stream packets and is retried by
the watchdog. Its cleanup callback executes outside the session mutex. P4 STOP
retains the local lease until an acknowledged stop or explicit NOT_FOUND; it
returns busy on pending cleanup and rejects new starts. Other session types
retain their existing legacy kill callbacks. Those callbacks also run outside
the session mutex, with the stopping session reserved until cleanup returns.
This lets a Wi-Fi receive callback finish its session emission while radio
shutdown waits for it; holding the mutex across shutdown can deadlock both
tasks and prevent every subsequent SPI command. Concurrent starts/stops cannot
replace or clear the reserved session. The checked/legacy teardown host test
exercises unlocked callbacks, reentrant queries, rejected replacement and
final ownership release. A pthread fixture also runs the production close and
emission functions through 100 concurrent shutdown/RX rounds with ASan/UBSan.
Legacy callbacks still cannot report cleanup errors;
this change does not give them the checked callback's retry contract.

| Command | Op | `spi_id_t` |
|---------|----|------------|
| `SPI_ID_SESSION_HEARTBEAT` | `0xF0` | `0xFFF0` |
| `SPI_ID_SESSION_LOST` | `0xF1` | `0xFFF1` |
| `SPI_ID_SESSION_STOP` | `0xF2` | `0xFFF2` |

## Frame Example

The 7-byte header maps directly to `spi_header_t` (`cc cc` below is the little-
endian CRC-16, computed over `[type,category,op,length]` + data - see §3):

```c
typedef struct __attribute__((packed)) {
  uint8_t sync;     // 0xAA
  uint8_t type;     // spi_type_t: CMD 0x01 / RESP 0x02 / STREAM 0x03
  uint8_t category; // spi_cat_t
  uint8_t op;       // operation within the category
  uint8_t length;   // payload bytes that follow (0-255)
  uint16_t crc;     // CRC-16 over [type,category,op,length] + data
} spi_header_t;
```

**Example - WiFi scan** (`SPI_ID_WIFI_SCAN` = `SPI_CMD(SPI_CAT_WIFI, 0x10)` = `0x0110`), no payload:

```
P4 -> C5  (command)
  AA 01 01 10 00 cc cc
  ^  ^  ^  ^  ^  ^--^
  |  |  |  |  |    +-- crc      = CRC-16 (little-endian)
  |  |  |  |  +------- length   = 0
  |  |  |  +---------- op       = 0x10
  |  |  +------------- category = 0x01 (WiFi)
  |  +---------------- type     = 0x01 (CMD)
  +------------------- sync     = 0xAA

C5 -> P4  (response, after the handshake) - payload byte 0 is the status
  AA 02 01 10 01 cc cc 00
  ^  ^  ^  ^  ^  ^--^  ^
  |  |  |  |  |   |    +-- status   = 0x00 (SPI_STATUS_OK)  [payload byte 0]
  |  |  |  |  |   +------- crc      = CRC-16 (little-endian)
  |  |  |  |  +---------- length    = 1
  |  |  |  +------------- op        = 0x10
  |  |  +---------------- category  = 0x01
  |  +------------------- type      = 0x02 (RESP)
  +---------------------- sync      = 0xAA
```

Scan results are then pulled item-by-item through the **Generic Data Pipe** (`SPI_ID_SYSTEM_DATA`) described below.

## Generic Data Pipe
To keep the bridge simple, we use a "Dumb Pipe" approach for large data sets (like Scan results):
1. **Pull Count**: Call `SPI_ID_SYSTEM_DATA` with index `0xFFFF`.
2. **Pull Item**: Call `SPI_ID_SYSTEM_DATA` with index `0 to N`.
3. **Real-time Stats**: Call `SPI_ID_SYSTEM_DATA` with index `0xEEEE` to get a `sniffer_stats_t` structure. The
   packed `spi_sniffer_stats_t` tail includes two `uint16_t` lab capture counters
   (attempted TX calls and failed calls), followed by `uint8_t` remaining hold
   seconds and last per-AP attempt number. This six-byte extension is identical
   on P4/C5 and fits the existing payload limit. Use matching applications; TX
   acceptance does not establish reconnection or handshake completion.

## Stream Transport (batched)

Long-running ops (sniffers, mesh bridge) emit a continuous stream of records.
The P4 drains them by polling `SPI_ID_SYSTEM_STREAM`. To keep throughput high,
the transport **batches many records into one transfer** instead of one record
per round-trip:

- The C5 buffers records in a ring (depth `SPI_STREAM_QUEUE_LEN = 128`). On a
  `SPI_ID_SYSTEM_STREAM` poll it packs as many as fit into a single large frame
  of `SPI_STREAM_FRAME_SIZE` (2048 B) and the P4 always clocks that fixed size.
- Stream frame layout (after the 7-byte header, `type = STREAM`):
  `[u16 batch_len]` then `batch_len` bytes of records, each
  `[u16 op][u8 len][len bytes]`. `batch_len = 0` means "no data" → the P4 backs
  off and polls again later.
- The P4 unpacks and dispatches **each record to its `op`'s stream callback**,
  exactly as if it had arrived in its own frame - so session/`seq`/backpressure
  semantics stay **per record** (see Session Lifecycle). The command/response
  path is unaffected and still uses `SPI_FRAME_SIZE`.

Two related tunables: the C5 signals readiness with a short rising-edge IRQ
pulse (~10 µs - the P4 catches it via a GPIO edge interrupt, so no held level
or millisecond delay is needed), and bursts are absorbed by the 64-deep ring;
when it overflows, records are dropped and counted (never block capture).

### Stream Example (WiFi sniffer)

**Producer - C5** (each captured 802.11 frame becomes one record; the session
layer adds the `{session_id, seq}` meta and applies backpressure):
```c
spi_wifi_sniffer_frame_t f = { .rssi = -42, .channel = 6, .len = n, /* data */ };
session_manager_try_emit(session_id, (const uint8_t *)&f, 3 + n);
```

**On the wire** - the P4 polls `SYSTEM_STREAM` and the C5 returns one 2 KB frame
batching the queued records:
```
P4 -> C5:  AA 01 00 06 00              poll: SYSTEM_STREAM (cat 0x00, op 0x06)
C5 -> P4:  AA 03 00 00 00 | <payload, padded to 2048 B>
           ^ header, type=STREAM (cat/op/length unused for the batch)
  payload:
    20 00                              batch_len = 0x0020 (32 bytes of records)
    ── record 1 ───────────────────────
    25 01                              op = 0x0125 (SPI_ID_WIFI_APP_SNIFFER)
    0D                                 rec_len = 13
    34 12 00 00  01 00 00 00           spi_stream_meta_t { session_id=0x1234, seq=1 }
    D6 06 02 AA BB                     frame: rssi=-42, ch=6, len=2, data=AA BB
    ── record 2 (same op, seq=2) ──────
    25 01 0D  34 12 00 00 02 00 00 00  D6 06 02 CC DD
    ── remaining bytes up to 2048 = padding, ignored (batch_len bounds it) ──
```

**Consumer - P4** (each record is dispatched to the op's callback; the meta is
stripped by the session layer, so the consumer sees only the frame):
```c
// registered via spi_session_start(SPI_ID_WIFI_APP_SNIFFER, …, on_stream, …)
static void on_stream(const uint8_t *payload, uint8_t len) {
    const spi_wifi_sniffer_frame_t *f = (const void *)payload; // one captured frame
    storage_stream_write(pcap, f->data, f->len);
}
```
See `wifi_sniffer.c` (both firmwares) for the full reference implementation.

## Adding a New Command
To add a new feature (e.g., "GPS Get Location"):

1. **Protocol**: Add `SPI_ID_GPS_GET` to `spi_protocol.h`.
2. **C5 Dispatcher**:
   - Open `wifi_dispatcher.c` (or a new `gps_dispatcher.c`).
   - Add the case for `SPI_ID_GPS_GET`.
   - Call the actual hardware driver.
   - If it returns a list, call `spi_bridge_provide_results(pointer, count, size)`.
3. **P4 Wrapper**:
   - Create a wrapper in `Applications` or `Service`.
   - Use `spi_bridge_send_command(SPI_ID_GPS_GET, ...)` to trigger the action.
   - Use the generic `SPI_ID_SYSTEM_DATA` to pull results if necessary.

## Session Lifecycle (Long-Running Operations)

For operations that run for an extended period (sniffers, monitors, attacks
that emit a stream of events), the basic request-response model is unsafe:
if the master dies or stops listening, the slave keeps running indefinitely
and sends data into the void. The session protocol fixes this with three
mechanisms working together:

### 1. Session ID
Every long-running operation is tagged with a 32-bit `session_id` chosen
randomly by the C5 when the operation starts. Both sides track the active
session; stream packets carry the id so stale data can be discarded after
a restart.

### 2. Heartbeat (anti-zombie)
The P4 sends `SPI_ID_SESSION_HEARTBEAT { session_id, last_acked_seq }`
every **2 seconds** while a session is active. Passive RAW Wi-Fi observation
opts into a **100 ms** worker check and acknowledges newly received stream
sequences without waiting for the keepalive. Idle periods and retries after a
failed ACK retain the two-second cadence. Other Wi-Fi capture and BLE operations
retain the default cadence. The C5 has a watchdog task
that runs every second and kills any session whose last heartbeat is older
than **5 seconds**. When killed, the C5 emits `SPI_ID_SESSION_LOST` as a
stream so the master can react (e.g., restart, show error UI).

If the master detects 3 consecutive heartbeat failures, it assumes the
session is gone and fires its local `on_lost` callback.

### 3. Backpressure window
Stream packets carry `{ session_id, seq }`. The master accumulates
`last_acked_seq` and reports it via heartbeat. The C5 refuses to emit if
`seq - last_acked_seq >= SPI_SESSION_WINDOW (64)` - protects against
buffer overflow when the slave produces faster than the master drains.
Drops are counted and logged.

The observer's faster ACKs release this 64-record window more often; they do not
change its size or prevent drops when radio traffic exceeds SPI capacity. A RAW
frame can occupy multiple records. ACK RPCs run in the session worker, never in
the stream callback. Fast-ACK sessions discard duplicate and older records before
delivery. True 32-bit sequence wrap explicitly ends the local session and requires
a new start, because the existing C5 ACK comparison cannot advance across wrap.
FreeRTOS clock wrapping is supported independently. No wire shape or C5 change is
required.

### Wire shapes

| Direction | When | Packet |
|-----------|------|--------|
| P4 → C5 | START | `op_id` + op-specific params |
| C5 → P4 | START reply | status byte + `spi_session_resp_t { session_id }` |
| P4 → C5 | every 2s; observer progress every 100ms | `SPI_ID_SESSION_HEARTBEAT` + `spi_heartbeat_req_t` |
| C5 → P4 | heartbeat reply | status + `spi_heartbeat_resp_t { alive }` |
| C5 → P4 | data | batched STREAM frame (see "Stream Transport"); each record = `op` + `spi_stream_meta_t { session_id, seq }` + payload |
| P4 → C5 | STOP | `SPI_ID_SESSION_STOP` + `spi_session_stop_req_t { session_id }` |
| C5 → P4 | watchdog kill | `SPI_ID_SESSION_LOST` STREAM + `spi_session_lost_t { session_id, cmd }` |

### Master API

```c
// Start a long-running operation. Spawns heartbeat task internally.
uint32_t spi_session_start(spi_id_t op_id,
                           const uint8_t *params, uint8_t params_len,
                           spi_session_stream_cb_t on_stream,  // peeled meta
                           spi_session_lost_cb_t on_lost);

// Owned Wi-Fi sniffer stream only: 50..2000 ms, or 0 to restore default.
esp_err_t spi_session_set_ack_interval(uint32_t session_id, uint32_t interval_ms);

// Clean teardown. Kills heartbeat, sends STOP.
esp_err_t spi_session_stop(uint32_t session_id);
```

Returns `SPI_SESSION_INVALID_ID` (0) on START failure. The `on_stream`
callback receives the **operation payload only** - the meta header is
stripped and ack tracking is invisible to the consumer.

### Slave API (C5)

```c
// Open a session for the op_id. Closes any prior session first.
uint32_t session_manager_start(spi_id_t op_id, session_kill_cb_t kill_cb);

// Emit a stream packet (prefixes meta, applies backpressure).
esp_err_t session_manager_try_emit(uint32_t session_id,
                                   const uint8_t *data, uint8_t len);
```

The op implementation stores the returned `session_id` and uses it for
every emit. The `kill_cb` is invoked by the watchdog if heartbeats stop -
the op should call its own `_stop()` from there.

### Migrating a New Operation (recipe)

There are two patterns depending on whether the op emits streams. Both
are used in the codebase - see `wifi_sniffer` (streaming) and
`wifi_deauther` (non-streaming) as references.

#### Pattern A - Non-streaming op (deauther, flood, evil_twin, …)

The op runs in background but does NOT emit packets to the master. The
master polls for results via `SPI_ID_SYSTEM_DATA` if it needs data.

**C5 side (only the dispatcher changes - op .c/.h untouched):**
```c
// In wifi_dispatcher.c (or bt_dispatcher.c):
static void killed_my_op(spi_id_t id) { (void)id; my_op_stop(); }

case SPI_ID_MY_OP:
    if (!my_op_start(...)) return SPI_STATUS_ERROR;
    return open_session(SPI_ID_MY_OP, killed_my_op,
                        out_resp_payload, out_resp_len, my_op_stop);
```

**P4 side (wrapper):**
```c
static uint32_t s_session_id = SPI_SESSION_INVALID_ID;

bool my_op_start(...) {
    s_session_id = spi_session_start(SPI_ID_MY_OP, params, len, NULL, NULL);
    return s_session_id != SPI_SESSION_INVALID_ID;
}

void my_op_stop(void) {
    if (s_session_id != SPI_SESSION_INVALID_ID) {
        spi_session_stop(s_session_id);
        s_session_id = SPI_SESSION_INVALID_ID;
    }
}
```

#### Pattern B - Streaming op (sniffer, ble_sniffer, …)

The op emits a continuous stream of packets to the master.

**C5 side:**
1. Add `static uint32_t s_session_id = SPI_SESSION_INVALID_ID;` to the
   op's `.c`.
2. Add public `_bind_session(uint32_t)` setter and
   `_session_killed(spi_id_t)` kill callback (the latter calls `_stop()`).
3. Replace `spi_bridge_stream_push(SPI_ID_OP, data, len)` with
   `session_manager_try_emit(s_session_id, data, len)`.
4. In the dispatcher, replace the START handler with: call
   `op_start(...)`, then `session_manager_start(SPI_ID_OP, op_session_killed)`,
   then `op_bind_session(sid)`, then return
   `spi_session_resp_t { sid }` as response payload.

**P4 side:**
1. Replace `spi_bridge_send_command(SPI_ID_OP, …)` +
   `spi_bridge_register_stream_cb(SPI_ID_OP, raw_cb)` with a single
   `spi_session_start(SPI_ID_OP, params, …, on_stream, on_lost)`.
2. Store the returned `session_id`.
3. Change STOP to `spi_session_stop(session_id)`.
4. The `on_stream` callback signature is
   `void(const uint8_t *payload, uint8_t len)` - the meta header is
   already stripped.

### Tunables
Defined in `session_manager.c` (slave) and `spi_session.c` (master):
- `SESSION_TIMEOUT_MS` = 5000 - slave watchdog timeout
- `WATCHDOG_PERIOD_MS` = 1000 - slave watchdog tick
- `HEARTBEAT_INTERVAL_MS` = 2000 - master idle/default ping and failed-ACK retry period
- `ACK_INTERVAL_MIN_MS` = 50 - lower bound for opt-in progress ACK checks
- `WIFI_SNIFFER_OBSERVER_ACK_MS` = 100 - passive RAW observer progress ACK check
- `HEARTBEAT_FAIL_LIMIT` = 3 - master fails before declaring lost
- `SPI_SESSION_WINDOW` = 64 - backpressure window (in `spi_protocol.h`)

Host validation: `python3 tools/spi_transport/test_session_ack.py` runs the
production worker against a simulated clock and C5 window under UBSan/bounds.
It covers window release, sequence gaps/duplicates, idle and retry cadence,
clock and sequence wrap, opt-in isolation, stop and session replacement. This is
not a measurement of RF throughput or hardware timing.

### Migrated operations

All long-running ops now use the session lifecycle. Each one:
- Returns `spi_session_resp_t { session_id }` on START.
- Has a kill_cb registered with the session manager that calls its `_stop()`.
- Is closed by the master via `SPI_ID_SESSION_STOP { session_id }` (sent
  internally by `spi_session_stop`).
- Is auto-killed by the C5 watchdog if the master stops sending heartbeats
  for 5s (master crash, screen freeze, etc.).

| Op | C5 module | P4 wrapper | Streams? |
|----|-----------|-----------|----------|
| `WIFI_APP_SNIFFER` | wifi_sniffer.c | wifi_sniffer.c | ✓ stream |
| `BT_APP_SNIFFER` | ble_sniffer.c | bluetooth_service.c | ✓ stream |
| `WIFI_APP_DEAUTHER` | wifi_deauther.c | wifi_deauther.c | - |
| `WIFI_APP_FLOOD` | wifi_flood.c | wifi_flood.c | - |
| `WIFI_APP_EVIL_TWIN` | evil_twin.c | evil_twin.c | - |
| `WIFI_APP_BEACON_SPAM` | beacon_spam.c | beacon_spam.c | - |
| `WIFI_APP_DEAUTH_DET` | deauther_detector.c | deauther_detector.c | - |
| `WIFI_APP_PROBE_MON` | probe_monitor.c | probe_monitor.c | - |
| `WIFI_APP_SIGNAL_MON` | signal_monitor.c | signal_monitor.c | - |
| `BT_APP_FLOOD` | ble_connect_flood.c | ble_connect_flood.c | - |
| `BT_APP_SKIMMER` | skimmer_detector.c | skimmer_detector.c | - |
| `BT_APP_TRACKER` | tracker_detector.c | tracker_detector.c | - |
| `BT_APP_SPAM` | (handler pending) | canned_spam.c | - |
| `BT_APP_FLOOD` (L2CAP variant) | ble_connect_flood.c | ble_l2cap_flood.c | - |

The legacy `SPI_ID_WIFI_APP_ATTACK_STOP` and `SPI_ID_BT_APP_STOP` shotgun
commands have been removed entirely. Every op now stops via its own
session via `SPI_ID_SESSION_STOP { session_id }`.

## Hardware Hookup
| Signal | P4 Pin | C5 Pin |
|--------|--------|--------|
| SCLK   | 20     | 6      |
| MOSI   | 21     | 7      |
| MISO   | 22     | 2      |
| CS     | 23     | 10     |
| IRQ    | 2      | 3      |
| RESET  | 48     | EN     |
| BOOT   | 33     | IO0    |
| UART TX| 46     | RX     |
| UART RX| 47     | TX     |

---

# C5

This component transforms the **ESP32-C5** into a high-performance radio co-processor for the ESP32-P4.

## How it Works
The C5 runs a background task (`spi_bridge_task`) that stays in a blocked state waiting for the P4 to send SPI bytes. 

1. **Reception**: When bytes arrive, the task validates the `0xAA` sync byte and
   the frame CRC-16 (`spi_frame_valid`), dropping any corrupted frame.
2. **Routing**: It switches on the `Category` byte and routes the payload to the appropriate **Dispatcher** (WiFi or Bluetooth); the `Op` byte selects the operation within that dispatcher.
3. **Execution**: The Dispatcher executes the radio command (e.g., starts a scan).
4. **Notification**: Once the command is done (or results are ready), the C5 raises the **IRQ (Handshake)** pin.
5. **Response**: The P4 sees the IRQ, sends a dummy SPI clock, and the C5 "pushes" the response packet back.

## Memory Mapping (Zero-Copy Results)
The C5 uses a `current_data_source` pointer system. Instead of copying large scan lists into a bridge buffer, the Dispatcher simply points the bridge to the existing result array in memory:
```c
spi_bridge_provide_results(wifi_records, count, sizeof(wifi_ap_record_t));
```
The bridge then serves these items one by one when the P4 asks for them via the generic `SPI_ID_SYSTEM_DATA` command.

## Key Files
- `spi_bridge.c`: Main task and generic data provider logic.
- `wifi_dispatcher.c`: Logic to translate SPI IDs to WiFi driver calls.
- `bt_dispatcher.c`: Logic to translate SPI IDs to NimBLE/BT calls.
- `spi_slave_driver.c`: Low-level peripheral configuration.
- `session_manager.c`: Session lifecycle for long-running operations
  (heartbeat watchdog + backpressure). See "Session Lifecycle" below.

## Command Categories
The `Category` header byte (`spi_cat_t`) selects the subsystem; the `Op` byte
selects the operation within it. Together they pack into `spi_id_t` via
`SPI_CMD(cat, op)`.
- `0x00`: System/Bridge management (ping, status, version, data, stream, log).
- `0x01`: WiFi operations.
- `0x02`: Bluetooth operations.
- `0x03`: LoRa operations.
- `0x04`: Meshtastic phone bridge.
- `0x05`: MeshCore phone bridge.
- `0x06`: Companion host-link BLE relay (routed to `bt_dispatcher`).
- `0xFF`: Session lifecycle (heartbeat, lost, stop).

`SPI_ID_SYSTEM_LOG` (`0x0007`) is a C5→P4 stream that forwards this chip's log
lines to the companion's C5 console.

## Session Lifecycle (Long-Running Operations)

For full design and migration recipe, see the
[P4 "Session Lifecycle" section](#session-lifecycle-long-running-operations).
The two sides share `spi_protocol.h` so the wire format is identical.

### Slave responsibilities (this side)

The `session_manager` runs a background watchdog that auto-kills sessions
when the master stops sending heartbeats (5s timeout). Each long-running
operation must:

1. Call `session_manager_start(op_id, kill_cb)` from its dispatcher case
   to obtain a `session_id`. The dispatcher returns this id to the master
   inside an `spi_session_resp_t` response payload.
2. Provide a `kill_cb(spi_id_t)` that calls the op's `_stop()` - invoked
   by the watchdog when the master goes quiet, and also when the master
   sends `SPI_ID_SESSION_STOP`.
3. **Streaming ops only**: store the id in the op (e.g. via a
   `_bind_session(uint32_t)` setter) and emit packets via
   `session_manager_try_emit(s_session_id, data, len)` instead of raw
   `spi_bridge_stream_push` - this prefixes meta and applies backpressure.

For non-streaming ops (deauther, flood, evil_twin, beacon_spam, etc.),
the `kill_cb` lives in the dispatcher itself - the op's `.c` file does
not need to know about sessions at all.

References:
- Streaming pattern: `wifi_sniffer.c`, `ble_sniffer.c`.
- Non-streaming pattern: see the `killed_*` static functions plus the
  `open_session()` / `bt_open_session()` helpers in the dispatchers.

## Meshtastic MQTT category

Category `0x14` carries the [bounded MQTT bridge](../mqtt/README.md) between P4
and C5, including configuration, status, fragmented packets and explicit RX ACK.
Both hand-maintained headers retain version 8. The C5 owns the MQTT/TLS client;
the P4 owns Meshtastic decoding and chat delivery. Muse category `0x11` is unchanged.


## Stream teardown barrier

P4 callback registry publication/lookups/removal now share a critical section.
After unregistering a callback, `spi_bridge_stream_barrier(timeout_ms)` waits
until the persistent stream worker reaches its next loop boundary. A callback
already fetched before removal therefore finishes before native mesh state is
reset. The barrier refuses self-wait on the stream worker and reports timeout
without claiming quiescence. MeshCore/Meshtastic stop retain ownership when the
barrier or C5 transport stop fails. This changes no protocol-v8 wire fields.

The C5 `arm_diag` counters are logged at debug level. They report CS observations
after hardware setup, not confirmed transfer failures. Invalid transfer lengths
and transport failures retain their warning/error diagnostics.

## V2.03 remote controls

The negotiated [board control service](../board_control/README.md) owns remote
amplifier enable, haptic reset and USB `/OE`, with explicit capability checks,
state reconciliation and a C5 safe-state lease. Driver consumer integration
continues in the subsequent migration stages.

The V2.03 board-control extension now negotiates revision 2: STATE input bit 1
reports the latched haptic INTN event. See [AW8623](../aw8623/README.md).

## V2.03 physical recovery

The [P4 supervisor](../bridge_manager/README.md) now coordinates bounded external
C5 reset with transport exclusion, CS readback and callback draining. Recovery
creates a fresh transport session and link generation; old session starts and
stream batches are discarded. Three consecutive failed PINGs retire the session
after drain. Two additional failed probes and a fresh drain are required before
the supervisor can reset a peer that might still be booting. After physical
reset, only protocol checks that time out receive up to two boot retries.
The supervisor keeps the same mode, clock, polling, CRC,
FETCH size and DMA ownership. OTA/programming/shutdown guards and the P4-lifetime
reset budget are described in the supervisor documentation.

## Radio configuration synchronization

P4 boot applies the loaded Wi-Fi and BLE announcement preferences directly.
Background sync skips these two entries; explicit pushes serialize the current
P4 settings instead of factory assets. The wire structs/opcodes are unchanged.
Wi-Fi config payload strings are terminated locally on C5 before validation.
See [connection settings](../connection_settings/README.md#persistence-and-boot).

## C5 configuration staging memory

The serialized config-cache receiver allocates its 4097-byte staging buffer in
PSRAM on the first BEGIN and reuses it thereafter. Allocation failure returns
`ESP_ERR_NO_MEM` without accepting a transaction; a subsequent BEGIN can retry.
There is no internal-RAM fallback. Bounds, text termination and credential
zeroization on completion/rejection are retained. This recovers approximately
4 KiB of static internal RAM without lowering the CI headroom floor or changing
DMA buffers, task stacks or `sdkconfig.defaults`.

## P4 SPI allocation-failure cleanup override

`tools/cmake/highboy_spi.cmake` generates an ESP-IDF v6.1 `esp_driver_spi`
override under `build/components/Drivers/esp_driver_spi`. The upstream component
and its Apache-2.0 notices are copied from the installed SDK; the SDK is not
modified. The original `src/gpspi/spi_master.c` SHA-256 is pinned in that CMake
file and configuration fails if it changes.

The qualified SDK revision is `fff9895c82d744c7237be8847347bdd1b07c6643`.

The sole source patch checks for a non-null temporary RX buffer before copying
it back in `uninstall_priv_desc`. In the pinned SDK, a failed RX DMA allocation
otherwise reaches `memcpy` with a null source during `setup_priv_desc` cleanup.
The patch lets the original allocation error propagate and still frees a TX
bounce buffer allocated before the failure. It does not cure heap exhaustion.

When upgrading IDF, review the upstream cleanup, remove this override if fixed,
or requalify the patch and update its source hash. Never edit the generated copy.

Run `python3 tools/spi_transport/test_dma_cleanup.py` after configuring P4
to test the generated cleanup with allocation failure and successful RX copying.

### Incremental WiFi scan records

`SPI_ID_WIFI_SCAN_STEP_RECORD` returns `spi_wifi_scan_record_t` (42 bytes),
including raw SSID bytes, BSSID, RSSI, primary channel and authentication mode.
Both chips must be updated together for this layout. The C5 keeps a bounded
compact snapshot instead of duplicating 64 SDK-native AP structures in internal
RAM; the P4 reconstructs its local AP view and sanitizes names for display.

## Ethernet frame transport

Category `0x15` adds bounded Ethernet frames without changing protocol v2. Both
chips must be updated together for [Ethernet hotspot sharing](../ethernet_router/README.md#spi-contract).
CAPABILITIES (`0x1506`) gates the additive whole-packet EXCHANGE (`0x1507`).
See the [router wire contract](../ethernet_router/README.md#spi-contract).
Session tokens, packet bounds and a five-second master lease prevent stale
sessions from retaining the hotspot after P4 loss. Legacy fragment ops remain
available; an old P4 can still use them with the new C5. A new P4 rejects an old
C5 before USB startup instead of sending it oversized requests.

EXCHANGE sends/receives 2048-byte inner frames in 2080-byte wire envelopes.
The C5 RX DMA buffer grows from 296 to 2080 bytes (+1784 internal bytes); actual
RX length must be exactly 296 or 2080 bytes. A long request must be EXCHANGE with
a bounded length and valid inner/outer CRCs. The DMA driver remains strict about
ownership; only the bridge receive boundary accepts a valid short command in
its larger receive descriptor. TX completion checks remain unchanged.
C5 keeps the small command duplicate cache and lazily allocates a 2080-byte
PSRAM packet cache when CAPABILITIES is queried. Allocation failure rejects the
capability query without taking internal RAM. The cache lives for the bridge's
lifetime to support late duplicates. P4's enlarged request cache and two 2048-byte
packet scratch buffers live in PSRAM, serialized by the existing bridge mutex.
No large packet buffer is added to either caller's internal task stack.
The high-priority stream poller waits on the bridge mutex even when a command is
in flight. Skipping the lock and sleeping for 10 ms could repeatedly miss the
1 ms inter-packet gap and starve Companion RX during sustained Ethernet traffic.
Mutex priority inheritance hands the next completed transaction to a waiting
poller; the bounded mutex wait and normal empty-stream delay remain unchanged.
This removes one potential starvation path; hardware testing still observed
Companion stalls while forwarding. See the current
[hardware observations](../ethernet_share/README.md#deployment-and-validation).
`tools/spi_transport/test_stream_fairness.py` tests this admission path with an
active command, lock refusal and no registered callbacks.

The default normal clock is **10 MHz**, up from 4 MHz, with the same 100 μs CS-idle
gap. Legacy recovery remains fixed at 4 MHz. `c5 spiclock 2|4|10` remains a
volatile diagnostic control. The [Espressif C5 timing guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c5/api-reference/peripherals/spi_slave.html)
explains why slave CPU response latency and wire clock are separate limits;
clocks above 10 MHz are not enabled by this change. Validate CRC/timeouts and
application throughput on the actual board before treating the higher clock as
qualified.

Host validation: `tools/spi_transport/test_transport.py` exercises 5000 mixed
control/legacy transactions and 1000 whole-packet exchanges interleaved with
short commands, injecting lost requests, corrupted/delayed replies and peer
restart. It checks duplicate suppression, lengths and absolute deadlines under
ASan/UBSan. `tools/usb_ethernet/test_packet_exchange.py` additionally exercises
queue congestion, payload integrity, peer token validation and lock cleanup.
Host tests do not simulate electrical timing or certify network throughput.
