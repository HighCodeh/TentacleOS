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

"""Offline regression for C5 EUI-64 writes and console BLE relay initialization.

ESP-IDF v6.1 esp_mac.h documents esp_efuse_mac_get_default as eight bytes on
SOC_IEEE802154_SUPPORTED. mac_addr.c insert_mac_ext_into_mac writes indices5..7.
The canary below makes that SDK contract deterministic without undefined access
or hardware. Production MAC initialization blocks and console function are
extracted from their real sources, then compiled under UBSan.
"""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
GATT_FILES = [ROOT / "firmware_c5/components/Service" / component / name
              for component, name in (("host_link", "host_link_gatt.c"),
                                      ("meshcore", "meshcore_gatt.c"))]
CONSOLE = ROOT / "firmware_p4/components/Service/console/commands/cmd_hostlink.c"
NOTICE = GATT_FILES[0].read_text().split("#include")[0]


def compile_run(source):
    with tempfile.TemporaryDirectory(prefix="gatt-mac-") as temp:
        path = Path(temp)
        (path / "test.c").write_text(NOTICE + source)
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
            "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined",
            "-fno-sanitize-recover=all", str(path / "test.c"), "-o", str(path / "test")],
            check=True, timeout=30)
        subprocess.run([str(path / "test")], check=True, timeout=5)


class GattMacTests(unittest.TestCase):
    def test_six_byte_mac_uses_typed_api_and_checks_failure(self):
        blocks = []
        for index, file in enumerate(GATT_FILES):
            source = file.read_text()
            start = source.index("  uint8_t mac[6] = {0};")
            end = source.index("  ret = nimble_port_init();", start)
            block = source[start:end].replace("uint8_t mac[6] = {0};", r'''
struct { uint8_t bytes[8]; } guarded = {{0, 0, 0, 0, 0, 0, 0xA5, 0x5A}};
uint8_t *mac = guarded.bytes;''')
            blocks.append(f"static int production_{index}(const char *name_prefix) {{\n"
                          "int ret;\n" + block +
                          "assert(guarded.bytes[6] == 0xA5 && guarded.bytes[7] == 0x5A);\n"
                          "return 0;\n}\n")
        compile_run(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ESP_OK 0
#define ESP_MAC_WIFI_STA 1
#define ESP_LOGE(...) ((void)0)
static int fail_mac, typed_calls, legacy_calls;
static char s_device_name[32];
static const uint8_t factory[6] = {0x44, 0xBD, 0x8D, 0xBF, 0xCE, 0x4C};
static int esp_read_mac(uint8_t *mac, int type) {
    assert(type == ESP_MAC_WIFI_STA); typed_calls++;
    if (fail_mac) return 7;
    memcpy(mac, factory, sizeof(factory)); return ESP_OK;
}
static int esp_efuse_mac_get_default(uint8_t *mac) {
    /* SDK EUI-64 insertion: copy factory[3..5] to output[5..7]. */
    legacy_calls++;
    memcpy(mac, factory, sizeof(factory));
    uint8_t tail[3]; memcpy(tail, mac + 3, 3);
    mac[3] = 0xFF; mac[4] = 0xFF; memcpy(mac + 5, tail, 3);
    return ESP_OK;
}
''' + "\n".join(blocks) + r'''
int main(void) {
    uint8_t guarded[8] = {0, 0, 0, 0, 0, 0, 0xA5, 0x5A};
    assert(esp_efuse_mac_get_default(guarded) == 0);
    assert(guarded[6] == 0xCE && guarded[7] == 0x4C);
    assert(guarded[4] == 0xFF && guarded[5] == 0xBF);
    assert(production_0("Tentacle") == 0);
    assert(strcmp(s_device_name, "Tentacle-CE4C") == 0);
    assert(production_1("MeshCore") == 0);
    assert(strcmp(s_device_name, "MeshCore-CE4C") == 0);
    fail_mac = 1; strcpy(s_device_name, "unchanged");
    assert(production_0("Tentacle") == 7);
    assert(strcmp(s_device_name, "unchanged") == 0);
    assert(production_1("MeshCore") == 7);
    assert(strcmp(s_device_name, "unchanged") == 0);
    assert(typed_calls == 4 && legacy_calls == 1);
    return 0;
}
''')

    def test_console_initializes_relay_before_start_and_propagates_errors(self):
        source = CONSOLE.read_text()
        start = source.index("static int subcmd_ble(")
        end = source.index("static int cmd_hostlink(", start)
        compile_run(r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
static int init_error, start_error, initialized, starts, stops;
static int host_link_ble_init(void) {
    if (init_error) return init_error;
    initialized = 1; return 0;
}
static int host_link_ble_start(void) {
    assert(initialized); starts++; return start_error;
}
static int host_link_ble_stop(void) { stops++; return 0; }
static const char *esp_err_to_name(int error) { (void)error; return "fixture-error"; }
''' + source[start:end] + r'''
int main(void) {
    char *on[] = {"ble", "on"}, *off[] = {"ble", "off"};
    assert(subcmd_ble(2, on) == 0 && initialized && starts == 1);
    assert(subcmd_ble(2, on) == 0 && starts == 2);
    initialized = 0; init_error = 7;
    assert(subcmd_ble(2, on) == 1 && starts == 2 && !initialized);
    init_error = 0; start_error = 8;
    assert(subcmd_ble(2, on) == 1 && starts == 3);
    assert(subcmd_ble(2, off) == 0 && stops == 1);
    assert(subcmd_ble(1, on) == 1 && starts == 3);
    return 0;
}
''')


if __name__ == "__main__":
    unittest.main()
