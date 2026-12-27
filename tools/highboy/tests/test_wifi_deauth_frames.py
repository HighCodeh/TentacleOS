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

"""Regression tests for the deauther frame-type cycling contract."""

from pathlib import Path
import os
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "firmware_c5/components/Applications/wifi/wifi_deauther.c"
CONFIG = ROOT / "firmware_p4/components/Service/storage_api/tos_config.c"
SYNC = ROOT / "firmware_p4/components/Service/spi_bridge/config_sync.c"
P4_HEADER = ROOT / "firmware_p4/components/Applications/wifi/include/wifi_deauther.h"
C5_HEADER = ROOT / "firmware_c5/components/Applications/wifi/include/wifi_deauther.h"
ATTACK_UI = ROOT / "firmware_p4/components/Applications/ui/screens/wifi/wifi_attack_ui.c"
HOST_CC = os.environ.get("HIGHBOY_HOST_CC", "/usr/bin/cc")


def test_auto_sequence_compiles_and_cycles():
    source = SOURCE.read_text(encoding="utf-8")
    match = re.search(
        r"static wifi_deauther_frame_type_t\s+resolve_deauth_frame_type\([^;]+\) \{.*?\n\}\n",
        source,
        re.DOTALL,
    )
    assert match is not None

    fixture = f"""
#include <assert.h>
#include <stdint.h>
typedef enum {{
  WIFI_DEAUTHER_TYPE_INVALID_AUTH = 0,
  WIFI_DEAUTHER_TYPE_INACTIVITY,
  WIFI_DEAUTHER_TYPE_CLASS3,
  WIFI_DEAUTHER_TYPE_AUTO,
}} wifi_deauther_frame_type_t;
{match.group(0)}
int main(void) {{
  assert(resolve_deauth_frame_type(WIFI_DEAUTHER_TYPE_AUTO, 0) ==
         WIFI_DEAUTHER_TYPE_INVALID_AUTH);
  assert(resolve_deauth_frame_type(WIFI_DEAUTHER_TYPE_AUTO, 1) ==
         WIFI_DEAUTHER_TYPE_INACTIVITY);
  assert(resolve_deauth_frame_type(WIFI_DEAUTHER_TYPE_AUTO, 2) ==
         WIFI_DEAUTHER_TYPE_CLASS3);
  assert(resolve_deauth_frame_type(WIFI_DEAUTHER_TYPE_AUTO, 3) ==
         WIFI_DEAUTHER_TYPE_INVALID_AUTH);
  assert(resolve_deauth_frame_type(WIFI_DEAUTHER_TYPE_AUTO, 10) ==
         WIFI_DEAUTHER_TYPE_INACTIVITY);
  assert(resolve_deauth_frame_type(WIFI_DEAUTHER_TYPE_CLASS3, 10) ==
         WIFI_DEAUTHER_TYPE_CLASS3);
  return 0;
}}
"""
    with tempfile.TemporaryDirectory(prefix="wifi-deauth-frames-") as directory:
        c_file = Path(directory) / "test.c"
        binary = Path(directory) / "test"
        c_file.write_text(fixture, encoding="utf-8")
        subprocess.run(
            [HOST_CC, "-std=c11", "-Wall", "-Wextra", "-Werror", str(c_file), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)


def test_paired_headers_and_native_selection():
    p4 = P4_HEADER.read_text(encoding="utf-8")
    c5 = C5_HEADER.read_text(encoding="utf-8")
    assert "WIFI_DEAUTHER_TYPE_AUTO" in p4
    assert p4[p4.index("typedef enum"):p4.index("} wifi_deauther_frame_type_t;")] == c5[
        c5.index("typedef enum"):c5.index("} wifi_deauther_frame_type_t;")
    ]
    assert "#define DEAUTH_FRAME_TYPE WIFI_DEAUTHER_TYPE_AUTO" in ATTACK_UI.read_text(
        encoding="utf-8"
    )


def test_configured_type_is_authoritative_for_all_entry_points():
    source = SOURCE.read_text(encoding="utf-8")
    config = CONFIG.read_text(encoding="utf-8")
    sync = SYNC.read_text(encoding="utf-8")
    assert "get_configured_frame_type()" in source
    assert source.count("get_configured_frame_type()") >= 5
    assert '"deauth_type"' in config
    assert 'cJSON_AddNumberToObject(root, "deauth_type", wifi.deauth_type)' in sync
    assert '"deauth_type": 3' in (ROOT / "firmware_p4/assets/config/wifi/wifi_ap.conf").read_text(
        encoding="utf-8"
    )


def test_capture_tx_uses_prepared_type_without_storage_io():
    source = SOURCE.read_text(encoding="utf-8")
    prepare_start = source.index("void wifi_deauther_prepare_capture(void)")
    tx_start = source.index("esp_err_t wifi_deauther_send_capture_frame(")
    tx_end = source.index("void wifi_deauther_send_raw_frame(", tx_start)
    prepare = source[prepare_start:tx_start]
    tx = source[tx_start:tx_end]
    sniffer = (ROOT / "firmware_c5/components/Applications/wifi/wifi_sniffer.c").read_text(
        encoding="utf-8"
    )
    assert "get_configured_frame_type()" in prepare
    assert "get_configured_frame_type()" not in tx
    assert "storage_assets_load_file" not in tx
    assert "cJSON_" not in tx
    assert sniffer.index("wifi_deauther_prepare_capture();") < sniffer.index(
        "wifi_service_start_channel_hopping();"
    )
    assert "wifi_deauther_finish_capture();" in sniffer
    assert '"deauth_type": 3' in (ROOT / "firmware_c5/assets/config/wifi/wifi_ap.conf").read_text(
        encoding="utf-8"
    )


if __name__ == "__main__":
    test_auto_sequence_compiles_and_cycles()
    test_paired_headers_and_native_selection()
    test_configured_type_is_authoritative_for_all_entry_points()
    test_capture_tx_uses_prepared_type_without_storage_io()
    print("PASS: deauth AUTO cycles concrete frame types and preserves paired headers")
