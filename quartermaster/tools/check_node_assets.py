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
import base64
import re
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
native = (ROOT / "firmware_p4/components/Applications/qm_ui/qm_node_assets.c").read_text(encoding="utf-8")
web = (ROOT / "firmware_c5/components/Applications/companion_web/src/quartermaster_logos.mjs").read_text(encoding="utf-8")
for name in ("jcmk", "biscuitshop"):
    original = ROOT / "quartermaster/assets/nodes" / (name + "-logo.png")
    with Image.open(original) as image:
        alpha = image.convert("RGBA").getchannel("A").tobytes()
    match = re.search(name + r"_alpha\[\]\s*=\s*\{([^}]+)\}", native)
    if not match or bytes(map(int, re.findall(r"\d+", match[1]))) != alpha:
        raise SystemExit(name + ": native alpha mask differs from original")
    encoded = base64.b64encode(original.read_bytes()).decode("ascii")
    if "data:image/png;base64," + encoded not in web:
        raise SystemExit(name + ": WebUI PNG differs from original")
print("Original JCMK and Biscuit Shop artwork verified in native and WebUI assets")
