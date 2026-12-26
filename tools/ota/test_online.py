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

"""Exercise production OTA parsing, transport retries and on-disk integrity with native fixtures."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Service/ota/ota_online.c"


def extract(text, signature):
    pattern = r"\s+".join(re.escape(part) for part in signature.split())
    match = re.search(pattern, text)
    assert match is not None, signature
    start = match.start()
    cursor = text.index("{", start) + 1
    depth = 1
    # Function boundaries in these sources are at column zero.
    end = text.index("\n}", cursor) + 2
    return text[start:end]


def main():
    text = SOURCE.read_text()
    assert "sd_is_mounted" not in text and "sd_get_free_space" not in text
    assert 'vfs_get_free_space("/sdcard", &free_bytes)' in text
    protocol = (ROOT / "firmware_p4/components/Service/spi_bridge/include/spi_protocol.h").read_text()
    wire = protocol[protocol.index("#define SPI_HTTP_URL_SIZE"):protocol.index("/**\n * @brief SPI message types.")]
    definitions = text[text.index("#define ONLINE_VERSION_PARTS"):text.index('static const char *TAG')]
    helpers = "\n".join(extract(text, signature) for signature in (
        "static esp_err_t prepare_installer_file(", "static esp_err_t compare_release(", "esp_err_t ota_online_normalize_server(", "static esp_err_t prepare_storage(", "static esp_err_t rpc(", "static bool make_url(", "static esp_err_t fetch(",
        "static cJSON *parse_json(", "static const char *string_field(", "static bool hash_field(",
        "static bool number_equals(", "static bool unique_keys(", "static esp_err_t verify_image(", "static esp_err_t migration_power("))
    with tempfile.TemporaryDirectory(prefix="highboy-online-test-") as temporary:
        work = Path(temporary)
        fixture = (ROOT / "tools/ota/test_online_fixture.c").read_text()
        code = fixture.replace("/* WIRE */", wire).replace("/* DEFINITIONS */", definitions).replace("/* HELPERS */", helpers)
        (work / "test.c").write_text(code)
        cjson = ROOT / "tools/dependencies/build/managed_components/espressif__cjson/cJSON"
        command = ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I"+str(cjson),
                   str(work / "test.c"), str(cjson / "cJSON.c"), "-o", str(work / "test")]
        if sys.platform != "darwin":
            command.append("-lcrypto")
        subprocess.run(command, check=True)
        subprocess.run([str(work / "test")], cwd=work, check=True, timeout=30)


if __name__ == "__main__":
    main()
