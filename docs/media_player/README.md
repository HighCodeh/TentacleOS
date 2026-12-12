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

# Media player service

The P4 `Service/media_player` component plays microSD and built-in `/assets` MP3 and 16-bit little-endian
PCM WAV files through the built-in I2S speaker. It has no LVGL dependency and
never opens a physical screen; the Companion connection screen remains locked.
Browser presentation and file selection stay in `Applications/companion_web`.

The built-in speaker test catalog is shared in `speaker_catalog.c` and exported
through `include/speaker_catalog.h`. The physical speaker screen and authenticated
Companion speaker workflow use the same 17 melodies in Chiptunes, Classical and
Alerts. The catalog is immutable flash data and has no LVGL dependency; workers
own only bounded playback sequences. See the
[speaker wire contract](../host_link/audio-commands.md#native-speaker-melody-test).

The native audio Spectrum screen now consumes `audio_spectrum_math.c`, a
headless 512-sample/16 kHz processor with 24 logarithmic bands. It preserves the
native Hann window, FFT, adaptive normalization, noise gate and clipping/dBFS
calculation. Each caller owns a workspace allocated explicitly in PSRAM, and
must serialize processing/destruction for that workspace. The native capture
worker also allocates its sample buffer in PSRAM; allocation failure prevents
microphone startup. The SDK FFT initialization/table lifetime is unchanged
(shared SDK-managed tables, not part of the transient workspace). DSP failures
return an error without publishing a partial frame. The native screen stops
capture on processing error. The Companion audio Spectrum uses the same processing layer via an owned
microphone worker; see the [audio spectrum contract](../host_link/audio-commands.md#live-audio-spectrum).
FFT table initialization is serialized; a concurrent initializer is rejected
instead of racing SDK global state.

`tools/host_link/test_spectrum_math.py` uses DSP/heap fakes with ASan/UBSan to
check allocation failure, invalid arguments, silent/clipped input, finite band
bounds and unchanged output on transform failure. It does not validate the FFT
implementation numerically or actual microphone capture.

MP4 metadata parsing is shared in `Service/media_player/mp4_meta.c`, with its
public header in `media_player/include`. The native video screen and thumbnails
consume this same parser. It does not decode video or load media samples.
The Companion video picker uses the same parser without an LVGL dependency.
MP4/M4V/MOV files are inspected, not played. It reads metadata only; it does not
allocate the cover artwork or video payload.

`python3 tools/host_link/test_mp4_meta.py` compiles the production parser with
ASan/UBSan and checks a sparse 64 MiB container with title, duration, H.264
resolution and audio-track metadata, plus invalid inputs. The parser rejects boxes that exceed their parent, truncated
metadata headers, invalid sample-entry extents, more than 4096 boxes or more
than eight levels of nesting. It clears partial results on malformed input and
checks duration before narrowing to 32 bits. Tests also cover oversized 64-bit
box lengths and attempts to read metadata from the next box. This is a host parser
test, not a device playback or browser acceptance test.

A caller supplies a stable owner token. Only that owner can pause or stop its
worker; concurrent starts fail. Status is copied under a critical section.
Cancellation is cooperative. Transport retirement waits until playback, file
handles, decoder and amplifier/I2S cleanup are finished. A failed checked audio
stop retains the worker and power lease for retry instead of freeing live state.

Input (4 KiB), decoded PCM and mono output (4.5 KiB each), copied path and the
8 KiB worker stack use explicit PSRAM allocations without internal fallback.
The SDK retains the task control block in internal RAM. Playback reads only
`/sdcard` or `/assets` files; it does not perform NVS/flash writes from the PSRAM stack. The
existing audio driver owns its hardware DMA requirements. Resources are allocated
on Play and released on completion, cancellation or partial startup failure.
The worker holds a no-sleep lease, uses `SYS_PRIO_SERVICE_LO` on `SYS_CORE_UI`,
and yields even while rejecting undecodable MP3 data.

WAV parsing bounds RIFF/chunk sizes against the physical file and rejects partial
formats, unsupported widths/codecs, invalid sample rates and unaligned data.
Supported output rates are 8–48 kHz, mono or stereo (downmixed). MP3 decoding uses
the existing Helix dependency and checks frame metadata before output. ID3 lengths
are checked before seeking. WAV duration is exact; MP3 currently reports elapsed
time without guessing a duration from a variable-bitrate file.

The Web Player displays elapsed time, duration and sample rate only for an active
or paused stream. An inactive status can retain the service's previous counters;
those are not metadata for a newly selected file. The browser clears inactive
progress/time and shows unavailable duration/rate, while retaining any playback
error and the selected file. Selection itself does not start playback.

## Host Link

Audio category `0x0A`:

| Op | Request | Result |
| --- | --- | --- |
| `0x10` | UTF-8 path under `/sdcard/` or `/assets/`, `.mp3` or `.wav` | Start accepted; poll status for decode/hardware errors |
| `0x11` | Empty | Stop requested |
| `0x12` | Paused u8 (0/1) | Pause/resume requested |
| `0x13` | Empty | Active u8, paused u8, position_ms u32, duration_ms u32, sample_rate u32, error u32 |
| `0x14` | Absolute position_ms u32, little-endian | WAV seek accepted; poll status for position/errors |

The browser uses the shared file picker and stops playback before leaving Player.
Choosing a track queries playback state before enabling Play; it does not override
an active track. Late picker/status responses are ignored after navigation, panel
replacement or disconnect. Failed or malformed status responses disable playback
controls and show an unavailable state, with Refresh available for another query.
Disconnect disables controls without claiming that hardware cleanup has finished.
WAV seeking is owner-gated, clamps to duration and is applied by the playback
worker between PCM blocks. Multiple pending requests replace the target instead
of accumulating work; paused playback remains paused after seeking. A failed
file seek ends playback with a visible error. Stop takes precedence over seeking.
MP3 remains sequential, matching the native MP3 screen; its unknown duration
keeps the browser seek control disabled. Player has an inline-entry volume dialog
which reads the native sound settings, checks 0–100%, and rereads vibration before
submitting the checked settings save. Close/disconnect before submission cancels
that change; after submission it drains persistence status before retiring.
A failed initial read leaves editing disabled and Reload retries the read.
Host browser tests cover malformed values, preserved vibration, save failures and
close/disconnect at both stages. Visual/device acceptance remains pending.
Browser Previous/Next scans the selected folder through paginated device listings,
skips hidden files/directories/nonmusic, and wraps at either end. It retains only
neighbor candidates, limits traversal to 8192 entries, and checks navigation or
disconnect after each reply. The switch sends Stop and requires a valid inactive
status before Start; malformed status or a five-second drain timeout starts
nothing. Host tests cover page boundaries, wrap, cancellation and drain failures.
The separate Music library selector scans SD then assets depth-first, retaining
up to 64 tracks and three subfolder levels, matching the native library limits.
Hidden entries and UTF-8 paths of 192 bytes or more are skipped. Previous/Next
uses that selected catalog; Browse music retains folder navigation instead.
The library shows each filename with its parent folder, keeping the full path
in the selected track. Shared picker entries stack at narrow viewport widths
so long names wrap without competing with a second column.
Scanning is cancellable and reports unreadable folders without disguising a
partial result as a complete scan. A total 8192-entry traversal budget bounds
large cards. After a confirmed Play, natural completion advances through the captured library
or folder queue. The periodic Companion refresh observes completion (normally
up to five seconds later; an open modal delays it). Manual Stop, navigation,
disconnect, playback error or malformed status cancel automatic advancement.
Changing the file selection does not replace the queue of an already playing
track. An uncertain Start is not retried automatically. Cancellation during a
successful Start acknowledgement sends Stop before retiring that transition.
Host tests cover sequence ownership, queue snapshots and late cancellation;
physical timing and uninterrupted playback remain unverified.
Video inspection matches the native screen's lack of decoding/playback.
The browser formats known durations below one hour as minutes:seconds and longer
durations as hours:minutes:seconds, matching the native display. A zero duration
remains explicitly unknown. Dialog tests cover the one-hour boundary and empty
metadata; they do not establish physical media playback.

## Validation

`python3 tools/host_link/test_media_player.py` compiles the actual WAV/ID3 parsers
and owner-gated pause/stop functions with ASan/UBSan. It covers truncated files,
invalid chunk sizes/PCM formats, oversized ID3 tags, foreign owner tokens, WAV
seek frame alignment, duration clamping, paused seeking and rejected MP3/stopping
requests.
`python3 tools/host_link/test_media_player_worker.py` exercises the production
start/worker/cleanup paths with mocked hardware: every buffer allocation failure,
task creation, power acquisition, missing file, decoder failure and delayed audio
stop. Ownership is queried from the service, so an old Companion session cannot
claim playback started by another owner. ASan/UBSan check memory cleanup.
These host fixtures do not validate speaker playback or real-time audio on hardware.

## Video information over Host Link

Audio operation `0x15` accepts a UTF-8 path under `/sdcard/` or `/assets/` without a NUL terminator,
shorter than 256 bytes. Only `.mp4`, `.m4v` and `.mov` are accepted,
case-insensitively; traversal, backslashes and paths outside these two roots are
rejected. It uses the authenticated Companion dispatch and does not start audio
or open a physical screen. The same handler serves WebUI, BLE and USB. Internal
assets remain read-only; inspecting metadata or its cover grants no write access.
Files offers Video details in both volumes, matching the native file browser.

The response is 210 bytes: NUL-terminated title (64), artist (64), album (64),
year (8), then little-endian duration in seconds (u32), width (u16), height (u16),
codec (u8: none/H.264/MJPEG/MPEG-4/other = 0–4), and audio presence (u8: 0/1).
Missing metadata is empty/zero, not a guarantee that a file is playable.
The browser renders fields as text and discards responses after cancellation or
disconnect. Closing during an outstanding read waits for that read to settle.
Cover inspection is explicit through **Load cover**. Operation `0x16` takes the
same validated path and returns nine bytes: format u8 (0 none, 1 JPEG, 2 PNG),
absolute file offset u32 and image size u32, both little-endian. No cover returns
nine zero bytes; ranges outside the file-read protocol's u32 address space are
not exposed. The parser locates the artwork without allocating it on the device.
The browser reads only this range through bounded file-read commands, caps it at
4 MiB and checks PNG/JPEG dimensions (at most 4096 per axis and 16 megapixels)
before handing it to the browser decoder. Missing, oversized, malformed or
undecodable artwork is reported beside the metadata. Close waits for the pending
chunk, prevents subsequent reads and releases the browser object URL; disconnect
also suppresses late results. Artwork remains on the computer/browser, not in an
LVGL canvas or a new P4 bulk buffer. Device-side file replacement between metadata
and chunk reads is not an immutable snapshot; malformed/truncated data is rejected.

`python3 tools/host_link/test_video_info_wire.py` checks the production adapter
with a fake metadata service, including buffer bounds, rejected paths and parse
failure. The browser video-info tests cover field decoding, safe text rendering,
cancellation and disconnect. These do not replace device or visual acceptance.

## Shared microphone recording codec

`mic_recording_codec.c` supplies the native and Companion headless recorders
with the same bounded PCM normalization and WAV header. The format is 16 kHz,
mono, signed 16-bit PCM, up to five seconds (80,000 samples). Normalization keeps
the native target range and 64× maximum gain, never attenuates, and saturates
rather than wrapping. The helper allocates no memory and has no UI dependency.
Callers own the sample buffer and must serialize modification against playback/save.

The physical recorder uses this codec and checks file close before reporting
a successful WAV write. Capture calls `mic_recording_capture_run()` from a worker,
saving calls `mic_recording_store_save()`, playback calls
`mic_recording_playback_run()`, and the buffer uses `mic_recording_buffer`
retirement leases. The native screen orchestrates its own session; Companion's
`host_link_recorder` adapter orchestrates a headless session using these same
services. Its ticketed commands expose record, play/loop, save, stop, status and
close through the shared protocol. The WebUI recorder polls progress, retains
partial captures after Stop, and drains ownership when its dialog closes.

`python3 tools/host_link/test_mic_recording_codec.py` runs the production codec
with ASan/UBSan, including silence, minimum negative PCM, gain clipping, rejected
bounds and untouched output on invalid input. Python's WAV reader independently
checks the full five-second header/data format. It does not exercise the microphone,
SD write failures or playback hardware.

The capture service uses the owner-scoped microphone API, prevents concurrent
recorder runs and holds a no-sleep lease through RX cleanup. It reads at most
512 samples per chunk, permits three consecutive empty reads, reports raw peak/RMS
and normalizes captured PCM after stopping. A cancellation callback is checked
between reads; partial samples are retained. Start failure also attempts owned
cleanup, without releasing another owner's channel. Failed disable/delete keeps
the task and power lease alive, retries every 100 ms and logs the pending cleanup
once. The caller must keep its owner token, context and PCM buffer valid until
return; it must run this blocking workflow in a worker, not an event callback.

The native recorder allocates its fixed 160,000-byte sample buffer explicitly in
PSRAM, with no internal-RAM fallback. BACK now requests cancellation during capture
as well as playback; its stop flag and worker-active flag are atomic. The buffer persists for playback/save while the screen is open, then retires
through the shared buffer lease. The UI now publishes completion through an atomic
flag consumed by its timer rather than queuing an unscoped callback. The headless
Companion session uses its own synchronized snapshot and worker, without LVGL
dependencies; see the [Companion acceptance record](../host_link/webui-acceptance.md)
for tested hardware behavior and remaining visual acceptance.

`python3 tools/host_link/test_mic_recording_capture.py` exercises the production
capture and codec with ASan/UBSan and explicit I2S/power fakes: concurrent entry,
pre-start cancellation, power/start failures, full and partial recordings,
consecutive read failures, retry recovery, and retained ownership/power during
failed cleanup. It does not validate actual microphone/DMA or sleep transitions.

`mic_recording_store_save()` is the shared worker-only WAV writer. It holds both
an SD usage lease and a no-sleep lease, and atomically reserves a previously unused
`/sdcard/recordings/rec_001.wav` through `rec_999.wav` using exclusive creation.
Only an existing filename advances the search; other open errors fail immediately.
A full namespace returns an error without replacing the last recording. The
writer handles short writes and interruptions, checks `fsync` and `close`, and
returns the filename and signals success only after all succeed. On failure it
attempts to remove only its newly created incomplete file before releasing leases.
It never removes an older recording. A reset or power loss mid-write may still
leave a partial WAV; exclusive creation prevents that file being overwritten on
the next save. This is not a power-loss-atomic filesystem transaction.

`python3 tools/host_link/test_mic_recording_store.py` runs the production writer
with ASan/UBSan and syscall fakes covering power/media acquisition failures,
directory/open errors, 999 occupied names, exclusive flags, partial/interrupted
writes, zero-progress writes, sync/close failures, cleanup and checked success.
It does not establish SD hardware durability or test a physical power interruption.

The shared recorder playback service streams immutable 16 kHz PCM in chunks of
up to 512 samples, supports a single pass or loop, and checks cancellation before
each write. Loop requires a cancellation callback. Progress reports samples queued
in the current pass and the number of prior passes, not proof that the speaker
has played every queued sample. Partial/zero/invalid writes fail explicitly.
The task retains its no-sleep lease and caller buffer until checked stream cleanup
succeeds, retrying cleanup every 100 ms. Failed stream start does not invoke stop,
so it cannot stop an already-playing stream. The service rejects concurrent
recorder playback calls; the driver's existing stream claim arbitrates against
other speaker clients. The native recorder now uses this same path. Cancellation
latency still includes an in-flight I2S write and final DMA drain; it is not a
hard real-time 32 ms guarantee.

`python3 tools/host_link/test_mic_recording_playback.py` exercises the production
service under ASan/UBSan with explicit audio/power fakes: invalid or unbounded loop
requests, pre-start cancellation, concurrent entry, power/start failures, full and
partial playback, pass counts, failed/oversized writes and retained cleanup leases.
It does not test actual speaker timing or DMA draining.

`mic_recording_buffer` allocates a small internal control block (atomic state,
PCM pointer and sample count) plus the fixed 160,000-byte PSRAM payload. There is
no internal payload fallback. Its single controller serializes acquire/retire;
exactly one worker may acquire the PCM at a time. The worker retains that lease
through capture/playback/file cleanup. Retire consumes the controller reference
and rejects new acquisitions; release frees both allocations if retired. An idle
retire frees immediately. Release and retire may run concurrently. Accessors and
count changes require a worker lease; callers must not access a consumed reference.

The native screen acquires before task creation, unwinds the lease on task creation
failure and passes the buffer directly to its worker. Screen close requests cancel,
detaches its reference and retires the buffer; a worker already running may finish
save/cleanup but cannot free PCM prematurely. Reentry remains blocked until the
old worker finishes. Finished retired work does not publish a new-screen result.

`python3 tools/host_link/test_mic_recording_buffer.py` runs the production lease
code under ASan/UBSan. It verifies allocation capabilities/failures, exclusive
acquisition, sample bounds, retained PCM after retirement, repeated reuse and
1,000 simultaneous release/retire pairs with pthreads. The test does not exercise
ESP task scheduling or prove the full physical-screen lifecycle.
