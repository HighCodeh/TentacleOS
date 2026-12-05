// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#include "kernel.h"
#include "board_pins.h"

#include <stdio.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "board_service.h"
#include "power_manager.h"
#include "ir_remote.h"
#include "c5_log.h"
#include "ota_service.h"
#include "pin_def.h"
#include "spi_bridge.h"
#include "storage_assets.h"
#include "sys_monitor.h"
#include "wifi_service.h"

static const char *TAG = "SAFEGUARD";

#define BOOT_SETTLE_MS 1500

// Fires on any heap_caps allocation failure with the size, caps and caller -
// context the generic vApplicationMallocFailedHook lacks.
static void heap_alloc_failed_cb(size_t size, uint32_t caps, const char *function_name) {
  ESP_LOGE(TAG,
           "alloc failed: %u B, caps 0x%lx, in %s",
           (unsigned)size,
           (unsigned long)caps,
           function_name ? function_name : "?");
}

void kernel_init(void) {
  ESP_ERROR_CHECK(board_pins_init());
  heap_caps_register_failed_alloc_callback(heap_alloc_failed_cb);

  esp_err_t ret = nvs_flash_init();
  // Integrated build: never erase existing NVS on an init error.
  // Fail closed below; migration/recovery requires a separate reviewed action.
  ESP_ERROR_CHECK(ret);

  // Only the assets partition is mounted: it holds P4-editable config (AP name,
  // password, captive-portal HTML, chat config, known networks). Captured data
  // (passwords, pcaps, scans) is NOT persisted on the C5 - it streams to the P4
  // over SPI, which owns storage. So there is no runtime `storage` partition and
  // no storage_init() here.
  storage_assets_init();
  storage_assets_print_info();

  // The BQ25896 charger and RGB LED live on the P4 and are managed there; the C5
  // has no battery/charger driver at all (it is not on the C5's I2C bus).
  // V2 PCB has no bridge IRQ trace: run the slave in POLL mode (matches the P4).
  ESP_ERROR_CHECK(board_service_init());
  ESP_ERROR_CHECK(ir_remote_init());
  ESP_ERROR_CHECK(spi_bridge_slave_init_mode(SPI_BRIDGE_MODE_POLL));
  c5_log_init(); // tee C5 logs to the P4 over SPI for the companion console
  // OTA is triggered on demand over SPI (SPI_ID_SYSTEM_START_UART_OTA); UART0 is
  // the console until then. No always-on UART receiver here anymore.

  ESP_ERROR_CHECK(sys_monitor_start(false));

  wifi_service_init();

  vTaskDelay(pdMS_TO_TICKS(BOOT_SETTLE_MS));
  power_manager_set_ready();
}

// Safeguards

void safeguard_alert(const char *title, const char *message) {
  ESP_LOGE(TAG, "ALERT: %s - %s", title, message);
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName) {
  (void)xTask;
  ESP_LOGE(TAG, "!!! CRITICAL STACK OVERFLOW DETECTED !!!");
  ESP_LOGE(TAG, "Task Name: [%s]", pcTaskName);
  ESP_LOGE(TAG, "Task attempted to use more memory than was allocated.");
  abort();
}

void vApplicationMallocFailedHook(void) {
  ESP_LOGE(TAG, "!!! OUT OF MEMORY (MALLOC FAILED) !!!");
}
