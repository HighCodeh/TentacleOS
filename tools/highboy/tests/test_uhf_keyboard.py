#!/usr/bin/env python3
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

"""Exercise the production bounded keyboard decoder without USB hardware."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "firmware_p4/components/Service/uhf"
with tempfile.TemporaryDirectory(prefix="uhf-keyboard-") as temporary:
    binary = Path(temporary) / "test"
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
        "-fsanitize=undefined", "-fno-omit-frame-pointer",
        "-I", str(SOURCE / "include"), str(SOURCE / "uhf_keyboard.c"),
        str(Path(__file__).with_name("uhf_keyboard_host.c")), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
print("PASS: held-key suppression, framing, loss boundaries, rollover, modifiers, overflow and keypad; UBSan")
