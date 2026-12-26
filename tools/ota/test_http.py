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

"""Run actual C5 HTTP worker/dispatcher with bounded HTTP and task fixtures."""
from pathlib import Path
import subprocess
import tempfile
from test_online import extract
ROOT = Path(__file__).resolve().parents[2]


def main():
    text = (ROOT / "firmware_c5/components/Service/ota/ota_http.c").read_text()
    protocol = (ROOT / "firmware_c5/components/Service/spi_bridge/include/spi_protocol.h").read_text()
    wire = protocol[protocol.index("#define SPI_HTTP_URL_SIZE"):protocol.index("/**\n * @brief SPI message types.")]
    declarations = text[text.index("#define HTTP_BUFFER_SIZE"):text.index("bool ota_http_is_active(")]
    functions = "\n".join(extract(text, signature) for signature in (
        "bool ota_http_is_active(", "static bool cancelled(", "static void download(", "uint8_t ota_http_dispatch("))
    fixture = (ROOT / "tools/ota/test_http_fixture.c").read_text()
    with tempfile.TemporaryDirectory(prefix="highboy-http-test-") as temporary:
        work = Path(temporary)
        code = fixture.replace("/* WIRE */", wire).replace("/* DECLARATIONS */", declarations).replace("/* FUNCTIONS */", functions)
        (work / "test.c").write_text(code)
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-misleading-indentation",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        str(work / "test.c"), "-o", str(work / "test")], check=True)
        subprocess.run([str(work / "test")], check=True, timeout=30)


if __name__ == "__main__":
    main()
