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

"""Compile and exercise the production LSM164X stream parser against real capture bytes."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "firmware_p4/components/Service/thermal"
TESTS = Path(__file__).resolve().parent

with tempfile.TemporaryDirectory(prefix="thermal-parser-") as temporary:
    binary = Path(temporary) / "thermal_parser_test"
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
        "-fsanitize=undefined", "-fno-omit-frame-pointer",
        "-I", str(SOURCE / "include"), str(SOURCE / "thermal_parser.c"),
        str(TESTS / "thermal_parser_host.c"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary), str(TESTS / "fixtures/lsm164x_460800_frames.bin")], check=True, timeout=30)
print("PASS: real frames, all chunk boundaries, checksum/footer/length rejection, resync, reset, noise; UBSan")
