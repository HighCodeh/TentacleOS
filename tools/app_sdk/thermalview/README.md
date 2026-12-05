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

# ThermalView

Portrait-first `.hb` viewer for the Litus LSM164X USB thermal camera. Requires
firmware ABI 1.28 and its native thermal service. Build with `bash build.sh`
after enabling the project's ESP-IDF RISC-V toolchain; the generated signed
`ThermalView.hb` is installed in `/sdcard/apps/`.

## Controls

- LEFT opens settings; UP/DOWN selects a setting and LEFT/RIGHT or OK changes it.
- OK freezes the displayed radiometric frame or resumes live view.
- RIGHT cycles Iron, Purple, White hot and Black hot palettes.
- DOWN saves the displayed frame as a radiometric CSV; Save frame is also in settings.
- BACK closes settings, or stops the USB session and exits from the main screen.
- Settings also provide automatic/locked temperature range, markers, landscape
  display and USB diagnostics. Directions follow the screen in landscape mode.

The app starts in portrait mode. A source frame is bilinearly interpolated only
for presentation; numeric temperatures and saved CSV pixels are unaltered.
Color scale values reflect the displayed range, with gradual contraction in
Auto mode. The cyan/yellow markers indicate cold/hot pixels; the white crosshair
marks the center reading. `HOLD` freezes the frame while USB reception continues.
Without a new frame for two seconds, the live display reports no fresh image
instead of displaying stale temperatures as a current reading.

Interface colors come from the firmware's selected theme and refresh during the
session. Thermal palettes and measurement marker colors deliberately remain
fixed. A copied latest snapshot keeps native USB callbacks independent of app
memory. Exit, preemption and errors request native cleanup. The native worker
owns its buffers and never calls app code; a new session waits for it to drain.

`thermalview status` reports actual acquisition counters; `thermalview frame`
exports the currently rendered screen as RGB565 RLE on the console. These
commands do not start a second camera session.

## Host checks

`clang -std=c11 -fsanitize=undefined,bounds -I../../../firmware_p4/components/Service/app_runtime/include test.c -o /tmp/thermalview-test`
then `/tmp/thermalview-test <existing-output-directory> [frame-text-file]` checks
portrait/landscape rendering, dirty-rectangle reconstruction, invalid dimensions,
frozen-frame save identity, stale-data handling and navigation. The optional
text fixture is width/height followed by centidegree-C pixels. Synthetic images
are labeled fixtures and are not hardware validation.

The shared Inter font retains its original OFL license in `../nrfview/OFL.txt`.
