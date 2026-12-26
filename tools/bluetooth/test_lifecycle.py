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

"""Run production BLE lifecycle paths with threaded host/controller fault injection."""
from pathlib import Path
import re
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract

source = (ROOT / "firmware_c5/components/Service/bluetooth/bluetooth_service.c").read_text()
start = source.index("#define BLE_ANNOUNCE_CONFIG_FILE")
end = source.index("esp_err_t bluetooth_service_init(void) {")
globals_code = source[start:end]
signatures = [
    "esp_err_t bluetooth_service_init(void)", "esp_err_t bluetooth_service_start(void)",
    "esp_err_t bluetooth_service_stop(void)", "esp_err_t bluetooth_service_deinit(void)",
    "bool bluetooth_service_is_initialized(void)", "bool bluetooth_service_is_running(void)",
    "void bluetooth_service_scan(uint32_t duration_ms)",
    "esp_err_t bluetooth_service_start_sniffer(bluetooth_service_sniffer_cb_t cb)",
    "esp_err_t bluetooth_service_start_tracker(const uint8_t *addr, bluetooth_service_tracker_cb_t cb)",
    "static void apply_scan_coexistence(struct ble_gap_disc_params *params)",
    "static esp_err_t init_locked(void)", "static esp_err_t start_locked(void)",
    "static esp_err_t stop_locked(void)", "static esp_err_t deinit_locked(void)",
    "static void on_reset(int reason)", "static void on_sync(void)",
    "static void host_task(void *param)", "static void stop_task(void *param)",
]
functions = "\n\n".join(extract(source, signature + " {") for signature in signatures)
fixture = Path(__file__).with_suffix(".c").read_text()
fixture = fixture.replace("/* GLOBALS */", globals_code).replace("/* FUNCTIONS */", functions)
with tempfile.TemporaryDirectory(prefix="highboy-ble-lifecycle-") as tmp:
    path = Path(tmp)
    (path / "test.c").write_text(fixture)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-pthread", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-Wno-unused-variable", "-Wno-unused-function",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-g",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=30)

# Exercise the real dispatcher handoff independently of the NimBLE host mock.
dispatcher = (ROOT / "firmware_c5/components/Service/spi_bridge/bt_dispatcher.c").read_text()
handoff = extract(dispatcher, "static spi_status_t apply_radio_lifecycle(spi_id_t command) {")
handoff_fixture = r"""
#include <assert.h>
#include <stdbool.h>
typedef int spi_id_t;
typedef int spi_status_t;
typedef int esp_err_t;
enum { ESP_OK, ESP_FAIL, SPI_STATUS_OK, SPI_STATUS_ERROR, SPI_STATUS_BUSY,
       SPI_ID_BT_INIT, SPI_ID_BT_START, SPI_ID_BT_STOP, SPI_ID_BT_DEINIT };
#define ESP_LOGE(...) ((void)0)
static bool owners[3], busy, session;
static int calls, result, resets;
static bool spi_bridge_async_scan_busy(void) { return busy; }
static bool session_manager_is_active(void) { return session; }
static bool meshcore_gatt_is_running(void) { return owners[0]; }
static bool host_link_gatt_is_running(void) { return owners[1]; }
static bool meshtastic_gatt_is_running(void) { return owners[2]; }
static void meshcore_gatt_stop(void) { owners[0] = false; }
static void host_link_gatt_stop(void) { owners[1] = false; }
static void meshtastic_gatt_stop(void) { owners[2] = false; }
static int run(void) {
  assert(!owners[0] && !owners[1] && !owners[2]); ++calls; return result;
}
static int bluetooth_service_init(void) { return run(); }
static int bluetooth_service_start(void) { return run(); }
static int bluetooth_service_deinit(void) { return run(); }
static void ble_hid_stack_reset(void) { ++resets; }
/* HANDOFF */
int main(void) {
  int commands[] = {SPI_ID_BT_INIT, SPI_ID_BT_START, SPI_ID_BT_STOP, SPI_ID_BT_DEINIT};
  for (int c = 0; c < 4; ++c) {
    for (int owner = 0; owner < 3; ++owner) {
      owners[owner] = true;
      busy = true;
      assert(apply_radio_lifecycle(commands[c]) == SPI_STATUS_BUSY);
      assert(owners[owner]);
      busy = false; session = true;
      assert(apply_radio_lifecycle(commands[c]) == SPI_STATUS_BUSY);
      assert(owners[owner]); session = false;
      result = ESP_OK;
      assert(apply_radio_lifecycle(commands[c]) == SPI_STATUS_OK);
      result = ESP_FAIL;
      int previous_resets = resets;
      assert(apply_radio_lifecycle(commands[c]) == SPI_STATUS_ERROR);
      assert(resets == previous_resets);
    }
  }
  assert(calls == 24 && resets == 6);
}
""".replace("/* HANDOFF */", handoff)
with tempfile.TemporaryDirectory(prefix="highboy-ble-handoff-") as tmp:
    path = Path(tmp)
    (path / "test.c").write_text(handoff_fixture)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("BLE dispatcher ownership handoff: INIT/START/STOP/DEINIT, busy and failure paths passed")

# The exclusive GATT owners must retain ownership until both teardown phases succeed.
for component, module, reset in (
    ("host_link", "host_link", "host_transport"),
    ("meshcore", "meshcore", "meshcore_transport"),
    ("meshtastic", "meshtastic", "meshtastic_transport"),
):
    text = (ROOT / f"firmware_c5/components/Service/{component}/{module}_gatt.c").read_text()
    stop = extract(text, f"void {module}_gatt_stop(void) {{")
    fixture = r"""
#include <assert.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_ERR_REM_USER_CONN_TERM 0
#define ESP_LOGE(...) ((void)0)
static bool s_is_running, s_is_connected, s_is_subscribed, s_has_stop_ack, s_has_host;
static bool s_fromnum_subscribed, s_logradio_subscribed;
static unsigned s_conn_handle;
#include <stddef.h>
#define pdMS_TO_TICKS(x) (x)
#define pdTRUE 1
#define GATT_HOST_EXIT_TIMEOUT_MS 500
static void *s_host_task, *s_host_exited;
static int xSemaphoreTake(void *s, int t) { (void)s; (void)t; return 1; }
static void vTaskDelete(void *s) { (void)s; }
static void vSemaphoreDelete(void *s) { (void)s; }
static int stop_error, deinit_error, stop_calls, resets;
static void ble_gap_adv_stop(void) { }
static void ble_gap_terminate(unsigned h, int why) { (void)h; (void)why; }
static int nimble_port_stop(void) { ++stop_calls; return stop_error; }
#define ESP_BT_CONTROLLER_STATUS_ENABLED 2
#define ESP_BT_CONTROLLER_STATUS_INITED 1
static int controller_state, controller_error, host_deinits;
static int esp_bt_controller_get_status(void) { return controller_state; }
static int esp_bt_controller_disable(void) { controller_state=1; return 0; }
static int esp_bt_controller_deinit(void) {
 if (!controller_error) controller_state=0;
 return controller_error;
}
static int esp_nimble_deinit(void) { ++host_deinits; return deinit_error; }
static void RESET(void) { ++resets; }
STOP
int main(void) {
 s_is_running=true; s_has_host=true; stop_error=1;
 CALL(); assert(s_is_running && !s_has_stop_ack && !resets);
 stop_error=0; deinit_error=1;
 CALL(); assert(s_is_running && s_has_stop_ack && !resets);
 deinit_error=0;
 CALL(); assert(!s_is_running && !s_has_stop_ack && resets==1 && stop_calls==2);
 CALL(); assert(resets==1 && stop_calls==2);
 s_is_running=true; s_has_host=true; s_has_stop_ack=true;
 controller_state=2; controller_error=1;
 CALL(); assert(s_is_running && !s_has_host);
 int count=host_deinits; controller_error=0;
 CALL(); assert(!s_is_running && host_deinits==count);
}
""".replace("RESET", reset + "_reset").replace("STOP", stop).replace("CALL", module + "_gatt_stop")
    with tempfile.TemporaryDirectory(prefix="highboy-gatt-stop-") as tmp:
        path = Path(tmp)
        (path / "test.c").write_text(fixture)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-variable", str(path / "test.c"), "-o", str(path / "test")], check=True)
        subprocess.run([str(path / "test")], check=True)
print("Exclusive GATT teardown: stop/deinit failures, phased retry and idempotent close passed")

transport = (ROOT / "firmware_c5/components/Service/host_link/host_transport.c").read_text()
start = transport.index("#define TRANSPORT_TX_FRAME_MAX")
end = transport.index("static bool take_mutex(void);")
transport_globals = transport[start:end]
transport_init = extract(transport, "esp_err_t host_transport_init(void) {")
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
typedef void *SemaphoreHandle_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 1
#define MALLOC_CAP_SPIRAM 2
#define MALLOC_CAP_8BIT 4
#define SPI_ID_HOST_RX 1
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
static bool fail_alloc, fail_mutex;
static int mutexes, allocations, enabled;
static void *xSemaphoreCreateMutex(void) {
 if (fail_mutex) return NULL;
 ++mutexes; return (void *)1;
}
static void vSemaphoreDelete(void *m) { assert(m); --mutexes; }
static void *heap_caps_calloc(size_t n, size_t size, unsigned caps) {
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if (fail_alloc) return NULL;
 ++allocations; return calloc(n,size);
}
static void spi_bridge_stream_enable(int id, bool on) { assert(id==1 && on); ++enabled; }
GLOBALS
INIT
int main(void) {
 fail_mutex=true; assert(host_transport_init()==ESP_ERR_NO_MEM);
 assert(!mutexes && !s_is_initialized);
 fail_mutex=false; fail_alloc=true;
 assert(host_transport_init()==ESP_ERR_NO_MEM);
 assert(!mutexes && !s_buffers && !enabled);
 fail_alloc=false; assert(host_transport_init()==ESP_OK);
 assert(mutexes==1 && allocations==1 && enabled==1);
 assert(host_transport_init()==ESP_OK && allocations==1 && enabled==1);
 free(s_buffers);
}
""".replace("GLOBALS", transport_globals).replace("INIT", transport_init)
with tempfile.TemporaryDirectory(prefix="highboy-host-memory-") as tmp:
    path = Path(tmp)
    (path / "test.c").write_text(fixture)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("Companion PSRAM buffers: allocation failure, mutex unwind and idempotent initialization passed")
