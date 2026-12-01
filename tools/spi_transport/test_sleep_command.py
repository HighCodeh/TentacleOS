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

"""Verify the production command lock contract during coordinated deep sleep."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
source = (ROOT / "firmware_p4/components/Service/spi_bridge/spi_bridge.c").read_text()
mapper = source[source.index("static esp_err_t status_to_err("):source.index("// Public functions")]
command = source[source.index("static esp_err_t send_command("):source.index("static esp_err_t decode_ethernet_reply(")]
fixture = (HERE / "test_sleep_command.c").read_text().replace("/* PRODUCTION */", mapper + command)
with tempfile.TemporaryDirectory(prefix="sleep-command-") as directory:
    path = Path(directory)
    (path / "test.c").write_text(fixture)
    subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", str(ROOT / "tools/mqtt/fixtures"),
                    "-I", str(ROOT / "firmware_p4/components/Service/spi_bridge/include"),
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=30)
