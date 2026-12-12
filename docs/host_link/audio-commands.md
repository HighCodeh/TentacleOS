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

# Audio command reference (host link)

Byte-level contract for the **audio category** (`category = 0x0A`,
`SPI_CAT_AUDIO`). P4-native (NS4168 speaker), handled on the P4, never relayed to
the C5. Read [`app-guide.md`](./app-guide.md) first. Responses are `[status u8]`.

| op | name | request | response |
|----|------|---------|----------|
| `0x01` | `AUDIO_SET_VOLUME` | `[pct u8]` (0-100) | none |
| `0x02` | `AUDIO_TONE` | `[freq_hz u16][dur_ms u16][amp_pct u8]` (amp 0-100) | none |
| `0x03` | `AUDIO_CHIME` | none | none |
| `0x04` | `AUDIO_CLICK` | none | none |

`AUDIO_TONE` returns immediately: the tone plays on a short-lived P4 task so the
link is not blocked for `dur_ms`. Volume is the digital square-law curve (the
amplifier gain is fixed); it also persists as the system volume.

Live microphone spectrum is exposed below. Remote microphone recording remains
pending; the device records WAV files to
`/sdcard/recordings`, which the app reads via the `FILE_*` ops
([`app-guide.md`](./app-guide.md) §9).

Console equivalent: `audio volume <pct>` / `audio tone <freq> <ms> [amp%]` /
`audio chime` / `audio click`. Tester: `cli.py audio tone 1000 200 50`.

Source of truth: `spi_protocol.h`, P4 `Service/host_link/host_link_audio.c`.


## MicroSD Player

The WebUI uses audio operations `0x10`–`0x14` for playback, pause, stop,
status and WAV seeking. See the [media player contract](../media_player/README.md#host-link).

Video metadata inspection uses audio operation `0x15`; see the [wire layout](../media_player/README.md#video-information-over-host-link). It does not start video playback. Operation `0x16` exposes a bounded cover descriptor; the browser reads the image through existing file chunks and releases it on close.

## Native speaker melody test

Settings → Sound & haptics → Speaker test uses the same 17 melodies and three
categories as the physical speaker test. The immutable catalog now lives in
`Service/media_player/speaker_catalog.c`; both interfaces consume it. The browser
loads names, note counts and durations from the P4 rather than duplicating them.
Playback uses the current device volume, with the native 0.75 amplitude and tempo
scaling. The physical Companion screen remains locked.

| op | request | response |
| --- | --- | --- |
| `0x20` catalog | category index u8 | category count u8, song count u8, category name[32], song rows |
| `0x21` start | category u8, song u8 | nonzero ticket u32 LE |
| `0x22` status | ticket u32 LE | 12-byte status |
| `0x23` stop | ticket u32 LE or empty current-session cleanup | 12-byte status |

Each 38-byte song row contains a NUL-terminated name[32], note count u16 LE,
and tempo-adjusted duration_ms u32 LE. Status contains pending u8, cancel-requested
u8, ESP error i32 LE at offset 2, note index u16 LE at 6, note count u16 LE at 8,
and current frequency_hz u16 LE at 10. A successful completed song reports index
 equal to count. A cancelled song is reported separately; a driver error must not
be presented as successful playback. Stale tickets and invalid selections fail.

The single worker uses a checked 8192-byte PSRAM stack and a bounded 64-note
sequence, without fallback to internal RAM. Starts are refused while the host
Player is active. The I2S driver also serializes output and rejects conflicting
streams. Stop is cooperative at note boundaries; teardown waits for the worker
to finish and the driver to drain output. Disconnect requests stop and holds the
Companion retirement barrier while the worker is active.

The browser does not play on open, does not retry START after a lost reply, and
retains cleanup controls until STOP completes. Close/Escape requests stop before
closing. Catalog load and playback responses after disconnect are discarded,
while the outstanding request settles before the operation lock is released.

`tools/host_link/test_speaker.py` compiles the production catalog and worker with
host audio/task fakes and ASan/UBSan. It checks all 17 entries, catalog/output
bounds, selection validation, Player contention, task allocation failure,
tickets and cancellation. Browser tests cover catalog parsing, selection,
completion, close during START, lost replies and disconnect during catalog load.
Actual sound, stack usage and rendered UI remain hardware/visual validation.

## Live audio spectrum

Settings → Sound & haptics → Audio spectrum starts only after explicit Start.
The C5 serves the UI; an authenticated audio command starts a P4 worker using
`audio_spectrum_math` and the owned PDM microphone API. It shares the native
512-sample, 16 kHz, 24-band processing. Levels use adaptive gain/noise gating;
they are not calibrated sound pressure. No recording is saved or raw audio sent.

| op | request | response |
| --- | --- | --- |
| `0x24` start | empty | nonzero ticket u32 LE |
| `0x25` status | ticket u32 LE | 62-byte snapshot |
| `0x26` stop | ticket u32 LE or empty session cleanup | 62-byte snapshot |

Snapshot offsets: pending u8 at 0, cancel-requested u8 at 1, ESP error i32 LE
at 2, frame sequence u32 LE at 6, peak dBFS ×100 i16 LE at 10, clipping bool at
12, cleanup-in-progress bool at 13, then 24 normalized band u16 LE values
(0–1000) starting at 14. Sequence zero means no samples yet. Frame fields are
copied together under a short critical section. Status errors during cleanup
must not be treated as proof that cleanup completed.

The 8 KiB worker stack, PCM buffer and FFT workspace use checked PSRAM
allocations without internal fallback. SDK DMA/FFT tables retain their driver
requirements. Three consecutive failed reads terminate capture. Ten seconds
without a valid status/stop request expires the worker lease, including during
partial-frame acquisition. Stop/disconnect requests cancellation. Failed RX
cleanup retains the worker and Companion retirement barrier and retries every
100 ms; only confirmed release or `ESP_ERR_NOT_FOUND` confirming another owner owns RX
allows retirement. Another owner's microphone is never stopped.

The browser polls at 250 ms, shows native bands/peak/clipping, and waits for
cleanup on Close/Escape. Lost START replies never trigger automatic restart;
Stop can clean up without the lost ticket. Disconnect discards late responses
while the pending request settles. The P4 lease/Companion teardown handles
capture cleanup after connection loss.

`test_audio_spectrum.py` exercises the production worker with driver/task/DSP
fakes and ASan/UBSan: tickets, duplicate start, PSRAM/task failures, expired
lease, failed reads, cancelled startup and cleanup retries. Browser tests cover
wire validation, explicit start, rendered values through DOM fakes, closing
during START, lost reply cleanup and disconnect. `test_mic_lifecycle.py` also
checks owner isolation. Real microphone/DMA operation and rendered visual
acceptance remain unverified.

## Microphone recorder session

P4-local AUDIO commands reserve an owned recorder session. The Companion display
remains locked; all capture, playback and WAV work uses the shared media services.
Commands are reserved identically in both SPI headers:

| Operation | Payload | Response |
| --- | --- | --- |
| `0x28 OPEN` | empty | nonzero session ticket (`u32`) |
| `0x29 RECORD` | ticket + level `u8` (1–5) | 112-byte snapshot |
| `0x2A PLAY` | ticket + loop `u8` (0/1) | snapshot |
| `0x2B SAVE` | ticket | snapshot |
| `0x2C STOP` | ticket | snapshot; cancel operation, retain recording |
| `0x2D STATUS` | ticket | snapshot; renew lease |
| `0x2E CLOSE` | ticket, or empty for lost-open acknowledgement | snapshot; cancel and retire session |

OPEN schedules allocation of a five-second/16 kHz mono PSRAM recording. It does
not start the microphone. A supervisor uses an 8 KiB internal stack because SAVE
executes filesystem operations; the 160 KiB PCM remains in PSRAM. The session
rejects conflicting remote player, speaker, spectrum and RF Audio workflows.
The driver/service ownership checks remain the final hardware arbiter.

Only one operation is queued/running. RECORD uses the native level mapping
`16000 + level × 3400`; PLAY and SAVE require captured samples. Command success
acknowledges queuing, not completion. Poll STATUS until busy clears and inspect
its error. Do not retry a mutation merely because its reply was lost. STOP may
retain partial captured PCM; SAVE already executing is drained before closing.
The ten-second status lease cancels record/play loops and retires idle sessions.
Disconnect also closes the session. Closing does not report inactive until the
operation's hardware/file cleanup and buffer retirement have completed.

Snapshot fields are little-endian and zero-padded:

| Offset | Field |
| --- | --- |
| 0, 1 | session active, operation busy (`u8` booleans) |
| 2 | phase: idle 0, opening 1, recording 2, playing 3, saving 4, stopping 5, closed 6 |
| 3 | current playback loop (`u8` boolean) |
| 4 | operation/session error (`i32`) |
| 8 | retained recording samples (`u32`) |
| 12 | playback samples queued this pass (`u32`) |
| 16 | completed playback passes (`u32`) |
| 20, 24 | raw microphone peak and RMS (`i32`) |
| 28–107 | successfully saved WAV path, NUL-padded (`char[80]`) |
| 108–111 | reserved zero |

Recording sample count is published when capture returns; microphone peak/RMS
update during capture. Playback position measures queue submission, not speaker
completion. Opening and closing failures remain queryable with the last ticket.
A new OPEN invalidates the previous ticket. The WebUI Sound & haptics group opens the recorder dialog. It prepares a
session without starting capture, offers native levels 1–5, record, speaker play/loop,
Stop and Save WAV, and displays microphone levels, retained duration, queued playback
progress and confirmed saved path. Recording progress is indeterminate until its
final sample count arrives. Stop preserves partial PCM for playback/save; closing
waits for session retirement. Lost mutation replies disable further operations and
require cleanup rather than automatically repeating the mutation. A failed close keeps
Retry cleanup enabled once the failed request settles; it only retries CLOSE.
Replacing a clip already saved to microSD leaves its WAV intact. Rendered and
physical acceptance remain pending.

`tools/host_link/test_recorder_remote.py` runs the production supervisor with
service/task fakes and ASan/UBSan: command ordering, tickets, conflicts, task/buffer
failures, pre-start close, record/play/save, idle/capture lease expiry and cleanup.
Individual capture/playback/store/buffer tests exercise their production helpers.
Actual device transport and audio/storage timing remain unverified.
