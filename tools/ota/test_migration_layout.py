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

"""Exercise the production migration layout validator with SDK boundary fixtures."""
from pathlib import Path
import subprocess
import tempfile
from test_online import extract
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "common/ota_recovery/ota_migration.c").read_text()
code = "\n".join(extract(source, signature) for signature in (
    "static esp_err_t validate_layout(", "esp_err_t ota_migration_validate("))
with tempfile.TemporaryDirectory(prefix="highboy-layout-test-") as temporary:
    work = Path(temporary)
    (work / "esp_err.h").write_text("typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_ARG 0x102\n#define ESP_ERR_INVALID_STATE 0x103\n#define ESP_ERR_NO_MEM 0x101\n#define ESP_ERR_NOT_SUPPORTED 0x106\n#define ESP_ERR_NOT_FOUND 0x105\n#define ESP_ERR_INVALID_CRC 0x109\n#define ESP_ERR_INVALID_SIZE 0x104\n")
    (work / "test.c").write_text((ROOT / "tools/ota/test_migration_layout.c").read_text().replace("/* VALIDATOR */", code))
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-I", str(work), "-I", str(ROOT / "common/ota_recovery"),
                    str(work / "test.c"), str(ROOT / "common/ota_recovery/ota_recovery.c"),
                    str(ROOT / "common/ota_recovery/ota_relocation.c"), "-o", str(work / "test")], check=True)
    subprocess.run([str(work / "test")], check=True)
