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

from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/uhf"
NOTICE = "\n".join("//" + line[1:] for line in Path(__file__).read_text().splitlines()[:14]) + "\n\n"

with tempfile.TemporaryDirectory(prefix="uhf-protocol-") as temporary:
    temporary = Path(temporary)
    (temporary / "esp_err.h").write_text(
        NOTICE + "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n"
        "#define ESP_ERR_INVALID_ARG 0x102\n"
    )
    (temporary / "esp_log.h").write_text(
        NOTICE + "#pragma once\n#define ESP_LOGD(tag, ...) ((void)(tag))\n"
    )
    binary = temporary / "test"
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
        "-fsanitize=undefined", "-fno-sanitize-recover=all",
        "-I" + str(temporary), "-I" + str(SERVICE / "include"),
        str(SERVICE / "uhf_protocol.c"), str(Path(__file__).with_suffix(".c")),
        "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)

print("UHF protocol: captured scans, builders, fragmentation, corruption and bounded input passed")
