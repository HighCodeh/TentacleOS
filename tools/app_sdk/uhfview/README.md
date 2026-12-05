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

# UHFView

Portrait-first `.hb` app for the Zhenyi A7 USB UHF reader. Requires firmware
ABI 1.29 and the native UHF service. The native service controls inventory through the reader's vendor HID NRP
interface. The UI displays the IDs actually received from the reader; protocol
qualification on the Mac recovered EPC `E2806A960000501F15191A78` in three
consecutive scans. This Mac result does not establish High Boy USB validation.
It does not expose RF power, memory-bank access, TID, RSSI or write commands.
The canonical service/API documentation is in [UHF](../../../docs/uhf/README.md).

Build with `bash build.sh` after enabling the project's ESP-IDF v6.1 toolchain.
The generated signed `UHFView.hb` installs in `/sdcard/apps/`; the app requires
USB Host, radio RX, UI, console and filesystem-write capabilities (`0x2aa`).
The build honors `TOS_APP_SIGNING_KEY`, defaulting to the development key.
Set `SYSTEM_PYTHON` to an installed Python with PyNaCl for bundle signing.

## Controls

- UP/DOWN selects a tag in the list or full-ID view. Held directions repeat.
- OK opens the selected full ID and returns to the list.
- LEFT opens settings. UP/DOWN selects a setting; OK activates it. With a reader
  error, LEFT opens USB diagnostics directly, including when tags are retained.
- RIGHT stops/resumes reader inventory through the native service.
- BACK returns to the previous screen, or stops the native session and exits.
- Settings contain inventory pause, CSV export, list clearing, portrait/landscape
  display and USB diagnostics. Clearing requires a separate OK confirmation;
  BACK cancels, and existing CSV files are preserved.

The app starts in 240x320 portrait. Landscape is rendered at 320x240 with
physical directions remapped to match the rotated display. The main view shows
unique IDs, total reads, repeated-read counts and last-seen session times.
Full-ID details retain all 128 permitted characters, even at their widest
font width, and show first/last-seen times since session start. The native
64-tag capacity and dropped new-ID count are visible through diagnostics.
A persistent main-screen notice reports when new IDs cannot be stored.
No device real-time clock is implied by these session timestamps.

Save CSV captures a copied snapshot when requested, so subsequent reads do not
change the exported selection. The native save result controls success/error
feedback. CSV files are written under `/sdcard/uhf`; successful saves also log
the actual path. A failed save can be retried from settings.

Colors follow the selected firmware theme and update during the session; the
standard black/purple theme is shown in host previews. The Inter font and
bounded drawing/dirty-rectangle renderer are reused from the tested viewer
infrastructure. Large display buffers and snapshot copies use the app runtime
allocator. Exit, forced stop and resource loss request native cleanup; USB
callbacks never reference the app's memory.

`uhfview status` reports acquisition counters and UI mode. `uhfview frame`
exports the currently rendered screen as RGB565 RLE on the console. Neither
command starts another reader session.

## Host checks

From the repository root:

```sh
clang -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds \
  -I firmware_p4/components/Service/app_runtime/include \
  tools/app_sdk/uhfview/test.c -o /tmp/uhfview-test
mkdir -p /tmp/uhfview-preview
/tmp/uhfview-test /tmp/uhfview-preview
```

The test exercises portrait/landscape bounds, maximum-width full IDs, alternate
and light themes, dirty-blit reconstruction and retry, snapshot save identity,
save/pause errors, clear confirmation/cancellation, selection clamping and
idempotent asynchronous stop. Most outputs use synthetic UI fixtures. The two
`portrait-mac-capture-*` previews instead use the EPC and three read events
observed on the Mac at 748, 2255 and 3756 ms. Their caption must read
"Mac capture, UI preview"; they do not represent a live High Boy screen or
validate its USB/RF integration.

The shared Inter font retains its original OFL license in `../nrfview/OFL.txt`.
