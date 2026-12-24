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

# Sub-GHz command reference (host link)

Byte-level contract for the **Sub-GHz category** (`category = 0x09`,
`SPI_CAT_SUBGHZ`). P4-native (CC1101), handled on the P4, never relayed to the C5.
Read [`app-guide.md`](./app-guide.md) first. Little-endian; responses are
`[status u8][data...]`.

Because Sub-GHz is P4-local, there is **no data pipe** here: list results come
back inline in the `RESP`, and captures/spectrum are pushed as `STREAM` frames.

---

## 1. Commands

| op | name | request | response |
|----|------|---------|----------|
| `0x01` | `SUBGHZ_RX_START` | `[mode u8]` shared settings, or legacy `[mode u8][preset u8][freq u32]` | none (starts streaming) |
| `0x03` | `SUBGHZ_RX_STOP` | none | none |
| `0x04` | `SUBGHZ_TX_RAW` | `[count u16]` + `count` × `int32 timing` (us, sign = level) | none |
| `0x05` | `SUBGHZ_REPLAY` | `name` (saved capture, no `.sub`) | none |
| `0x06` | `SUBGHZ_SPECTRUM_START` | `[center_freq u32][span_hz u32][preset u8 optional]` | none (starts streaming) |
| `0x08` | `SUBGHZ_SPECTRUM_STOP` | none | none |
| `0x09` | `SUBGHZ_LIST` | none | `[count u8]` + rows (§3) |
| `0x0A` | `SUBGHZ_DELETE` | `name` | none |
| `0x0B` | `SUBGHZ_CAPTURE_INFO` | `[seq u32]` for a retained capture in the current session | UTF-8 fields for the selected observation |
| `0x0F` | `SUBGHZ_TX_STOP` | none | none (requests native stop) |
| `0x10` | `SUBGHZ_TX_STATUS` | none | `[busy u8][error i32]` |
| `0x11` | `SUBGHZ_REPLAY_CONTINUOUS` | `name` (saved capture, no `.sub`) | none (queued) |
| `0x12` | `SUBGHZ_SPECTRUM_STATUS` | none | `[polling u8][error i32]` |
| `0x18` | `SUBGHZ_DESCRIBE` | decoded file text, 1–2048 bytes, no NUL | native protocol description, fewer than 1024 UTF-8 bytes |

`0x02` (`SUBGHZ_RX_FRAME`) and `0x07` (`SUBGHZ_SPECTRUM_LINE`) are the op tags on
the pushed `STREAM` frames, not commands.

`mode`: `0` SCAN (decode known protocols), `1` RAW (capture raw),
`2` CONTINUOUS (retain multiple captures). `preset` is
`cc1101_preset_t`: `0` IDLE, `1` OOK_270K, `2` OOK_650K, `3` 2FSK_2K, `4` 2FSK_47K,
`5` 2FSK_95K, `6` OOK_800K. `freq` in Hz (e.g. 433920000). `TX_RAW` is capped at
512 nonzero timings with at most 2 seconds of total absolute duration. Invalid
sizes, zero pulses, `INT32_MIN` and bursts above that duration are rejected before
radio startup. It uses the legacy 433.92 MHz AM812 profile; the request carries
no frequency, preset or PA setting. Use a configured saved capture for other
carriers or presets.

`TX_RAW` returns success only after the native TX worker finishes the waveform
and returns the radio to IDLE. The deadline is the waveform duration plus a
2-second scheduling margin; a timeout, enqueue/worker error or cleanup error
returns `ERROR` after requesting stop. Pending TX, host RX or host spectrum
returns `BUSY` without stopping that operation. Cleanup remains owned by the
native radio worker, including retained resources on hardware cleanup failure.
The host response confirms local transmission completion, not reception by a peer.
The synchronous command can wait up to 4 seconds before the native stop deadline
(up to another 2.5 seconds); clients must allow that response interval.

`0x18` reuses the same guarded [SubGhz formatter](../SubGhz/codecs.md#memory-and-lifecycle) as the native
send screen. It does not generate TX pulses or access the radio. The temporary
NUL-terminated input is explicitly allocated in PSRAM and freed on all outcomes.
Active Companion capture, replay, spectrum or RF Audio returns BUSY. Invalid,
unsupported or oversized descriptions return an error rather than truncated text.
The browser exposes this read explicitly for complete decoded files up to 2 KiB;
RAW/partial/larger previews keep their original header fields. Close/disconnect
drains a pending description before releasing navigation. Descriptions are shown
as literal text, including protocol-specific Yek/serial/button/TE fields where
provided by the formatter, without browser guesses or a reception guarantee.
Host admission and browser lifecycle fixtures cover this contract; physical
comparison with the native send screen remains pending.

The WebUI saved-signal picker also exposes confirmed deletion through `0x0A`.
It queries transmitter status first and refuses deletion while TX is busy.
A failed or missing acknowledgement retains the selected filename and reports
an error; only acknowledged deletion clears the selection and send controls.
This uses the native library basename contract, not a free-form filesystem path.

The browser binds capture-detail replies and save-status polling to the originating
connected page. Leaving or replacing that page discards late replies and stops
polling; it does not resubmit the save or claim success after disconnection.
The native save already submitted may still complete on microSD. Reopen the
library to check its result after reconnecting. Host browser tests cover retired
detail replies, stale save buttons, lost-session acknowledgements and checked
success.

RX and spectrum are mutually exclusive (a second start returns `BUSY`) and
auto-stop if the companion session drops.

---

## 2. Streams

**RX capture** (`STREAM` cat `0x09` op `0x02`):
```
[seq u32][decoded u8][freq u32][bit_count u8][btn u8][serial u32][raw_value u32][name_len u8][protocol_name]
```
The byte at offset 4 is the result kind. Widths and offsets are unchanged.

| Value | Meaning | Payload fields |
| --- | --- | --- |
| 0 | RAW capture | No recognized protocol |
| 1 | Decoded frame | Existing protocol-specific values |
| 2 | Framing-only observation | Name, frequency and bit count. Button, serial and raw value are unavailable and set to zero. The six payload codecs listed in the Sub-GHz catalog do not use this kind. |

Kind 2 is reserved for a future framing-only observation. Clients should show a
receive-only observation and suppress payload fields for that kind. The six
new codecs return kind 1 and carry their serial, button, counter, pager and
message fields in the decoded capture/detail contract. Older clients must still
preserve the kind distinction. There are no new command IDs, permissions, radio
tasks or filesystem assets.

For kind 2, `SUBGHZ_CAPTURE_INFO` returns `Protocol`, `Bit`, `Capture`
(`Format only`), `Frequency`, `Pulses`, `Frames` and `Duration`.
The save operation persists the radio and format fields without any payload;
submitting that reserved record to the native sender fails during preparation.
Decoded kind 1 records use the normal protocol fields and can be sent when the
selected codec has an encoder.

**Spectrum line** (`STREAM` cat `0x09` op `0x07`):
```
[center_freq u32][span_hz u32][start_freq u32][step_hz u32][count u8][int8 dBm × count]
```
`count` is 80 bins; bin `i` is at `start_freq + i*step_hz`, value in dBm (signed).

---

## 3. `SUBGHZ_LIST` rows

`RESP` data = `[count u8]` then `count` rows, each fixed 68 bytes:
```
[name char[40]][protocol char[24]][frequency u32]
```
Names and protocol labels are NUL-padded. Capped to what fits one response
(~15 rows).

---

## 4. Console + tester

Console: `subghz rx <freq> [seconds] [scan|read|raw] [preset1..4]` / `subghz spectrum <center> <span> [lines]`
/ `subghz list` / `subghz replay <name>` / `subghz delete <name>`.
Tester: `cli.py subghz rx 433920000` (Ctrl-C stops), `cli.py subghz list`.

Host regression: `tools/host_link/test_subghz_tx.py` executes the production
handler with controlled time/error cases and the real native TX worker with
hardware fakes. This verifies completion/cleanup semantics without transmitting RF.

Source of truth: `spi_protocol.h`, P4 `Service/host_link/host_link_subghz.c`
(driving `Applications/SubGhz`).


The WebUI analyzer sends preset zero to use the current shared modem configuration.
Explicit presets 1–6 continue to select their defaults for older clients. Its command
and stream identifiers are checked against both firmware protocol headers:
start is `0x06`, sweep stream is `0x07`, and stop is `0x08`. After stopping or
switching to another radio operation, late spectrum frames are ignored. Browser
regressions execute the actual start/stop handlers and stream dispatcher; these
checks do not measure live RF reception.

## Saved transmission lifecycle

`REPLAY` queues a single native transmission; `REPLAY_CONTINUOUS` loads the same
saved capture and sets the native `repeat_until_stopped` option. Both reject
active host capture, spectrum or transmission with `BUSY`, retain the native
frequency/preset/protocol timing, and release preparation buffers after queueing.
The native worker copies pulses or retains the RAW file independently. A successful
reply means queued, not received by another device. No browser timer determines
repetition gaps or controls the LED.

The WebUI offers Send signal and Hold to transmit. Pointer/keyboard release,
pointer cancellation, focus loss and hidden tabs request stop. If release arrives
during start, stop waits for that request to finish rather than racing it. Other
browser commands are held until this start/hold/stop sequence completes. The stop
button also releases the hold. Closing/disconnecting retires the authenticated
session and invokes native TX cleanup; connection expiry handles network loss.
`TX_STATUS` checks completion/error after stop; failed cleanup remains retryable.

`tools/host_link/test_subghz_replay.py` exercises the production replay case with
ASan/UBSan and fake hardware, including busy rejection, invalid names, load/send
failure, retained ownership and preparation cleanup. Browser tests cover early
release, repeated key events, cancellation and actual button command ordering.

## Analyzer failure reporting

`SPECTRUM_STATUS` reports whether the Host Link spectrum polling session is enabled
and the native spectrum service's retained error. Polling alone does not establish
RF health: a nonzero error means acquisition failed, even if polling remains enabled.
The error is retained until the next accepted native start. WebUI telemetry queries
this status while the analyzer owns the radio, displays failures alongside the last
sweep, and requests stop. A failed stop retains ownership for retry. The browser does
not clear the captured graph or silently restart the radio after a failure.

## Shared radio settings

Authenticated `0x09/0x13` GET (empty request) and `0x09/0x14` SET return a
30-byte snapshot: `[version=1][preset][flags][field_count=5][frequency u32 LE]`
`[RAW threshold i16 LE][five field values u32 LE]`. Flags bit 0 means custom,
bit 1 means FSK. Values are bandwidth Hz, data rate bps, deviation Hz, LNA index
0–7 and DVGA index 0–3, calculated by the native CC1101 configuration helpers.

SET actions are `[0][frequency u32 LE]`, `[1][preset]`, `[2][field][direction]`,
`[3]` reset preset, or `[4][threshold i16 LE]`. Direction is 0 decrease or
1 increase, using native stepping/wrapping. Frequency zero selects hopping;
RAW requires a fixed carrier. Threshold is −120 to −20 dBm or −127 for off.
Malformed requests and inadequate response capacity never mutate settings.
Capture/analyzer workers block changes; no peripheral is powered by a settings request.

These are the same RAM settings used by Radio Config, not persistent NVS settings.
Preset selection resets modem overrides; frequency changes preserve them. A
one-byte RX_START uses the complete snapshot. RAW starts with its RSSI gate and
arms recording; other modes use the configured receiver. The legacy six-byte
start retains its explicit preset/frequency behavior. A nine-byte spectrum start
with preset zero uses the shared modem settings and its explicit center/span.
Saved-file replay continues to use the file's own profile, not these preferences.

The browser's shared signal picker reflects the native root-only storage contract:
`.sub` files directly in `/sdcard/subghz`, with a 1–39-byte UTF-8 basename.
Directories and incompatible names remain visible but disabled with an explanation.
Leading dots, traversal markers and path separators are rejected before submission.
Single and held transmission share the same basename encoder; the `.sub` suffix
is omitted on the wire. Other tools retain normal nested-folder navigation.


The WebUI reads settings before enabling capture/configuration and refreshes the
authoritative state after a failed mutation. Replies are applied only to the same
mounted Sub-GHz page while connected; retirement cancels any follow-up refresh
and prevents stale values from enabling controls. Native-host tests cover bounds,
stepping, gating and response fields; browser tests cover parsing, failed saves,
and late responses. Physical RF and rendered-layout validation remain pending.

## RF Audio remote sessions

P4-local operations `0x15` START, `0x16` STATUS and `0x17` STOP reuse the
native RF Audio service and speaker. START accepts one byte (0 VERIFIED,
1 FAST) and returns a nonzero little-endian u32 ticket. STATUS and STOP accept
that ticket; empty STOP requests cleanup after a lost START acknowledgement.
A successful START means the supervisor was queued, not that radio acquisition
has completed. Check status for startup errors. Player, speaker tests and Sub-GHz
activity block START; remote audio output/radio starts are blocked while RF Audio
is pending. The native radio lease and audio driver remain the final arbiters.

STATUS/STOP returns 96 bytes: pending/cancel/phase/live/integrity flags at 0–4;
reserved byte 5; RSSI in half-dBm i16 at 6; operation and cleanup errors i32 at
8 and 12. Eleven u32 counters at 16 are received bytes, total bytes, packets,
bad CRC packets, duplicates, rejected packets, file CRC32, sender session,
played samples, missing samples and startup latency ms. A 33-byte NUL-terminated
name starts at 60; bytes 93–95 are reserved zero. Phase uses the native enum
(IDLE, LISTENING, RECEIVING, PLAYING, DONE, ERROR, STOPPING).

The PSRAM supervisor has a 4 KiB stack. Valid status polls refresh a 10-second
lease; expiry requests owned cleanup and reports timeout. Companion disconnect
also requests stop. Pending stays set until the service releases its radio/audio
resources; a failed service start cannot stop another owner. The WebUI Sub-GHz
category opens an RF Audio dialog with FAST/VERIFIED mode, separate receive/play
progress, CRC, signal and packet diagnostics. Listening requires an explicit click.
Closing waits for acknowledged cleanup; a lost START reply keeps Stop available
without restarting automatically. Disconnect drains the current browser request
and discards late results. Browser tests cover both modes, bounds, close during
start, lost replies, disconnect and cleanup errors. Host sanitizer tests use
task/service fakes and do not establish physical RF playback performance.
