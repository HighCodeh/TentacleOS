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

"""Exercise real NFC emulation busy loops; a yield is not a blocking scheduler delay."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Applications/nfc/nfc_protocol_service.c"


def block(text, start):
    opening = text.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


def main():
    text = SOURCE.read_text()
    production = []
    definitions = re.findall(r"^#define (?:PROTOCOL_LISTENER_YIELD_MS|UL_LISTENER_YIELD_MS)\s+.+$", text, re.M)
    production.extend(definitions)
    helper = "static void emulation_yield("
    if helper in text:
        production.append(block(text, text.index(helper)))
    for name in ("emulate_desfire", "emulate_t4t", "emulate_ntag4xx", "emulate_felica"):
        function = block(text, text.index("static esp_err_t " + name + "("))
        loop_start = function.index("while (error == ESP_OK && !cancel_requested())")
        declarations = re.findall(r"TickType_t\s+\w+\s*=\s*xTaskGetTickCount\(\);", function[:loop_start])
        loop = block(function, loop_start)
        production.append("static esp_err_t run_" + name + "(void) {\n  esp_err_t error = ESP_OK;\n" +
                          "\n".join(declarations) + "\n" + loop + "\nreturn error;\n}")
    fixture = Path(__file__).with_suffix(".c").read_text().replace("/* PRODUCTION */", "\n".join(production))
    failed = False
    with tempfile.TemporaryDirectory(prefix="nfc-emulation-scheduler-") as temporary:
        directory = Path(temporary)
        source = directory / "test.c"
        source.write_text(fixture)
        for tick_ms in (1, 10, 100):
            binary = directory / "test"
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-function", "-fsanitize=" + os.environ.get("NFC_TEST_SANITIZERS", "address,undefined"),
                            "-fno-sanitize-recover=all", f"-DTEST_TICK_MS={tick_ms}U", str(source), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], timeout=15)
            failed |= result.returncode != 0
    raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
