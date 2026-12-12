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

#include "host_link_wifi_capture.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link_stream.h"
#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "host_link_web.h"
#include "wifi_sniffer.h"

#define CAPTURE_STACK_BYTES  6144U
#define CAPTURE_POLL_MS      250U
#define CAPTURE_STATUS_BYTES 273U
#define CAPTURE_STATE_OFFSET 4U
#define CAPTURE_ERROR_OFFSET 5U
#define CAPTURE_BYTES_OFFSET 9U
#define CAPTURE_PATH_OFFSET  17U
#define DETAILS_HEADER_BYTES 25U
#define DETAILS_ENTRY_BYTES  75U
#define DETAILS_BYTES (DETAILS_HEADER_BYTES + WIFI_AP_CAPTURE_RECENT_COUNT * DETAILS_ENTRY_BYTES)

typedef enum {
  CAPTURE_IDLE,
  CAPTURE_STARTING,
  CAPTURE_RUNNING,
  CAPTURE_STOPPING,
  CAPTURE_DONE,
  CAPTURE_ERROR,
  CAPTURE_STATE_COUNT
} host_wifi_capture_state_t;

static const char *TAG = "HOST_WIFI_CAPTURE";
static atomic_bool s_pending, s_cancel;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_ticket;
static wifi_sniffer_type_t s_filter;
static const wifi_sniffer_type_t FILTERS[] = {
    WIFI_SNIFFER_TYPE_RAW,
    WIFI_SNIFFER_TYPE_BEACON,
    WIFI_SNIFFER_TYPE_PROBE,
    WIFI_SNIFFER_TYPE_EAPOL,
    WIFI_SNIFFER_TYPE_PMKID,
};
#define FILTER_COUNT (sizeof(FILTERS) / sizeof(FILTERS[0]))
static host_wifi_capture_state_t s_state;
static wifi_sniffer_capture_status_t s_status;
EXT_RAM_BSS_ATTR static wifi_ap_capture_snapshot_t s_details;

bool host_wifi_capture_is_active(void) {
  return atomic_load(&s_pending);
}

void host_wifi_capture_stop(void) {
  if (host_wifi_capture_is_active())
    atomic_store(&s_cancel, true);
}

static void publish(host_wifi_capture_state_t state, const wifi_sniffer_capture_status_t *status) {
  portENTER_CRITICAL(&s_lock);
  s_state = state;
  s_status = *status;
  portEXIT_CRITICAL(&s_lock);
}

static void update_details(void) {
  if (s_filter != WIFI_SNIFFER_TYPE_EAPOL && s_filter != WIFI_SNIFFER_TYPE_PMKID)
    return;
  wifi_ap_capture_snapshot_t details = {0};
  (void)wifi_sniffer_capture_snapshot(&details);
  portENTER_CRITICAL(&s_lock);
  s_details = details;
  portEXIT_CRITICAL(&s_lock);
}

static void worker(void *context) {
  (void)context;
  wifi_sniffer_capture_status_t status = {0};
  bool has_started = false;
  if (!atomic_load(&s_cancel)) {
    res_handle_t web_lease = host_link_web_get_wifi_lease();
    has_started = web_lease != RES_HANDLE_NONE
                      ? wifi_sniffer_start_current_channel_with_lease(s_filter, web_lease)
                      : wifi_sniffer_start_current_channel(s_filter);
    if (!has_started)
      status.error = ESP_FAIL;
  }
  while (has_started && !atomic_load(&s_cancel)) {
    esp_err_t error = wifi_sniffer_capture_status(&status);
    if (error != ESP_OK) {
      status.error = error;
      break;
    }
    if (status.error != ESP_OK || !status.running) {
      if (status.error == ESP_OK)
        status.error = ESP_ERR_INVALID_STATE;
      break;
    }
    update_details();
    publish(CAPTURE_RUNNING, &status);
    vTaskDelay(pdMS_TO_TICKS(CAPTURE_POLL_MS));
  }
  if (has_started) {
    esp_err_t previous_error = status.error;
    publish(CAPTURE_STOPPING, &status);
    wifi_sniffer_stop();
    esp_err_t error = wifi_sniffer_capture_status(&status);
    update_details();
    if (error != ESP_OK)
      status.error = error;
    if (status.error == ESP_OK)
      status.error = previous_error;
  }
  publish(status.error == ESP_OK ? CAPTURE_DONE : CAPTURE_ERROR, &status);
  if (status.error == ESP_OK) {
    if (has_started)
      ESP_LOGI(TAG, "SD capture closed (%u bytes)", (unsigned)status.bytes);
    else
      ESP_LOGI(TAG, "SD capture cancelled before opening a file");
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "SD capture failed: %s", esp_err_to_name(status.error));
    led_signal_error();
  }
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}

uint8_t host_wifi_capture_handle(uint16_t command,
                                 const uint8_t *payload,
                                 uint16_t length,
                                 uint8_t *out,
                                 uint16_t capacity,
                                 uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_WIFI_CAPTURE_START) {
    if (length > 1 || (length == 1 && payload[0] >= FILTER_COUNT) || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    if (host_stream_is_active())
      return SPI_STATUS_BUSY;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    s_filter = FILTERS[length == 0 ? 0 : payload[0]];
    atomic_store(&s_cancel, false);
    wifi_sniffer_capture_status_t status = {0};
    portENTER_CRITICAL(&s_lock);
    memset(&s_details, 0, sizeof(s_details));
    portEXIT_CRITICAL(&s_lock);
    publish(CAPTURE_STARTING, &status);
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_wifi_cap",
                                        CAPTURE_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      status.error = ESP_ERR_NO_MEM;
      publish(CAPTURE_ERROR, &status);
      atomic_store(&s_pending, false);
      ESP_LOGE(TAG, "Cannot allocate SD capture worker in PSRAM");
      led_signal_error();
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_WIFI_CAPTURE_DETAILS) {
    if (length != sizeof(s_ticket) || capacity < DETAILS_BYTES)
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
    if (s_filter != WIFI_SNIFFER_TYPE_EAPOL && s_filter != WIFI_SNIFFER_TYPE_PMKID)
      return SPI_STATUS_UNSUPPORTED;
    wifi_ap_capture_snapshot_t details;
    portENTER_CRITICAL(&s_lock);
    details = s_details;
    portEXIT_CRITICAL(&s_lock);
    if (details.count > WIFI_AP_CAPTURE_RECENT_COUNT)
      return SPI_STATUS_ERROR;
    memset(out, 0, DETAILS_BYTES);
    memcpy(out, &s_ticket, sizeof(s_ticket));
    out[sizeof(s_ticket)] = (uint8_t)details.count;
    const uint32_t counters[] = {
        details.frames,
        details.pending,
        details.queue_peak,
        details.dropped,
        details.discarded,
    };
    memcpy(out + sizeof(s_ticket) + 1, counters, sizeof(counters));
    for (size_t index = 0; index < details.count; index++) {
      uint8_t *entry = out + DETAILS_HEADER_BYTES + index * DETAILS_ENTRY_BYTES;
      const wifi_ap_capture_saved_t *saved = &details.recent[index];
      memcpy(entry, saved->bssid, WIFI_AP_CAPTURE_MAC_SIZE);
      entry[WIFI_AP_CAPTURE_MAC_SIZE] = saved->has_ssid;
      memcpy(entry + WIFI_AP_CAPTURE_MAC_SIZE + 1, &saved->frames, sizeof(saved->frames));
      memcpy(entry + WIFI_AP_CAPTURE_MAC_SIZE + 1 + sizeof(saved->frames),
             saved->filename,
             WIFI_AP_CAPTURE_FILENAME_SIZE - 1);
    }
    *out_length = DETAILS_HEADER_BYTES + details.count * DETAILS_ENTRY_BYTES;
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_WIFI_CAPTURE_STATUS && command != SPI_ID_HOST_WIFI_CAPTURE_STOP)
    return SPI_STATUS_UNSUPPORTED;
  bool is_recovery_stop = command == SPI_ID_HOST_WIFI_CAPTURE_STOP && length == 0;
  if ((!is_recovery_stop && length != sizeof(s_ticket)) || capacity < CAPTURE_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_recovery_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (command == SPI_ID_HOST_WIFI_CAPTURE_STOP)
    host_wifi_capture_stop();
  wifi_sniffer_capture_status_t status;
  host_wifi_capture_state_t state;
  portENTER_CRITICAL(&s_lock);
  status = s_status;
  state = s_state;
  portEXIT_CRITICAL(&s_lock);
  uint64_t bytes = status.bytes;
  int32_t error = status.error;
  memset(out, 0, CAPTURE_STATUS_BYTES);
  memcpy(out, &s_ticket, sizeof(s_ticket));
  out[CAPTURE_STATE_OFFSET] = (uint8_t)state;
  memcpy(out + CAPTURE_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + CAPTURE_BYTES_OFFSET, &bytes, sizeof(bytes));
  memcpy(out + CAPTURE_PATH_OFFSET, status.path, sizeof(status.path));
  *out_length = CAPTURE_STATUS_BYTES;
  return SPI_STATUS_OK;
}
