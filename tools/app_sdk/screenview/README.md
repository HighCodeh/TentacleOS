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

# ScreenView

See the [canonical ScreenView documentation](../../../docs/screenview/README.md) for
the authenticated protocol, Mac setup and controls. Build with `bash build.sh` after
loading the pinned RISC-V toolchain; the signed app is `ScreenView.hb`.

Requires ABI 1.30, which drains Host Link callbacks before app code is unloaded.
The app uses only UI and Host Link capabilities (0x60), keeps pixels in bounded
PSRAM buffers, and never writes frame data to the SD card.

Run `python3 test.py` for codec, app lifecycle and off-device renderer checks.
Generated previews are simulations of production drawing code, not photographs
of hardware or proof of Bluetooth performance.

The embedded Inter glyphs reuse [NRFView font assets](../nrfview/font.h), licensed
under the [SIL Open Font License](../nrfview/OFL.txt); that notice is retained.

The activity timeout uses 250 app polling cycles with a 20 ms delay per cycle.
Rendering can increase that interval; it is a stale-stream indicator, not a
precision latency measurement. The last complete frame stays visible with STALE
or PAUSED / WAIT after activity ceases.

The app exits on display-resource revocation and unregisters its callback before
freeing buffers. It periodically repaints the complete canvas (50 app polls) so
transient native overlays or an LVGL-only screenshot cannot leave the backing
black screen permanently visible. Native `screenshot` does not capture canvas
pixels. Native `key` uses the real input pipeline; OK alone opens the menu without
changing the protocol controls revision.
