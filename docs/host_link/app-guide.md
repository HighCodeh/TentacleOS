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

- The device enumerates as a composite USB device, **VID `0xCAFE` / PID `0x4001`**,
  with a CDC-ACM interface labelled **"TentacleOS Companion"**.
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
(`system`/`wifi`/`bt`/`ir`/`subghz`/`audio`/`led`) over USB CDC.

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
