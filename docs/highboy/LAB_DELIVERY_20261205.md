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

# Lab delivery — 2026-12-05

## Scope and history

This delivery publishes the active High Boy development checkout as **30 new,
linear commits on `lab/rf`**, based on remote lab revision
`edc3182a57425009287083012344e5ced8b664b2`. Commit 1 imports the development
baseline `922afdb`; commits 2–29 organize the pending bench features; commit 30
connects shared registration, app ABI, persistence and documentation.

The development import is a source snapshot, not a merge of every historical
branch. Existing remote lab commits remain ancestors; there is no force push.
Older standalone RFID lab/profile sources remain retrievable at `edc3182` and
are superseded in the active tree by the current development architecture.
Other local worktrees and later changes on `dev` are outside this publication.

The sequence is arranged for review. Some groups depend on the final shared
registration commit; **the integration tip is the build/test target**, not a
claim that every intermediate commit is independently deployable. Neither this
publication nor host tests flash a device or transmit RF.

## Review map

| Part | Change |
| --- | --- |
| 01 | Development baseline and current paired firmware architecture |
| 02 | qualify battery telemetry and guard host boost transitions |
| 03 | retain Type-C diagnostics and restore device mode after host use |
| 04 | add bounded locator cues with cancellation and stream arbitration |
| 05 | acknowledge observer progress without waiting for idle heartbeats |
| 06 | refine RF paths and add bounded bench diagnostics |
| 07 | disambiguate overlapping Princeton pulse timings |
| 08 | retain bounded captures and receive configuration |
| 09 | expose bounded receive streams and radio diagnostics |
| 10 | add packet audio receive and live playback services |
| 11 | apply SX1262 gain settings and airtime-based TX waits |
| 12 | retain node state and configurable long-range profiles |
| 13 | show node topology and opt-in message notifications |
| 14 | validate Type B activation and emulation scheduling |
| 15 | correct codec timing and expand protocol round-trip tests |
| 16 | drain callbacks and validate BLE identity and RF commands |
| 17 | bound canvas writes and clean up foreground resources |
| 18 | add the SD-loadable receiver analyzer and shared font assets |
| 19 | add USB receiver frontend with preserved tuner sources |
| 20 | add bounded DSP sessions and SDRView app |
| 21 | support USB GPS sessions and the vertical SD app |
| 22 | add LSM164X USB capture and ThermalView app |
| 23 | add A7 inventory services and UHFView diagnostics |
| 24 | stream selected Mac windows to the companion app |
| 25 | keep scan results current and expose AP client observations |
| 26 | smooth RSSI and add stable reference and directional cues |
| 27 | load bounded custom home backgrounds from SD |
| 28 | unify controls and refine Sub-GHz capture screens |
| 29 | improve guarded app update recovery and progress reporting |
| 30 | integrate app ABI and document the 30-commit delivery |

## Validation

Publication review uses deterministic host fixtures and real LVGL host rendering.
The following passed on the reviewed source, with post-format checks where noted:

- Battery sensing, charge/power diagnostics, USB role handling, GPS enumeration
  and power, thermal parsing/USB lifecycle/API, UHF protocol/keyboard/API/power,
  SDR startup and app canvas lifetime tests.
- Full Sub-GHz API suite, native TX/Host Link completion, generic and V2.03
  bandwidth checks, receiver lifecycle, console, Princeton/storage; the session
  FIFO fixture passed five consecutive runs after removing a producer race.
- NFC Type B activation and emulation scheduler; NEC/RC5/Sony/JVC/Denon codec
  fixtures; SX1262 receive gain and airtime-based TX waits; LoRa Configs, Nodes
  and Notifications host LVGL fixtures after formatting.
- Wi-Fi discovery and AP/client attribution, signal tracker, timed SPI ACKs,
  locator audio cancellation, wallpaper conversion/streaming and app registry.
- Real host LVGL views for Home, live Wi-Fi browser and Signal Locator, including
  portrait/landscape, themes, stale data and teardown/allocation failures. These
  were repeated from the publication checkout after pre-commit formatting.
- All six app render tests and ScreenView codec; ScreenView host tests passed
  with its optional Swift check skipped. Signed development `.hb` packages verify
  against the repository's development public key.
- Source contracts, pinned-formatter resolution, first-party license notices,
  preserved vendor licenses, portable artifact paths and referenced local docs.

AddressSanitizer executables hung in this host environment. Applicable native
checks were run with UndefinedBehaviorSanitizer; this is **not an ASan pass**.
Host fixtures do not establish device heap behavior, RF sensitivity, calibrated
power, distance accuracy or universal NFC/IR protocol compatibility.

The complete paired ESP-IDF v6.1 build **passed** in the isolated publication
checkout, using the canonical `firmware_c5/build` and `firmware_p4/build`
directories. Application, bootloader, partition, initial OTA and asset-image
build steps completed. Post-build source/configuration checks passed for paired
SPI v2 / transport 1, application slots, architecture roots and C5 memory policy.

| Target | Application bytes | Application slot | Free space |
| --- | ---: | ---: | ---: |
| P4 | 4,542,864 (`0x455190`) | 6 MiB | 28% |
| C5 | 2,163,920 (`0x2104d0`) | 3 MiB | 31% |

History reordering preserved the source tree exactly; the subsequent change is
this documentation record only. Neither firmware image was flashed. Compiler
warnings in existing code and SDK configuration notices remain; a successful
build is not hardware acceptance.

## Clean-checkout fixes

The thermal parser's 7,735-byte recorded fixture is explicitly included despite
the general binary ignore rule. Restored UI generators reproduce the existing
native icon/glyph arrays. Third-party tuner sources are excluded from first-party
formatting and retain their original licenses. ScreenView evidence uses portable
paths. Sub-GHz test stubs now implement the required timer declaration, preserve
negative compile checks and synchronize the FIFO producer before draining it.

Six signed `.hb` development packages, sources, licenses and font assets are
included. ELF intermediates, unrelated local files, firmware build output,
private backups, captured device data and credentials are not published. Shared
fonts and app dependencies remain in the SDK tree; see [App SDK](../app_sdk/README.md).

## Hardware and deployment limits

- The A7/UHF transport and diagnostics are included, but successful sustained
  inventory on this High Boy has **not** been established. Power-only success
  is not USB enumeration or tag-read success.
- RTL-SDR reception was exercised on the Mac; USB I/Q streaming on the High Boy
  remains unvalidated. It is a receiver, not an RF transmitter.
- Signal Locator shows attributable RSSI and relative changes. It does not
  certify that a device is a camera, report distance, or provide absolute RF
  calibration. Physical walking/audio-cadence acceptance remains pending.
- RF-audio companion sender/clip-generator and console commands mentioned in
  historical bench work are external to this checkout; the shipped native
  receive UI is documented separately.
- App binaries are development-signed. Production trust/provisioning and all
  guarded device-update checks still apply. P4 and C5 are separate firmware
  targets; no device update is implied by publishing this branch.

Subsystem details and historical evidence remain in the canonical
[documentation index](../README.md), especially [Wi-Fi](../wifi/README.md),
[Sub-GHz](../SubGhz/README.md), [UHF](../uhf/README.md),
[SDR](../sdr/README.md) and [High Boy deployment](README.md).
