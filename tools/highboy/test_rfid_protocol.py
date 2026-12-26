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

"""Compile the actual native protocol and program modules; no radio or SDK runtime."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/rfid"
NOTICE = (SERVICE / "rfid_protocol.c").read_text().split("#include", 1)[0]
with tempfile.TemporaryDirectory(prefix="rfid-protocol-") as directory:
    tmp = Path(directory)
    (tmp / "freertos").mkdir()
    errors = ["ESP_OK", "ESP_ERR_INVALID_ARG", "ESP_ERR_NO_MEM", "ESP_ERR_INVALID_STATE", "ESP_ERR_NOT_FOUND", "ESP_ERR_INVALID_SIZE", "ESP_ERR_INVALID_RESPONSE", "ESP_ERR_NOT_SUPPORTED"]
    stubs = {
        "esp_err.h": "typedef int esp_err_t;\n" + "".join(f"#define {name} {index}\n" for index, name in enumerate(errors)),
        "esp_log.h": "#define ESP_LOGD(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n",
        "esp_heap_caps.h": "#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1U\n#define MALLOC_CAP_8BIT 2U\nvoid *heap_caps_calloc(size_t,size_t,unsigned);\n",
        "freertos/FreeRTOS.h": "",
        "freertos/task.h": "void vTaskDelay(unsigned);\n",
    }
    for name, data in stubs.items():
        (tmp / name).write_text(NOTICE + data)
    flags = [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(tmp), "-I", str(SERVICE), "-I", str(SERVICE / "include"), "-I", str(ROOT / "firmware_p4/components/Drivers/lf_rfid/include")]
    subprocess.run([*flags, "-Dfree=test_free", "-c", str(SERVICE / "rfid_protocol.c"), "-o", str(tmp / "protocol.o")], check=True, timeout=60)
    sources = [SERVICE / name for name in ("rfid_bits.c", "rfid_modem.c", "rfid_program.c", "rfid_config.c")]
    sources += sorted((SERVICE / "protocols").glob("*.c"))
    subprocess.run([*flags, str(ROOT / "tools/highboy/tests/rfid_protocol_test.c"), str(tmp / "protocol.o"), *map(str, sources), "-lm", "-o", str(tmp / "test")], check=True, timeout=60)
    subprocess.run([str(tmp / "test")], check=True, timeout=60)
