# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Convert the supplied artwork to bounded LVGL assets; keep originals intact."""
from pathlib import Path
from io import BytesIO
import hashlib
import json
from PIL import Image, ImageSequence

ROOT = Path(__file__).resolve().parents[1]
ORIGINALS = ROOT / "assets" / "originals"
OUTPUT = ROOT.parent / "firmware_p4/components/Applications/qm_ui/qm_assets.c"

def c_array(name, data):
    lines = [f"static const uint8_t {name}[] = {{"]
    for offset in range(0, len(data), 24):
        lines.append("  " + ",".join(str(value) for value in data[offset:offset+24]) + ",")
    return "\n".join(lines) + "\n};\n"

def main():
    source = Image.open(ORIGINALS / "boot.gif")
    frames, durations = [], []
    for frame in ImageSequence.Iterator(source):
        frames.append(frame.convert("RGB").resize((240, 128), Image.Resampling.NEAREST))
        durations.append(frame.info.get("duration", 60))
    buffer = BytesIO()
    frames[0].save(buffer, format="GIF", save_all=True, append_images=frames[1:],
                   duration=durations, loop=0, disposal=2, optimize=False)
    boot = buffer.getvalue()
    logo = Image.open(ORIGINALS / "spyglass.png").convert("RGBA")
    logo.thumbnail((72, 72), Image.Resampling.LANCZOS)
    pixels = logo.tobytes("raw", "BGRA")
    notice = (ROOT.parents[0] / "firmware_p4/components/Drivers/pins/board_pins.c").read_text().split('#include', 1)[0]
    text = notice + '#include "lvgl.h"\n#include "qm_assets.h"\n'
    text += "#ifndef QM_STOCK_APP\n" + c_array("BOOT_BYTES", boot)
    text += 'const lv_image_dsc_t qm_boot_image = {.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RAW,.w=240,.h=128},.data_size=sizeof(BOOT_BYTES),.data=BOOT_BYTES};\n'
    text += '#endif\n' + c_array('LOGO_BYTES', pixels)
    text += f'const lv_image_dsc_t qm_spyglass_image = {{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w={logo.width},.h={logo.height},.stride={logo.width*4}}},.data_size=sizeof(LOGO_BYTES),.data=LOGO_BYTES}};\n'
    text += f'const uint32_t qm_boot_duration_ms = {sum(durations)}U;\n'
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    asset = ROOT.parent / "firmware_p4/assets/quartermaster/boot.gif"
    asset.parent.mkdir(parents=True, exist_ok=True)
    asset.write_bytes(boot)
    asset.with_name(asset.name + ".license").write_text(notice.rstrip()+"\n", encoding="utf-8", newline="\n")
    manifest = {"source_frames":len(frames), "duration_ms":sum(durations), "frame_durations_ms":durations,
                "display_size":[240,128], "gif_bytes":len(boot),
                "originals":{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in ORIGINALS.iterdir() if p.suffix in (".gif", ".png")}}
    (ROOT / "assets" / "manifest.json").write_text(json.dumps(manifest, indent=2)+"\n", encoding="utf-8", newline="\n")
    print(json.dumps({k:manifest[k] for k in ("source_frames","duration_ms","gif_bytes")}))

if __name__ == "__main__":
    main()
