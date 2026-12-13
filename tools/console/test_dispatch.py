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

"""Compile the production console guard with a deterministic competing caller."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COMPONENT = ROOT / "firmware_p4/components/Service/console"
with tempfile.TemporaryDirectory() as directory:
    temp = Path(directory)
    notice = (COMPONENT / "console_dispatch.c").read_text().split("#include")[0]
    (temp / "esp_log.h").write_text(notice + "#define ESP_LOGD(tag, ...) ((void)(tag))\n")
    (temp / "esp_err.h").write_text(notice + "typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_TIMEOUT 0x107\n#define ESP_ERR_INVALID_ARG 0x102\n")
    binary = temp / "dispatch"
    subprocess.run(["clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pthread",
                    "-fsanitize=address,undefined", "-I" + str(temp),
                    "-I" + str(COMPONENT / "include"),
                    str(COMPONENT / "console_dispatch.c"),
                    str(ROOT / "tools/console/test_dispatch.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
