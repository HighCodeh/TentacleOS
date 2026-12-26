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

"""Run the real C5 migration worker and dispatcher with flash/RTOS boundary fixtures."""
from pathlib import Path
import subprocess
import tempfile
from test_online import extract
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_c5/components/Service/ota/ota_migration_rpc.c").read_text()
protocol = (ROOT / "firmware_c5/components/Service/spi_bridge/include/spi_protocol.h").read_text()
wire = protocol[protocol.index("#define SPI_HTTP_URL_SIZE"):protocol.index("/**\n * @brief SPI message types.")]
definitions = source[source.index("#define MIGRATION_RPC_STACK"):source.index("bool ota_migration_rpc_is_active(")]
functions = "\n".join(extract(source, signature) for signature in (
    "bool ota_migration_rpc_is_active(", "static void worker(", "uint8_t ota_migration_rpc_dispatch("))
with tempfile.TemporaryDirectory(prefix="highboy-migration-rpc-") as temporary:
    work = Path(temporary)
    (work / "esp_err.h").write_text("typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_TIMEOUT 0x107\n")
    fixture = (ROOT / "tools/ota/test_migration_rpc.c").read_text()
    (work / "test.c").write_text(fixture.replace("/* WIRE */", wire).replace("/* DECLARATIONS */", definitions).replace("/* FUNCTIONS */", functions))
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-misleading-indentation", "-fsanitize=address,undefined",
                    "-I", str(work), "-I", str(ROOT / "common/ota_recovery"),
                    str(work / "test.c"), "-o", str(work / "test")], check=True)
    subprocess.run([str(work / "test")], check=True, timeout=30)
