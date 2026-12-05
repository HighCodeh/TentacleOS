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


"""Exercise production uhf ABI permissions, ownership, snapshot and CSV errors."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[3]
TESTS = Path(__file__).resolve().parent
RUNTIME = ROOT / "firmware_p4/components/Service/app_runtime"
UHF = ROOT / "firmware_p4/components/Service/uhf"
with tempfile.TemporaryDirectory(prefix="uhf-api-") as temporary:
    directory = Path(temporary)
    headers = ["esp_attr.h", "esp_err.h", "esp_log.h", "esp_timer.h", "freertos/FreeRTOS.h",
               "freertos/task.h", "host_link_local_rf.h", "led_control.h"]
    for name in headers:
        header = directory / name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.write_text('#define EXT_RAM_BSS_ATTR\n#include "thermal_usb_host_stubs.h"\n')
    binary = directory / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
                    "-fsanitize=undefined", "-fno-omit-frame-pointer",
                    "-I", str(directory), "-I", str(TESTS), "-I", str(RUNTIME),
                    "-I", str(RUNTIME / "include"), "-I", str(UHF / "include"),
                    str(TESTS / "uhf_api_host.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary), str(directory / "frame.csv")], check=True, timeout=30)
print("PASS: real uhf ABI permissions/ownership, snapshot bounds, cancellation, CSV export and I/O cleanup; UBSan")
