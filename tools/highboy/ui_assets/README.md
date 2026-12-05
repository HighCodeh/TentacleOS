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

# UI asset generators

These first-party drawings generate the checked-in control glyphs and themeable
file icons. The generators were restored from the earlier High Boy integration;
their native outputs reproduce the existing C arrays and headers. Install Pillow
in the Python environment used below. Native regeneration does not require the
ESP-IDF toolchain, a device or external artwork.

From the repository root, regenerate the file icon arrays and header:

```sh
python3 tools/highboy/ui_assets/file_types.py --native
```

This writes `firmware_p4/components/Applications/ui/components/file_icon/file_icon_data.inc`
and `include/file_icon_ui.h`. The 12 file types use two A8 layers per icon, with
colors supplied by the UI theme.

To export the control glyph drawings and update their native C source/header:

```sh
python3 tools/highboy/ui_assets/generate.py /tmp/highboy-control-glyphs --write-source
```

Omit `--write-source` to export previews and generated C into the output directory
without updating firmware files. The generator emits the full project notice in
C/SVG and adjacent license files for PNG/JSON outputs.

The optional `file_types.py OUTPUT_DIRECTORY` mode exports the original design
proposal. It additionally uses macOS Arial fonts, the existing
`tools/png_to_bin/lvgl-env` environment and its LVGL image converter; these are
not dependencies of `--native`. Its preview is illustrative, not a firmware or
hardware capture. Ordinary firmware builds consume the checked-in native assets.
