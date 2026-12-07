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

"""Inject power interruption into the production sparse data relocation engine."""
import pathlib
import subprocess
import tempfile
from test_online import extract

ROOT = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="highboy-recovery-test-") as directory:
    folder = pathlib.Path(directory)
    (folder / "esp_err.h").write_text("typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_ARG 0x102\n#define ESP_ERR_INVALID_STATE 0x103\n#define ESP_ERR_INVALID_CRC 0x109\n#define ESP_ERR_NOT_SUPPORTED 0x106\n#define ESP_ERR_NO_MEM 0x101\n#define ESP_ERR_INVALID_SIZE 0x104\n")
    source = (ROOT / "common/ota_recovery/ota_migration.c").read_text()
    fixture = (ROOT / "tools/ota/test_relocation.c").read_text()
    fixture = fixture.replace("/* EARLY_RECOVERY */", extract(source, "esp_err_t ota_migration_startup("))
    (folder / "test.c").write_text(fixture)
    executable = folder / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-I", str(folder), "-I", str(ROOT / "common/ota_recovery"),
                    str(ROOT / "common/ota_recovery/ota_recovery.c"),
                    str(ROOT / "common/ota_recovery/ota_relocation.c"),
                    str(folder / "test.c"), "-o", str(executable)], check=True)
    subprocess.run([str(executable)], check=True)
