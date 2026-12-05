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

"""Exercise production filter settings with the existing SPI/GPIO driver fixture."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DRIVER = ROOT / "firmware_p4/components/Drivers/cc1101"


def main():
    with tempfile.TemporaryDirectory(prefix="cc1101-filter-") as temporary:
        temporary = Path(temporary)
        (temporary / "esp_err.h").write_text("""#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
""")
        for name in ("driver/gpio.h", "esp_heap_caps.h", "esp_log.h", "esp_timer.h",
                     "freertos/FreeRTOS.h", "freertos/task.h", "rom/ets_sys.h",
                     "pin_def.h", "spi.h", "esp_check.h"):
            path = temporary / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('#include "radio_platform.h"\n')
        (temporary / "esp_timer.h").write_text(
            '#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n')
        sanitizers = os.environ.get("SUBGHZ_TEST_SANITIZERS", "address,undefined")
        command = [*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra",
                   "-Werror", "-Wno-unused-parameter", "-Wno-unused-function",
                   f"-fsanitize={sanitizers}", "-fno-sanitize-recover=all", "-pthread",
                   "-DCC1101_TEST_FILTER_BANDWIDTH"]
        for folder in (temporary, HERE / "fixtures", DRIVER / "include"):
            command.extend(["-I", str(folder)])
        for flags in ([], ["-DCONFIG_HIGHBOY_BOARD_V203=1"]):
            binary = temporary / "test_filter"
            subprocess.run([*command, *flags, str(DRIVER / "cc1101_config.c"),
                            str(HERE / "test_radio.c"), "-lm", "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)
        print(f"PASS: generic and V2.03 board fixtures; sanitizers={sanitizers}")


if __name__ == "__main__":
    main()
