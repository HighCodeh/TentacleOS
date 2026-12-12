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

#include "host_link_rf_audio.h"
#include "host_link_recorder.h"

#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rf_audio.h"
#include "host_link_player.h"
#include "host_link_speaker.h"
#include "host_link_subghz.h"
#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"

#define RF_STACK_BYTES     4096U
#define RF_STATUS_BYTES    96U
#define RF_POLL_MS         50U
#define RF_LEASE_MS        10000U
#define RF_RSSI_OFFSET     6U
#define RF_ERROR_OFFSET    8U
#define RF_CLEANUP_OFFSET  12U
#define RF_COUNTERS_OFFSET 16U
#define RF_NAME_OFFSET     60U

static const char *TAG = "HOST_RF_AUDIO";
static const char s_owner;
static atomic_bool s_pending, s_cancel;
static atomic_uint_least32_t s_last_poll;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static bool s_live;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static rf_audio_status_t s_snapshot;

bool host_rf_audio_is_active(void) {
  return atomic_load(&s_pending);
}
void host_rf_audio_stop(void) {
  if (host_rf_audio_is_active())
    atomic_store(&s_cancel, true);
}
static void publish(void) {
  rf_audio_status_t value;
  rf_audio_get_status(&value);
  portENTER_CRITICAL(&s_lock);
  s_snapshot = value;
  portEXIT_CRITICAL(&s_lock);
}
static void worker(void *argument) {
  (void)argument;
  esp_err_t error = ESP_OK;
  bool has_service = false;
  if (atomic_load(&s_cancel))
    goto cleanup;
  error = rf_audio_session_start(&s_owner, s_live);
  if (error != ESP_OK)
    goto cleanup;
  has_service = true;
  while (rf_audio_session_is_active(&s_owner) && !atomic_load(&s_cancel)) {
    publish();
    if ((TickType_t)(xTaskGetTickCount() - atomic_load(&s_last_poll)) >=
        pdMS_TO_TICKS(RF_LEASE_MS)) {
      error = ESP_ERR_TIMEOUT;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(RF_POLL_MS));
  }
cleanup:
  if (has_service) {
    (void)rf_audio_session_stop(&s_owner);
    while (rf_audio_session_is_active(&s_owner)) {
      publish();
      vTaskDelay(pdMS_TO_TICKS(RF_POLL_MS));
    }
    publish();
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "RF Audio session ended: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}
uint8_t host_rf_audio_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_SUBGHZ_AUDIO_START) {
    if (length != 1 || payload[0] > 1 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    if (host_recorder_is_active() || host_player_is_active() || host_speaker_is_active() ||
        host_subghz_is_active())
      return SPI_STATUS_BUSY;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    s_live = payload[0] != 0;
    atomic_store(&s_cancel, false);
    atomic_store(&s_error, ESP_OK);
    atomic_store(&s_last_poll, xTaskGetTickCount());
    portENTER_CRITICAL(&s_lock);
    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.live = s_live;
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_rf_audio",
                                        RF_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate RF Audio supervisor in PSRAM");
      led_signal_error();
      atomic_store(&s_pending, false);
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  bool is_stop = command == SPI_ID_SUBGHZ_AUDIO_STOP;
  if (!is_stop && command != SPI_ID_SUBGHZ_AUDIO_STATUS)
    return SPI_STATUS_UNSUPPORTED;
  bool is_session_stop = is_stop && length == 0;
  if ((!is_session_stop && length != sizeof(s_ticket)) || capacity < RF_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (!ticket || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (is_stop)
    host_rf_audio_stop();
  atomic_store(&s_last_poll, xTaskGetTickCount());
  rf_audio_status_t value;
  portENTER_CRITICAL(&s_lock);
  value = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
  memset(out, 0, RF_STATUS_BYTES);
  out[0] = atomic_load(&s_pending);
  out[1] = atomic_load(&s_cancel);
  out[2] = value.phase;
  out[3] = value.live;
  out[4] = value.integrity_ok;
  memcpy(out + RF_RSSI_OFFSET, &value.rssi_half_dbm, sizeof(value.rssi_half_dbm));
  int32_t error = atomic_load(&s_error);
  if (error == ESP_OK)
    error = value.error;
  memcpy(out + RF_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + RF_CLEANUP_OFFSET, &value.cleanup_error, sizeof(value.cleanup_error));
  const uint32_t counters[] = {value.received,
                               value.total,
                               value.packets,
                               value.bad_crc,
                               value.duplicates,
                               value.rejected,
                               value.crc,
                               value.session,
                               value.played_samples,
                               value.missing_samples,
                               value.start_latency_ms};
  memcpy(out + RF_COUNTERS_OFFSET, counters, sizeof(counters));
  memcpy(out + RF_NAME_OFFSET, value.name, sizeof(value.name));
  out[RF_NAME_OFFSET + sizeof(value.name) - 1] = 0;
  *out_length = RF_STATUS_BYTES;
  return SPI_STATUS_OK;
}
