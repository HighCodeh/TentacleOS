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

"""Actual P4 clock worker/Host Link and C5 SNTP adapter, with explicit SDK fixtures."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SERVICE = ROOT / "firmware_p4/components/Service"
NOTICE = (SERVICE / "sys_time/time_sync.c").read_text().split("#include", 1)[0]


def main():
    with tempfile.TemporaryDirectory(prefix="tentacleos-clock-") as temporary:
        work = Path(temporary)
        def write(name, text):
            path = work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(NOTICE + "#pragma once\n" + text)
        write("esp_err.h", """#include <stdint.h>
typedef int32_t esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_NOT_FINISHED 0x10c
#define ESP_ERR_NVS_NOT_FOUND 0x1102
const char *esp_err_to_name(esp_err_t error);
""")
        write("esp_log.h", """#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
""")
        write("esp_timer.h", "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
        write("freertos/FreeRTOS.h", """#include <pthread.h>
#include <stdint.h>
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(p) assert(pthread_mutex_lock(p)==0)
#define portEXIT_CRITICAL(p) assert(pthread_mutex_unlock(p)==0)
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
typedef unsigned UBaseType_t;
typedef unsigned TickType_t;
typedef void *TaskHandle_t;
""")
        write("freertos/task.h", """#include "freertos/FreeRTOS.h"
int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                           unsigned priority, TaskHandle_t *handle, unsigned core);
void vTaskDelay(unsigned ticks);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task);
""")
        write("led_control.h", "void led_signal_info(void);\nvoid led_signal_warning(void);\nvoid led_signal_error(void);\n")
        write("power_manager.h", """#include "esp_err.h"
esp_err_t power_manager_no_sleep_acquire(void);
esp_err_t power_manager_no_sleep_release(void);
""")
        write("esp_rom_crc.h", """#include <stdint.h>
static inline uint16_t esp_rom_crc16_le(uint16_t initial,const uint8_t *data,uint32_t len){
 (void)data;(void)len;return initial;
}
""")
        write("spi_bridge.h", """#include <stddef.h>
#include "esp_err.h"
#include "spi_protocol.h"
bool spi_bridge_is_alive(void);
esp_err_t spi_bridge_send_command(spi_id_t id,const uint8_t *payload,uint8_t length,
 spi_header_t *out_header,uint8_t *out,size_t capacity,uint32_t timeout);
""")
        write("nvs.h", """#include <stddef.h>
#include "esp_err.h"
typedef int nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
esp_err_t nvs_open(const char *,int,nvs_handle_t *);
esp_err_t nvs_get_blob(nvs_handle_t,const char *,void *,size_t *);
esp_err_t nvs_set_blob(nvs_handle_t,const char *,const void *,size_t);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
""")
        write("wifi_service.h", "#include <stdbool.h>\nbool wifi_service_is_connected(void);\n")
        write("esp_netif_sntp.h", """#include <stdbool.h>
#include <sys/time.h>
#include "esp_err.h"
typedef struct {bool start,wait_for_sync;void (*sync_cb)(struct timeval *);const char *servers[1];} esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) {.start=true,.wait_for_sync=true,.servers={server}}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *);
esp_err_t esp_netif_sntp_start(void);
void esp_netif_sntp_deinit(void);
""")
        includes = [work, ROOT / "common/metadata", SERVICE / "sys_time/include",
                    SERVICE / "spi_bridge/include", SERVICE / "host_link/include",
                    ROOT / "firmware_p4/components/Drivers/sys_prio/include",
                    ROOT / "firmware_c5/components/Service/network_time/include"]
        for name, source in (("time_sync", SERVICE / "sys_time/time_sync.c"),
                             ("network_time", ROOT / "firmware_c5/components/Service/network_time/network_time.c")):
            command = [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-misleading-indentation",
                       "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread",
                       *["-I" + str(path) for path in includes],
                       '-DPRODUCTION_SOURCE="' + str(source) + '"',
                       '-DHOST_TIME_SOURCE="' + str(SERVICE / "host_link/host_link_time.c") + '"',
                       str(Path(__file__).with_name(name + "_test.c")), "-o", str(work / name)]
            subprocess.run(command, check=True, timeout=60)
            subprocess.run([str(work / name)], check=True, timeout=30)


if __name__ == "__main__":
    main()
