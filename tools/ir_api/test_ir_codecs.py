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

"""Exercise production IR codecs with independent vectors; never opens hardware."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
IR = ROOT / "firmware_p4/components/Service/ir"


def main():
    with tempfile.TemporaryDirectory(prefix="tos-ir-codecs-") as temporary:
        tmp = Path(temporary)
        (tmp / "esp_log.h").write_text(
            "#define ESP_LOGE(tag, ...) ((void)(tag))\n"
            "#define ESP_LOGW(tag, ...) ((void)(tag))\n"
            "#define ESP_LOGD(tag, ...) ((void)(tag))\n")
        command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11",
                   "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
                   "-g", "-fno-sanitize-recover=all"]
        sanitizers = os.environ.get("IR_TEST_SANITIZERS", "address,undefined")
        if sanitizers:
            command.append("-fsanitize=" + sanitizers)
        for include in (tmp, ROOT / "tools/ir_api/fixtures", IR / "include"):
            command += ["-I", str(include)]
        command += [str(ROOT / "tools/ir_api/test_ir_codecs.c")]
        command += [str(source) for source in sorted(IR.glob("ir_protocol*.c"))]
        command += ["-o", str(tmp / "test")]
        subprocess.run(command, check=True, timeout=60)
        subprocess.run([str(tmp / "test")], check=True, timeout=30)


if __name__ == "__main__":
    main()
