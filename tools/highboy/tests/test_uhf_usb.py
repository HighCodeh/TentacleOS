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

"""Exercise native UHF USB transport ownership without a device."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
TESTS = Path(__file__).resolve().parent
SOURCE = ROOT / "firmware_p4/components/Drivers/usb_uhf"
with tempfile.TemporaryDirectory(prefix="uhf-usb-") as temporary:
    directory = Path(temporary)
    headers = ["esp_err.h", "esp_heap_caps.h", "esp_intr_alloc.h", "esp_log.h", "esp_timer.h",
               "freertos/FreeRTOS.h", "freertos/task.h", "usb/usb_host.h", "sys_prio.h"]
    for header in headers:
        target = directory / header
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text('#include "uhf_usb_host_stubs.h"\n')
    binary = directory / "test"
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
        "-fsanitize=undefined", "-fno-omit-frame-pointer",
        "-I", str(directory), "-I", str(TESTS), "-I", str(SOURCE),
        "-I", str(SOURCE / "include"), str(TESTS / "uhf_usb_host.c"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
print("PASS: captured A7 82-byte config/85 rejected variants/immutable buffer/real poll-ready path; malformed config, EP0 bounds, diagnostics, transport and teardown; UBSan")
