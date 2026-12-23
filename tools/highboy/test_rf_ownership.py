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

"""Exercise production RF frontend ownership with explicit host fakes."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        if source[end] == "{":
            depth += 1
        elif source[end] == "}":
            depth -= 1
        end += 1
    return source[start:end]


def main():
    core = (ROOT / "firmware_p4/components/Drivers/st25r3916/st25r3916_core.c").read_text()
    hal = (ROOT / "firmware_p4/components/Drivers/st25r3916/hal/hb_nfc_spi.c").read_text()
    frontend = (ROOT / "firmware_p4/components/Drivers/rf_frontend/rf_frontend.c").read_text()
    # Hardware and scheduling are faked; the lock is a real host mutex.
    common = (ROOT / "tools/highboy/tests/rf_ownership_test.c").read_text()
    core_functions = "\n".join(function(core, signature) for signature in (
        "esp_err_t st25r3916_core_field_off(void)",
        "esp_err_t st25r3916_core_field_on(void)",
        "esp_err_t st25r3916_core_deinit(void)",
    ))
    source = common.replace("/* FRONTEND */", frontend).replace(
        "/* HAL */", function(hal, "esp_err_t hb_nfc_spi_reg_write(uint8_t addr, uint8_t value)"))
    source = source.replace("/* CORE */", core_functions)
    with tempfile.TemporaryDirectory(prefix="highboy-rf-test-") as temporary:
        directory = Path(temporary)
        for header in ("esp_err.h", "esp_log.h", "freertos/FreeRTOS.h", "freertos/task.h"):
            target = directory / header
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(frontend.split("#include", 1)[0] +
                              "/* Host interfaces supplied by the harness. */\n")
        harness = directory / "test.c"
        harness.write_text(source)
        executable = directory / "test"
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
                        "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-pthread", "-I", str(directory),
                        "-I", str(ROOT / "firmware_p4/components/Drivers/rf_frontend/include"),
                        str(harness), "-o", str(executable)], check=True, timeout=60)
        subprocess.run([str(executable)], check=True, timeout=30)


if __name__ == "__main__":
    main()
