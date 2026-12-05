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


"""Run production USB teardown with simulated late CDC callbacks and failures."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
TESTS = Path(__file__).resolve().parent
SOURCE = ROOT / "firmware_p4/components/Drivers/usb_thermal"
HEADERS = ["esp_err.h", "esp_heap_caps.h", "esp_log.h", "freertos/FreeRTOS.h",
           "freertos/queue.h", "freertos/task.h", "usb/usb_host.h",
           "usb/cdc_acm_host.h", "usb/vcp_ch34x.h", "sys_prio.h"]
with tempfile.TemporaryDirectory(prefix="thermal-usb-") as temporary:
    directory = Path(temporary)
    for name in HEADERS:
        header = directory / name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.write_text('#include "thermal_usb_host_stubs.h"\n')
    binary = directory / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
                    "-fsanitize=undefined", "-fno-omit-frame-pointer",
                    "-I", str(directory), "-I", str(TESTS), "-I", str(SOURCE),
                    "-I", str(SOURCE / "include"), str(TESTS / "thermal_usb_lifecycle_host.c"),
                    "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
print("PASS: production USB teardown, deferred CDC drain, close errors, host busy, restart quarantine; UBSan")
