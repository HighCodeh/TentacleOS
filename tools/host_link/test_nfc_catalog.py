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

"""Catalog wire bounds, polling, cancellation and admission tests."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "firmware_p4/components/Service/host_link"
PROFILE = ROOT / "firmware_p4/components/Service/nfc_profile/include"
with tempfile.TemporaryDirectory(prefix="catalog-wire-") as directory:
    temp = Path(directory)
    headers = {
        "esp_err.h": """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG -1
#define ESP_ERR_INVALID_STATE -2
#define ESP_ERR_NO_MEM -3
const char *esp_err_to_name(int);
""",
        "highboy_nfc_compat.h": """#pragma once
typedef enum {HB_PROTO_MF_CLASSIC=6,HB_PROTO_MF_PLUS=8,HB_PROTO_MF_ULTRALIGHT=7,
HB_PROTO_ISO15693=5,HB_PROTO_SLIX=11} hb_nfc_protocol_t;
typedef struct hb_nfc_card_data hb_nfc_card_data_t;
""",
        "esp_heap_caps.h": """#pragma once
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_calloc(size_t,size_t,unsigned);
""",
        "esp_log.h": "#define ESP_LOGE(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n",
        "host_link.h": "#include <stdbool.h>\nbool host_link_operations_are_idle(void);\n",
        "led_control.h": "void led_signal_warning(void);\nvoid led_signal_error(void);\n",
        "spi_protocol.h": """#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define SPI_ID_NFC_CATALOG_START 0x1258
#define SPI_ID_NFC_CATALOG_STATUS 0x1259
#define SPI_ID_NFC_CATALOG_STOP 0x125A
""",
    }
    notice = (BASE / "host_link_nfc_catalog.c").read_text().split("#include")[0]
    for name, content in headers.items():
        (temp / name).write_text(notice + content)
    binary = temp / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-I", str(temp),
                    "-I", str(BASE / "include"), "-I", str(PROFILE),
                    str(BASE / "host_link_nfc_catalog.c"),
                    str(ROOT / "tools/host_link/test_nfc_catalog.c"),
                    "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
