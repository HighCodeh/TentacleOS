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

# Home wallpaper

Settings → Display → Wallpaper selects Theme (plain), Octobit (legacy mascot),
or a file on microSD. Theme is the default for configurations without a wallpaper.
The status header, date, shortcut dock and physical-button footer remain visible.
File wallpapers fill the Home background in portrait and landscape. They use a
compact bottom shortcut (icon and scrolling name); LEFT/RIGHT cycles pinned apps
without a large panel covering the artwork. Preview uses an opaque header to
keep its title readable on bright media.

## Using your own media

Create `/wallpapers` at the root of the microSD and copy files into it.
Open **File**, select a file, inspect the preview and press OK to apply.
BACK cancels the preview. Configuration changes remain a draft until applied.
Select **Fill screen** to crop to the display or **Fit inside** to preserve the
whole image. **Darken** controls a 0–80% theme-colored overlay; **Animation**
can freeze animated media. The picker lists up to 128 files, 16 per page.
LEFT/RIGHT changes pages. Subdirectories are not scanned.

| Format | Device limits |
| --- | --- |
| PNG / JPG / JPEG | 2 MiB compressed, each dimension ≤1,024, up to 307,200 pixels |
| GIF | 2 MiB, each dimension ≤320, ≤76,800 canvas pixels |
| HWP1 video loop | ≤128 MiB, each dimension ≤320, ≤76,800 pixels, 1–24 fps, ≤1,440 frames and ≤60 seconds |

Use 240×320 for portrait or 320×240 for landscape. Smaller files reduce decoding
and SD traffic. GIF loops continuously. MP4 and other video containers require
conversion on the computer; they are not decoded directly by this feature.
The loop is silent and does not take ownership of the speaker.

```sh
python3 tools/wallpaper/convert.py clip.mp4 clip.hwp --fps 12 --seconds 15
python3 tools/wallpaper/convert.py clip.mp4 wide.hwp --size 320x240 --fit contain
```

The converter requires FFmpeg, preserves the source, and refuses to overwrite an
existing output unless `--force` is given. It scales/crops or letterboxes media,
removes audio and writes the output atomically. Still images can also be converted
to a single-frame HWP. User media retains its original ownership and license.
Once this base feature is installed, changing media only requires the microSD;
no firmware rebuild or flash is needed. `.hb` packages are applications, not wallpaper files.

## Persistence and failure behavior

The `wallpaper` object in `/sdcard/config/screen.conf` stores `kind`, `path`, `fit`,
`dim`, and `motion`. Writes use the existing atomic storage API. The in-memory
configuration rolls back on save failure, and the UI reports the error instead
of claiming success. Existing screen settings are preserved.

Preview refuses to apply files that cannot be decoded. A missing, unsupported or
invalid configured file leaves a plain theme background on Home. Removing the
SD or a file does not make navigation depend on playback. USB Storage first
closes the Home/preview through the normal screen lifecycle.

## Implementation and lifecycle

`Service/wallpaper` owns the HWP codec and worker; it has no LVGL dependency.
The worker validates file/header/frame lengths, decodes into two PSRAM RGB565
buffers, and publishes synchronized snapshots. The UI owns a third display buffer
and copies new frames under a bounded mutex wait. Encoded input is bounded to one
raw frame plus one byte; peak HWP bulk storage is approximately 600 KiB at 240×320.
The task uses `SYS_PRIO_BACKGROUND` on `SYS_CORE_UI` and a 4 KiB internal stack.

`wallpaper_view` in `Applications/ui/components/wallpaper` renders both Home and preview.
JPEG and GIF use the configured LVGL decoders; GIF is streamed from a file.
PNG uses the LVGL LodePNG library with full 32-bit IHDR validation before allocation,
bounded decompression (2,465,792 bytes), disabled text extraction and a 16 KiB ICC
metadata limit. Encoded input is limited to 2 MiB. PNGs are decoded once into an
owned draw buffer; preview does not decode a second copy through the image cache.
These bounds limit memory demand, not just compressed file size. Oversized media
must be resized on the computer. No managed decoder sources are modified.
LVGL draw buffers larger than 48 KiB require PSRAM; allocation failure never falls
back to internal memory. The display's existing DMA buffers are unchanged.
On decoding/allocation failure the view immediately releases images, caches,
stream workers and frame buffers and retains only the theme background.
A 50 ms UI timer displays the latest HWP frame, so 24 fps source loops may drop
frames rather than queue unbounded work. Native image decoding and GIF updates
run in LVGL context; the HWP SD reads/decoding run outside the UI task.

Home dim/display sleep destroys the wallpaper view, joins its worker, closes SD
files and releases decoder caches and PSRAM. Wake recreates the view behind the
chrome from the saved configuration; it does not write settings or mark input
activity. No wallpaper task or timer survives into light/deep sleep. Closing
Home/preview performs the same cleanup. The legacy Octobit animation and Home
clock are paused by the existing idle hook. Central screen close hooks and idempotent deletion callbacks
cover Back, programmatic navigation and rotation. The close join assumes normal
bounded filesystem operations; no worker buffers are freed while still in use.

HWP1 is little-endian: a 24-byte `<4sHHHHIII` header contains magic `HWP1`, width,
height, fps, flags=0, frame count and two reserved zero words. Each frame has a
32-bit length followed by mode 0 + raw RGB565, or mode 1 + repeated `<HH>`
run-count/pixel pairs. Zero/overflowing runs, wrong pixel counts, truncated files,
unsupported flags and trailing bytes are rejected. This is a bounded loop format,
not a general video codec or an executable.

## Companion configuration transport

The P4 Host Link wallpaper adapter accepts authenticated System commands 0x70–0x73.
GET (0x70) returns kind, fit, dim, motion (four u8), path length u16 LE, then
path bytes. SET (0x71) accepts the same format and returns a nonzero u32 ticket.
Kinds/fit/dim follow the native settings; non-file kinds require an empty path.
File paths are restricted to direct files in `/sdcard/wallpapers/`, with the
native supported extensions and no traversal. No media bytes are sent over this
configuration command; upload/browse uses the shared file service.

STATUS (0x72) accepts that ticket and returns pending u8 + result i32 LE; only
inspect result after pending is zero. CANCEL (0x73) accepts no payload and returns
one byte indicating whether cleanup remains pending. A stale ticket returns
NOT_FOUND. Cancellation stops validation before saving when observed; it cannot
undo a save that has already begun.

Validation is scheduled in LVGL context on a separate screen object that is never
made active. It uses the existing `wallpaper_view` decoder and limits, preserving
the Companion screen lock. The adapter saves only after the view becomes ready.
A 30-second timeout, decoder failure, cancellation or allocation failure destroys
the validation view/root/timer and retains the previous saved settings. Transport
retirement requests cancellation and remains busy until resources are released.
The temporary draft is in PSRAM. No wallpaper view survives validation completion.

`tools/host_link/test_wallpaper.py` tests production adapter paths and lifecycle
with mocked LVGL/decoder/storage, including allocation failures and persistence
errors. It does not validate decoding itself or board behavior; decoder tests below
remain applicable. WebUI Settings → Interface → Wallpaper now exposes Theme,
Octobit and the shared microSD file picker, Fill/Fit, 0–80% darkening and motion.
It reads the saved preferences without starting a decoder. Validate and save
starts the checked request, shows errors and waits for persistence. Close drains
an in-flight request and cancels validation; failed cleanup offers another Close
attempt. No screen change or sleep activity is generated by reading preferences.
Browser protocol and simulated DOM tests cover save results, close during start,
and decoder errors. Visual and device validation remain pending.

## Validation

Host checks use the real codec and worker with POSIX task/semaphore mocks:

```sh
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
  -I firmware_p4/components/Service/wallpaper/include \
  tools/wallpaper/test_codec.c firmware_p4/components/Service/wallpaper/wallpaper_codec.c \
  -o /tmp/wallpaper-codec-test
/tmp/wallpaper-codec-test
python3 tools/wallpaper/test_stream.py
python3 tools/wallpaper/test_convert.py
# After the native LVGL test harness has been built:
python3 tools/wallpaper/test_png.py /tmp/highboy-integrated-ui
```

They cover malformed/truncated inputs, full-width PNG dimensions, oversized inflation,
PNG pixel colors, PSRAM allocation failure and idempotent media cleanup,
60-second HWP bounds, 20,000 fuzz cases, buffer bounds,
pause/resume, rapid close and allocation cleanup. `test_convert.py` compares every
converted frame with FFmpeg RGB565 output using the production C decoder, and
checks that failed conversion preserves an existing file. The wallpaper cases in
`tools/highboy/tests/test_battery_config.py` verify real cJSON round-trip, write
failure rollback and invalid-setting rejection. `test_home_ui.py` additionally
checks Home navigation, both orientations, selected themes and wallpaper cleanup
using native LVGL with a mocked wallpaper renderer. These are host checks;
physical playback, SD latency and frame rate require device validation.

### Device verification — 2026-11-29

The 16 MiB P4 application was installed with app-only writes and full-image digest
verification. PNG user artwork, a small GIF, HWP playback and malformed-HWP preview
handling were exercised. The final 1,626,378-byte, 96-frame GIF was selected on SD,
loaded after reboot and captured at different animation phases on Home. The compact
shortcut leaves the artwork visible. Final captures are portrait; both orientations
were checked by the native LVGL host layout test. The scripted JPG device test
ended on another screen and is not counted as a successful JPG validation.

Final ELF SHA-256: `c1399ed64fc8d4f093b9b027aa54c4f71448d301b71013150b43e5889451cd12`.
Temporary QA files were removed from microSD. User media is installed separately;
app-only flashing alone does not install wallpaper files.

The integrated host checks include `tools/wallpaper/test_config.py`: every
allocation in screen JSON serialization is failed in turn, and no partial document
is accepted. It also checks persistence rollback and preservation of brightness,
rotation, theme and display timeout. `test_home_ui.py` exercises idle/wake and
repeated close in both orientations and light/dark themes. Physical sleep duration
and SD latency still require validation on Highboy.
