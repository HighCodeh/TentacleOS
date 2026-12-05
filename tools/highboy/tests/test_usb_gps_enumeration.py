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

"""Exercise the GPS host configuration against the resolved SDK enumeration policy."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
DRIVER = ROOT / "firmware_p4/components/Drivers/usb_gps/usb_gps.c"
ENUMERATOR = ROOT / "firmware_p4/managed_components/espressif__usb/src/enum.c"


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


driver = DRIVER.read_text()
enumerator = ENUMERATOR.read_text()
callback = function(driver, "static bool allow_enumeration(")
configuration = re.search(r"usb_host_config_t config\s*=\s*\{.*?\};", driver, re.S)
assert configuration, "Production USB host configuration was not found"
selection = function(enumerator, "static esp_err_t select_active_configuration(")
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef void *usb_device_handle_t;
typedef struct { uint16_t idVendor, idProduct; uint8_t bNumConfigurations; } usb_device_desc_t;
typedef bool (*usb_host_enum_filter_cb_t)(const usb_device_desc_t *, uint8_t *);
typedef struct { int intr_flags; usb_host_enum_filter_cb_t enum_filter_cb; } usb_host_config_t;
#define ESP_OK 0
#define ESP_INTR_FLAG_LEVEL1 1
#define ENUM_DEFAULT_CONFIGURATION_VALUE 1
#define ENUM_CANCEL_REASON_FILTER_REJECTED 2
#define ESP_ERROR_CHECK(call) assert((call) == ESP_OK)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
static struct {
 struct { usb_host_enum_filter_cb_t enum_filter_cb; } constant;
 struct { usb_device_handle_t dev_hdl; int cancel_reason, node_uid;
          struct { uint8_t bConfigurationValue; } dev_params; } single_thread;
} driver_fixture, *p_enum_driver = &driver_fixture;
static usb_device_desc_t descriptor;
static bool canceled;
#if ENABLE_ENUM_FILTER_CALLBACK
static int usbh_dev_get_desc(usb_device_handle_t device, const usb_device_desc_t **out) {
 (void)device; *out = &descriptor; return ESP_OK;
}
static void enum_cancel(int node) { (void)node; canceled = true; }
#endif
"""
main = r"""
static void run(usb_host_enum_filter_cb_t callback, bool expect_cancel) {
 memset(&driver_fixture, 0, sizeof(driver_fixture)); canceled = false;
 driver_fixture.constant.enum_filter_cb = callback;
 assert(select_active_configuration() == ESP_OK);
 assert(canceled == expect_cancel);
 if (expect_cancel) {
  assert(driver_fixture.single_thread.cancel_reason == ENUM_CANCEL_REASON_FILTER_REJECTED);
 } else assert(driver_fixture.single_thread.dev_params.bConfigurationValue == 1);
}
int main(void) {
 usb_host_config_t config = production_config();
 assert(config.enum_filter_cb != NULL);
 descriptor = (usb_device_desc_t){.idVendor=0x1546, .idProduct=0x01a7, .bNumConfigurations=1};
 run(NULL, ENABLE_ENUM_FILTER_CALLBACK != 0); // Reproduce the original failure.
 run(config.enum_filter_cb, false);          // Same device now passes enumeration.
 descriptor = (usb_device_desc_t){.idVendor=0x046d, .idProduct=0xc077, .bNumConfigurations=1};
 run(config.enum_filter_cb, false);          // Discovery may observe non-GPS devices.
 puts("PASS: SDK NULL-filter failure reproduced; production GPS configuration enumerates devices");
}
"""
with tempfile.TemporaryDirectory(prefix="gps-enumeration-") as temporary:
    source = Path(temporary) / "enumeration.c"
    notice = DRIVER.read_text().split("#include", 1)[0]
    source.write_text(notice + fixture + callback + "\n" + selection +
                      "\nstatic usb_host_config_t production_config(void) {\n" +
                      configuration[0] + "\nreturn config;\n}\n" + main)
    for enabled in (0, 1):
        binary = Path(temporary) / f"enumeration-{enabled}"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined",
                        f"-DENABLE_ENUM_FILTER_CALLBACK={enabled}", str(source), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=10)
