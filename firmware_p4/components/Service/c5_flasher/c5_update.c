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

#include "c5_update.h"

#include <stddef.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "c5_flasher.h"
#include "led_control.h"
#include "power_manager.h"
#include "spi_protocol.h"
#include "sys_prio.h"

#define UPDATE_STACK_BYTES 8192U
#define RELEASE_RETRY_MS   1000U

static const char *TAG = "C5_UPDATE";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static c5_update_snapshot_t s_snapshot;

static void update_task(void *context);
static void publish(c5_update_state_t state, esp_err_t result, bool is_active);

esp_err_t c5_update_start(uint32_t *out_generation) {
  if (out_generation == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_generation = 0;
  portENTER_CRITICAL(&s_lock);
  if (s_snapshot.is_active) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  uint32_t generation = s_snapshot.generation + 1;
  if (generation == 0)
    generation = 1;
  s_snapshot = (c5_update_snapshot_t){
      .generation = generation, .state = C5_UPDATE_STARTING, .result = ESP_OK, .is_active = true};
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(update_task,
                              "c5_update",
                              UPDATE_STACK_BYTES,
                              NULL,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    publish(C5_UPDATE_ERROR, ESP_ERR_NO_MEM, false);
    ESP_LOGE(TAG, "Cannot create update task");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  *out_generation = generation;
  return ESP_OK;
}

void c5_update_get(c5_update_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_snapshot = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
  if (out_snapshot->state == C5_UPDATE_RUNNING) {
    c5_flasher_progress(&out_snapshot->sent, &out_snapshot->total);
    portENTER_CRITICAL(&s_lock);
    if (out_snapshot->generation != s_snapshot.generation || s_snapshot.state != C5_UPDATE_RUNNING)
      *out_snapshot = s_snapshot;
    portEXIT_CRITICAL(&s_lock);
  }
}

static void publish(c5_update_state_t state, esp_err_t result, bool is_active) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot.state = state;
  s_snapshot.result = result;
  s_snapshot.is_active = is_active;
  portEXIT_CRITICAL(&s_lock);
}

static void update_task(void *context) {
  (void)context;
  esp_err_t result = power_manager_no_sleep_acquire();
  if (result == ESP_OK) {
    result = c5_flasher_init();
    if (result == ESP_OK) {
      publish(C5_UPDATE_RUNNING, ESP_OK, true);
      result = c5_flasher_update(NULL, 0, SPI_OTA_TRANSPORT_SPI);
      uint32_t sent = 0, total = 0;
      c5_flasher_progress(&sent, &total);
      portENTER_CRITICAL(&s_lock);
      s_snapshot.sent = sent;
      s_snapshot.total = total;
      portEXIT_CRITICAL(&s_lock);
    }
    publish(C5_UPDATE_RELEASING, result, true);
    bool has_reported = false;
    while (power_manager_no_sleep_release() != ESP_OK) {
      if (!has_reported) {
        ESP_LOGW(TAG, "Update ended; waiting to release power lease");
        led_signal_warning();
        has_reported = true;
      }
      vTaskDelay(pdMS_TO_TICKS(RELEASE_RETRY_MS));
    }
  }
  if (result == ESP_OK) {
    ESP_LOGI(TAG, "C5 image accepted; co-processor reboot requested");
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Local update failed: %s", esp_err_to_name(result));
    led_signal_error();
  }
  publish(result == ESP_OK ? C5_UPDATE_COMPLETE : C5_UPDATE_ERROR, result, false);
  vTaskDelete(NULL);
}
