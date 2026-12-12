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

# IR command reference (host link)

Byte-level contract for the **Infrared category** (`category = 0x08`,
`SPI_CAT_IR`): transmit decoded/raw IR, stream captures, and the IR-LED DC torch.
Companion to the other command docs; read [`app-guide.md`](./app-guide.md) first.

All multi-byte integers are **little-endian**. Every command is a `CMD` frame with
`category = 0x08` and the `op` below; every response is a `RESP` whose payload is
`[status u8][data...]`.

Companion commands are handled on the P4 by the IR service. On Highboy V2.03,
the physical emitter/receiver and RMT channels belong to the C5; the P4 uses the
separate IR_REMOTE backend contract. See [`../ir/README.md`](../ir/README.md).
The companion category is not forwarded verbatim to the C5.

Source of truth: `spi_protocol.h` and the P4
`Service/host_link/host_link_ir.c` (driving `Service/ir`).

---

## 1. Commands

| op | name | request | response |
|----|------|---------|----------|
| `0x01` | `IR_TX` | `[protocol u8][address u32][command u32][repeat u8]` (10 bytes) | none |
| `0x02` | `IR_TX_RAW` | `[carrier_hz u32][count u16]` + `count` × `rmt_symbol_word_t` (4 bytes each) | none |
| `0x03` | `IR_RX_START` | none, or `[mode u8]`: 0 legacy decoded, 1 extended decoded, 2 one-shot RAW | none |
| `0x04` | `IR_RX_STOP` | none | none |
| `0x06` | `IR_TORCH_ON` | none | none (IR LED constant-on) |
| `0x07` | `IR_TORCH_OFF` | none | none |

`0x05` (`IR_RX_FRAME`) is not a command - it is the **op tag on the STREAM frames**
the device pushes while capturing (see §3).

Send is synchronous and fast: the P4 opens the RMT TX channel, sends, and releases
it per call. `IR_TX_RAW` may carry more than one SPI frame's worth of symbols
(it is P4-local, so it is not bound by the 255-byte relay cap); it is capped at
**512 symbols**.

---

## 2. Protocols (`protocol` field)

`ir_protocol_t` values for `IR_TX` and in the RX stream:

| value | protocol | value | protocol |
|------:|----------|------:|----------|
| 0 | UNKNOWN | 7 | JVC |
| 1 | NEC | 8 | DENON |
| 2 | SAMSUNG | 9 | PANASONIC |
| 3 | RC6 | 10 | RCA |
| 4 | RC5 | 11 | PIONEER |
| 5 | SONY | 12 | NEC42 |
| 6 | LG | | |

`address`/`command` are the decoded protocol fields; `repeat = 1` marks a repeat
frame. For anything outside these 12 protocols, capture and resend via `IR_TX_RAW`.

### `rmt_symbol_word_t` (for `IR_TX_RAW`)

Each symbol is 4 bytes, a little-endian `u32` packing two level/duration pairs
(ESP-IDF RMT format):

```
bits  0..14  duration0 (RMT ticks)
bit     15   level0    (0/1)
bits 16..30  duration1
bit     31   level1
```

Send the symbols exactly as captured (e.g. from a prior `IR_RX` at the same
carrier). `carrier_hz` is the modulation carrier (typically 38000).

---

## 3. Streaming capture (`IR_RX_START` / `IR_RX_STOP`)

Capture is **non-blocking**: `IR_RX_START` returns `OK` immediately and a P4
background task decodes incoming signals, pushing each as a `STREAM` frame; the
link is never stalled while listening. `IR_RX_START` returns `BUSY` if a capture
is already running.

Each `STREAM` frame: `BODY = [type=0x03][category=0x08][op=0x05][decoded signal]`
where the decoded signal is the same 10-byte layout as `IR_TX`:

```
[protocol u8][address u32][command u32][repeat u8]
```

Stop with `IR_RX_STOP`. The capture is also torn down automatically if the
companion session drops, so it can never keep streaming into a dead link. Unlike
the radio sniffers, IR capture is **session-less** - there is no `session_id` and
no heartbeat; just start, read the stream, and stop.

---

### Extended decoded and one-shot RAW capture

Mode 1 appends `[extended u8][nbits u8]` to decoded frames (12 bytes). This preserves
NEC/Sony metadata needed for file export. Mode 2 waits for one complete optical
capture, including an undecodable signal, emits STREAM `0x08` and closes the IR
session. STOP/disconnect can still cancel the waiting worker; cleanup retains
ownership until the C5 confirms release.

RAW STREAM `0x08` uses the same layout as RAW TX: `[carrier_hz u32][count u16]`
then `count` explicit pairs of little-endian u16 pulses, duration in bits 0–14,
optical level in bit 15. At most 512 symbols/2054 bytes are sent. Carrier is an
**assumed 38000 Hz**, not a measured value. The P4 uses bounded PSRAM staging
separate from TX; encoding does not place the bulk frame on the worker stack.
The browser keeps this capture in memory for direct replay or explicit Save.
It writes Flipper-compatible `type: raw` `.ir` files via the normal file service.
Adjacent equal levels are merged; invalid zero/initial-space pulses are rejected.
Export rejects pulses above 32767 µs or frames above 900000 µs because the native
file sender cannot represent them. Direct RAW replay retains the original symbols.
No capture is automatically written to the microSD. The browser displays decoded
protocol names, hexadecimal address/command, repeat flag and explicit Sony bit
width in a structured detail panel. RAW details identify the carrier as assumed.
Stream events are accepted only on the Infrared page while its capture is active;
TX/cleanup ownership alone does not authorize capture events. Start arms display
reception before awaiting acknowledgement so an early frame is not discarded;
a failed acknowledgement disables reception but retains a retryable Stop action.
Stop retires presentation before waiting for hardware cleanup;
malformed decoded frames cannot replace the last valid capture. Stopping or
leaving the page retires presentation of subsequent IR events.


`tools/host_link/test_ir_raw.py` runs production RAW encoding and the one-shot
worker with ASan/UBSan: decoded/unknown signals, maximum-size capture, copy/init
failure, cancellation and repeated cleanup failure. Browser tests cover RAW
bounds and file serialization. Physical IR validation remains outstanding.

### Saved remote library

| op | name | request | response |
| --- | --- | --- | --- |
| `0x20` | `IR_FILE_OPEN` | UTF-8 path under `/sdcard/ir/` or `/assets/ir/`, no NUL | total signals u16 |
| `0x21` | `IR_FILE_LIST` | first index u16 | total u16, row count u8, up to 32 rows |
| `0x22` | `IR_FILE_SEND` | index u16 | none; BUSY while capture owns IR |
| `0x23` | `IR_FILE_CLOSE` | none | none |
| `0x25` | `IR_FILE_RENAME` | old stem length u8, new stem length u8, old UTF-8 stem, new UTF-8 stem | none |

Each list row contains index u16, raw u8, protocol u8, frequency u32,
address u32, command u32, name length u8 and name bytes. Open replaces the previous
parsed library; failed open releases partial allocations. Close is idempotent and
Companion retirement releases the library. The browser picks a file, pages its
buttons and transmits the selected index rather than asking for a typed path.
The shared picker switches between microSD (`/sdcard/ir`) and built-in flash
(`/assets/ir`) sources. Parent navigation stays inside the selected root and a
source change resets pagination. Failed listings clear old rows, so filenames
from another source cannot be opened under the wrong root. Flash browsing and
reading are allowed by the browser file helpers; uploads remain microSD-only.
The IR adapter itself only reads these roots. Built-in files require the assets
partition to have been installed; an app-only flash does not install them.

### Rename a saved signal

Rename operates only on direct `/sdcard/ir/<stem>.ir` captures. Each stem is
1–31 UTF-8 bytes, without NUL, path separators or reserved filename characters.
Leading dots/spaces and trailing dots/spaces are rejected. The WebUI selects the
existing capture through the file picker and asks only for the new stem.

The adapter rejects rename while IR capture or TX cleanup owns the radio, closes
its parsed library before the mutation and calls the shared native `ir_store`.
An existing destination is never overwritten. A single-signal file also updates
its internal signal name; a multi-button remote retains each button name. Errors
remain visible and do not report success. Cached library/burst controls are
invalidated so old indices cannot silently target a renamed file.

Sanitized host fixtures cover collisions, invalid names, failed load/write/remove,
rollback attempts and preserved remote button names. Browser tests cover UTF-8
lengths, cancellation, checked errors and invalidation of cached selections.
These tests do not validate power-loss durability on a physical microSD.

### Universal TV and audio controls

The WebUI loads `tv.ir` or `audio.ir` from the explicitly selected built-in
`/assets/ir` or microSD `/sdcard/ir` source. It groups signal names case-insensitively,
matching the native controller's key lookup, and sends each matching index through
`IR_FILE_SEND`. The browser waits for the checked TX response and then waits 90 ms
before the next code. This is not an exact timing reproduction of the LVGL timer;
transport and TX duration can increase the interval. A failure stops the sequence
without retrying a transmission with an uncertain outcome.

Stop, focus loss, hidden tab and disconnect retire the remaining codes. A command
already submitted is allowed to complete; no concurrent close races its sender.
The global operation lock prevents changing the library during a sequence. Loading
another library invalidates the previous controls. At most 64 distinct buttons
are rendered; larger libraries remain available through the paginated file view.
Air-conditioner state encoders are a separate workflow and are not included here.

Five browser fixtures cover grouping across pages, malformed/changing catalogs,
bounded button counts, serialized transmission, cancellation during a pending
command, failure without retry and the actual control/Stop handlers. Physical IR
interoperability has not been tested through WebUI.

### Air-conditioner state

`IR_AC_SEND` (`0x24`) accepts exactly five u8 fields: protocol, power (0/1),
mode, temperature in Celsius and fan. Protocols 1–6 are COOLIX, GREE, LG, MIDEA,
TOSHIBA and HAIER; modes 0–4 are Auto/Cool/Dry/Heat/Fan; fan 0–3 is Auto/Low/Med/High.
The firmware applies the shared native request limits before touching the radio.
Active capture or unconfirmed AC cleanup returns BUSY. A successful response
means transmission and cleanup completed, not acknowledgement by the appliance.

The browser sends the full state only on explicit Submit, stops capture first and
retains Stop ownership after a failed/uncertain response. No transmission is retried
automatically. The native handler uses the existing PSRAM TX staging buffer and
retains failed cleanup until STOP or session retirement confirms release.
The ASan/UBSan fixture `tools/host_link/test_ir_ac.py` checks wire lengths, flags,
brand/mode/temperature limits, RX exclusion, init/TX/close failures and cleanup retry.
Browser fixtures check catalog order, payload validation and the actual form handler.

### Burst saved signals

The browser reviews `.ir` files directly under `/sdcard/ir` before explicit Start.
Hidden files and directories are excluded, and the retained names are sorted
case-insensitively. The snapshot is limited to 64 files, matching the native list
capacity; directory enumeration also stops at 4096 entries and labels a limited
review. It is not a recursive scan or an immutable copy of the signal contents.

Each file is opened and its first signal (index zero) is sent, matching native
Burst semantics. The next file starts after the checked response and a 180 ms
pause; transport/TX time adds to this interval. Stop, focus loss, hidden tab and
disconnect cancel subsequent work. A pending request is drained before closing
the library. Read, empty-file, send or close failures remain errors and stop the
sequence without automatically retrying transmission. Only acknowledged sends
advance the success counter. Loading Burst invalidates the previous library and
universal controls so their indices cannot address a different file.

Four browser fixtures exercise directory filtering/ordering, review bounds,
pagination, pending cancellation, index-zero transmission, spacing and failure
without retry. Physical Burst transmission remains unverified.

### Retained transmission cleanup

Decoded, RAW, library and AC sends use the same checked close operation. Close is
attempted even if initialization or transmission fails. If closure is unconfirmed,
Host Link remains active and rejects further TX/RX admission; STOP and session
retirement retry cleanup on the owning worker. Freeing a parsed file is not proof
that the hardware has closed. The browser retains its Stop action after failed or
ambiguous TX responses and never retries the signal automatically.

Native sanitized tests exercise decoded/RAW close failure, blocked reuse and
successful Stop recovery alongside the AC and file paths. A browser test executes
the actual shared TX/Stop functions for all four operations, including a failed
Stop and subsequent successful cleanup.

## 4. Worked examples

BODY only (`[type][cat][op][payload]`); wrap in the envelope + MAC per
[`app-guide.md`](./app-guide.md).

**Send an NEC signal (addr 0x04, cmd 0x08)**
```
CMD  08 01  01  04 00 00 00  08 00 00 00  00     # IR_TX NEC, no repeat -> RESP OK
```

**Capture remotes, then stop**
```
CMD  08 03                                       # IR_RX_START -> RESP OK
<- STREAM 08 05 [protocol][address u32][command u32][repeat]   # per button press
CMD  08 04                                       # IR_RX_STOP
```

**Torch on/off**
```
CMD  08 06                                       # IR_TORCH_ON
CMD  08 07                                       # IR_TORCH_OFF
```

Tester: `python tools/host_link/cli.py ir tx 1 0x04 0x08`, `... ir rx`,
`... ir torch_on`.

---

## 5. Implementation status

All IR commands are handled end-to-end on the P4 (`host_link_ir.c` -> `Service/ir`)
and build-validated. TX (decoded + raw), streaming RX, and the torch are wired;
RX auto-stops on disconnect. Not yet hardware-tested. Verify against
`spi_protocol.h` and `host_link_ir.c` if in doubt.
