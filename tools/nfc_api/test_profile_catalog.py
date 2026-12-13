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

"""Catalog worker ownership, stale tickets and cancellation without hardware."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/nfc_profile"
with tempfile.TemporaryDirectory(prefix="nfc-catalog-") as directory:
    temp = Path(directory)
    (temp / "freertos").mkdir()
    headers = {
        "esp_err.h": """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG -1
#define ESP_ERR_INVALID_STATE -2
#define ESP_ERR_NO_MEM -3
""",
        "highboy_nfc_compat.h": "#pragma once\ntypedef int hb_nfc_protocol_t;\n",
        "esp_heap_caps.h": """#pragma once
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_calloc(size_t,size_t,unsigned);
""",
        "esp_log.h": "#define ESP_LOGE(tag,...) ((void)(tag))\n",
        "freertos/FreeRTOS.h": """#pragma once
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define pdPASS 1
""",
        "freertos/task.h": """#pragma once
int xTaskCreatePinnedToCore(void (*)(void *),const char *,unsigned,void *,unsigned,void *,unsigned);
void vTaskDelete(void *);
""",
        "sys_prio.h": "#define SYS_PRIO_SERVICE_LO 4\n#define SYS_CORE_RADIO 0\n",
    }
    notice = (SERVICE / "nfc_profile_catalog.c").read_text().split("#include")[0]
    for name, content in headers.items():
        (temp / name).write_text(notice + content)
    binary = temp / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-I", str(temp),
                    "-I", str(SERVICE / "include"),
                    str(SERVICE / "nfc_profile_catalog.c"),
                    str(ROOT / "tools/nfc_api/test_profile_catalog.c"),
                    "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
