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

# RF audio bench test

This lab feature transfers short recorded audio clips from a Flipper Zero to the
High Boy CC1101 and plays the received samples through the NS4168 speaker. Two
modes are available. This is a digital link, not broadcast-FM demodulation. The
Flipper has no built-in microphone; this test does not implement live two-way
speech capture. No audio file is uploaded from the host to the High Boy.
This repository includes the High Boy receiver and its native UI. The Flipper
sender, clip generator and dedicated RF-audio host tests used by the historical
bench below are external task-workspace artifacts and are not included here.

## Operation

1. High Boy: Sub-GHz → RF Audio. LEFT chooses FAST or VERIFIED; OK listens/stops;
   BACK exits and stops the worker. FAST is the default.
2. Flipper: Apps → Tools → High Boy RF Audio. UP switches FAST/VERIFIED to match
   the receiver; LEFT/RIGHT selects Tones, Voice or Melody; OK sends; BACK cancels
   transmission, then exits. The Flipper display shows its selected mode.
3. FAST receives and plays simultaneously. A 1280-sample prebuffer starts playback;
   packets passing radio CRC16 are played, and unavailable blocks become silence.
   The screen reports missing sample count and software startup time. File CRC32
   can be reported after reception, but is not a prerequisite for FAST playback.
4. VERIFIED receives the entire clip, checks CRC32, restores the radio, then plays.
   Incomplete or damaged files do not play. Repeated blocks fill gaps; duplicates
   are counted once, and foreign sessions cannot replace the active transfer.
5. The receiver waits at most 120 seconds. Both modes restore the previous radio
   configuration and release their power hold. A restoration error retains the
   radio lease until checked cleanup succeeds.

FAST sends one bounded pass; VERIFIED sends two. The Flipper's “Sent; check High
Boy” means local transmission completed, not that a receiver acknowledged it.
Existing firmware TX restrictions are preserved. Use the shielded test setup.

The current checkout starts and stops RF audio through the native UI.
The service also provides owner-scoped start/stop/active calls for the upcoming
Companion adapter. An owner token must remain valid until cleanup finishes.
The native wrappers use a private owner; their stop call cannot cancel a session
started by another owner. Failed task creation releases ownership, while a stop
request retains it until the worker publishes inactive after hardware cleanup.
The [Companion contract](../host_link/subghz-commands.md#rf-audio-remote-sessions)
now exposes owned start/status/stop with a poll lease and disconnect cleanup.
The WebUI Sub-GHz page includes a FAST/VERIFIED dialog with separate reception
and playback progress and packet/CRC diagnostics. Closing stops and waits for
cleanup. Visual and physical acceptance remain pending. The
historical bench used external console integration with `audio rf live/start/status/stop`;
those RF subcommands are not present in this checkout's `cmd_audio.c`.
The service snapshot includes bytes,
packet CRC failures, duplicates, rejected messages, file CRC, played samples,
missing samples, software startup time, errors and cleanup state. Startup is
measured from first accepted metadata to the first I2S write; it excludes Flipper
application startup and is **not an acoustic end-to-end latency measurement**.

## Wire format and limits

- Both modes use 433.92 MHz and 2-FSK. VERIFIED: 38.383 kbit/s, deviation
  20.63 kHz, bandwidth 101.56 kHz. FAST: 249.939 kbit/s, deviation 126.95 kHz,
  bandwidth 541.67 kHz, with an explicit frequency calibration and no per-packet
  automatic recalibration. FAST keeps the receiver in RX between packets, drains
  complete FIFO packets without a per-packet RX-state wait, and uses a 304.7 kHz IF
  with the wide-band frontend settings. The Flipper preloads and CRC-checks the
  clip before transmission, keeping SD transactions out of the packet loop.
- 4-byte preamble, D391 sync, variable 60-byte payload and CC1101 hardware CRC16.
- One length byte + 60 payload bytes + RSSI/LQI status = 63 RX FIFO bytes.
- 16-byte application header: HA magic, version 1, message type, 32-bit session,
  16-bit block number, 16-bit data length, full-file CRC32 (all integers LE).
- 44-byte data blocks; repeated metadata gives size, sample rate and display name.
- PCM unsigned 8-bit mono, 8000 samples/second, maximum 64000 bytes (8 seconds).
- CRC32 is IEEE reflected polynomial 0xEDB88320 with initial/final inversion.
  This is integrity checking, not authentication or encryption.
- A .hba file has HBA1 magic, 32-bit sample count/CRC32/rate, a 32-byte name,
  then the PCM bytes. Header length is 48 bytes.

## Sources and build

`common/rf_audio/rf_audio_wire.h` is the shared bounded reassembler and serializer.
`Drivers/cc1101/cc1101_audio.c` owns packet FIFO access and uses the existing checked
bench snapshot/restore. `Service/rf_audio` owns reception, PSRAM storage, lifecycle,
power hold, and playback. FAST uses a separate audio worker, synchronized PSRAM
storage and a 32 kHz I2S clock with four repeated output samples per 8 kHz input
sample. This reduces the existing DMA queue duration without changing the shared
audio driver. Radio and audio tasks use the central priority/core policy. The screen only renders synchronized snapshots.

The historical task-workspace `tools/flipper_rf_audio` built an external FAP using
uFBT f7 / SDK 1.5.1, API 88.2. That directory is not shipped in this repository.
The test Flipper has RogueMaster API 88.23, revision 392a65c3. Required HAL signatures
were checked against that revision; loading and buffered reception were verified
on the actual unit. See dated hardware evidence below for the tested modes. No Flipper firmware flash is needed.
The first register in a custom preset must not be address 0, because its loader
uses a zero-address sentinel. The HAL selects the Flipper antenna path itself.

The historical external tooling generated original tone/melody and local speech fixtures with
`python3 tools/rf_audio/generate_clips.py OUTPUT [--voice LOCAL_AUDIO]`.
Without `--voice`, the generator uses macOS speech synthesis. FFmpeg converts the
speech to the wire format. Copy the FAP to `/ext/apps/Tools/hb_rf_audio.fap` and the
three .hba files to `/ext/apps_data/hb_rf_audio/` with content/hash verification.
Optional launch arguments `tones`, `voice`, or `melody` start VERIFIED tests;
`live_tones`, `live_voice`, and `live_melody` start FAST tests.

Historical host verification compiled the external `tools/rf_audio/test_wire.c`
with C11, UBSan and include `common/rf_audio`. It checked a standard CRC vector, 100 reordered transfers,
duplicates, foreign sessions, missing blocks, bounds, corrupted content, and
10000 malformed packets. This does not establish RF performance or audible output.
Physical evidence is recorded separately under the dated test output directory.
The external `test_packet.py` checked the actual driver with injected FIFO, SPI
and rearm faults; `test_profile.py` compared both transmitter/receiver register
profiles. Those test sources are not included here, so these historical checks
cannot be reproduced from this repository alone.

References: [TI CC1101 datasheet](https://www.ti.com/lit/ds/symlink/cc1101.pdf),
[Flipper uFBT](https://github.com/flipperdevices/flipperzero-ufbt),
[RogueMaster HAL at the device revision](https://github.com/RogueMaster/flipperzero-firmware-wPlugins/blob/392a65c3/targets/f7/furi_hal/furi_hal_subghz.c).

## Hardware evidence — 27 November 2026

Unit 02018913 and Flipper Ehanse7 were tested in the user-confirmed shielded
setup. VERIFIED delivered Tones (9600 bytes), Voice (38276 bytes) and Melody
(14080 bytes) with matching complete-file CRC32 and playback sample counts.
The user confirmed clearly hearing the voice at 100% volume.

FAST remains experimental. The continuous-RX build with P4 ELF prefix
`2a2287977959` and FAP SHA256 prefix `8e85c6611ee4` played while receiving,
but the latest voice attempt received 31720 of 38276 bytes, concealed 6556
missing samples (17.1%), and did not pass whole-file CRC verification. It
reported 276 ms from first accepted metadata to first I2S write. That number
is not measured acoustic latency. A DONE state or complete played-sample
count alone must not be interpreted as lossless reception. Both radios were
returned to idle after the attempt. The fast path is not yet validated for
clear, uninterrupted speech.

Local evidence: `outputs/HighBoy-SubGHz-Stress-20261127/audio-live-051613` and
`audio-runtime-044839` under the task workspace; deployment records are in
`outputs/HighBoy-RF-Audio-20261127`. These bench results do not establish range
or calibrated RF sensitivity.
