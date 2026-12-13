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

"""Exercise native profile dispatch and bounded SD/PSRAM lifetime with loader fakes."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/nfc_profile"

with tempfile.TemporaryDirectory(prefix="nfc-profile-") as directory:
    temp = Path(directory)
    headers = {
        "esp_err.h": """#pragma once
 typedef int esp_err_t;
 #define ESP_OK 0
 #define ESP_FAIL -1
 #define ESP_ERR_INVALID_ARG -2
 #define ESP_ERR_NOT_SUPPORTED -3
 #define ESP_ERR_INVALID_STATE -4
 #define ESP_ERR_NO_MEM -5
 #define ESP_ERR_INVALID_RESPONSE -6
 #define ESP_ERR_NOT_FOUND -7
 #define ESP_ERR_INVALID_SIZE -8
""",
        "highboy_nfc_compat.h": """#pragma once
 typedef enum {HB_PROTO_MF_CLASSIC, HB_PROTO_MF_PLUS, HB_PROTO_MF_ULTRALIGHT,
 HB_PROTO_ISO15693, HB_PROTO_OTHER, HB_PROTO_SLIX} hb_nfc_protocol_t;
""",
        "esp_heap_caps.h": """#pragma once
 #include <stddef.h>
 #define MALLOC_CAP_SPIRAM 1
 #define MALLOC_CAP_8BIT 2
 void *heap_caps_calloc(size_t, size_t, unsigned);
""",
        "esp_log.h": "#define ESP_LOGE(tag,...) ((void)(tag))\n",
        "vfs_sdcard.h": "#include <stdbool.h>\nbool vfs_sdcard_try_acquire(void);\nvoid vfs_sdcard_release(void);\n",
        "nfc_flipper_file.h": """#pragma once
 #include <stdint.h>
 #include "esp_err.h"
 typedef struct {uint8_t uid[10],uid_len,atqa[2],sak; uint8_t blocks[4096];} mfc_emu_card_data_t;
 esp_err_t nfc_flipper_file_load_classic_dump(const char *,mfc_emu_card_data_t *);
""",
        "nfc_plus_file.h": """#pragma once
 #include <stdint.h>
 #include "esp_err.h"
 typedef struct {struct {uint8_t uid[10],uid_len,atqa[2],sak;} identity;} nfc_plus_file_t;
 esp_err_t nfc_plus_file_load(const char *, nfc_plus_file_t *);
""",
        "nfc_t2t_file.h": """#pragma once
 #include <stdint.h>
 #include "esp_err.h"
 typedef struct {struct {uint8_t uid[10],uid_len;} config;} nfc_t2t_file_t;
 esp_err_t nfc_t2t_file_load(const char *,nfc_t2t_file_t *);
""",
        "nfc_v_file.h": """#pragma once
 #include <stdint.h>
 #include "esp_err.h"
 typedef struct {uint8_t uid[8];} iso15693_listener_card_t;
 esp_err_t nfc_v_file_load(const char *,iso15693_listener_card_t *);
""",
    }
    notice = (SERVICE / "nfc_profile.c").read_text().split("#include")[0]
    for name, content in headers.items():
        (temp / name).write_text(notice + content)
    profiles = temp / "profiles"
    profiles.mkdir()
    for index in range(8):
        (profiles / f"match{index}.nfc").write_text("fixture")
    for index in range(18):
        (profiles / f"ignored{index}.txt").write_text("fixture")
    (profiles / "bad.nfc").write_text("malformed fixture")
    (profiles / "other.nfc").write_text("other UID fixture")
    (profiles / "directory.nfc").mkdir()
    binary = temp / "test-profile"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", f'-DNFC_PROFILE_DIRECTORY="{profiles}"', "-I", str(temp),
                    "-I", str(SERVICE / "include"),
                    str(SERVICE / "nfc_profile.c"),
                    str(ROOT / "tools/nfc_api/test_profile_inspect.c"),
                    "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
