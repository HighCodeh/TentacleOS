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

#include "quartermaster_upload.h"
#include "quartermaster_preferences.h"
#include "qm_logbook.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "led_control.h"
#include "power_manager.h"
#include "spi_bridge.h"
#include "sys_prio.h"
#include "usb_msc.h"
#include "vfs_sdcard.h"
#ifndef QM_UPLOAD_ROOT
#define QM_UPLOAD_ROOT "/sdcard/quartermaster"
#endif
#define QM_UPLOAD_STACK       8192U
#define QM_UPLOAD_RPC_MS      500U
#define QM_UPLOAD_LEASE_MS    30000U
#define QM_UPLOAD_DEADLINE_MS 600000U
static const char *TAG = "QUARTERMASTER_UPLOAD";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static qm_upload_view_t s_view;
static atomic_bool s_cancel;
static atomic_uint s_polled;
static uint32_t millis(void) {
  return (uint32_t)(esp_timer_get_time() / 1000);
}
void quartermaster_upload_snapshot(qm_upload_view_t *out) {
  if (!out)
    return;
  portENTER_CRITICAL(&s_lock);
  *out = s_view;
  portEXIT_CRITICAL(&s_lock);
}
void quartermaster_upload_keepalive(void) {
  atomic_store(&s_polled, millis());
}
static bool cancelled(unsigned owner) {
  return atomic_load(&s_cancel) || (owner == QUARTERMASTER_OWNER_COMPANION &&
                                    millis() - atomic_load(&s_polled) > QM_UPLOAD_LEASE_MS);
}
static esp_err_t
rpc(spi_id_t command, const void *data, size_t length, void *out, size_t capacity) {
  spi_header_t response = {0};
  esp_err_t error = spi_bridge_send_command(
      command, data, (uint8_t)length, &response, out, (uint8_t)capacity, QM_UPLOAD_RPC_MS);
  if (error != ESP_OK)
    return error;
  if (response.length != capacity)
    return ESP_FAIL;
  return ESP_OK;
}
static void publish(const qm_upload_wire_t *upload) {
  portENTER_CRITICAL(&s_lock);
  s_view.upload = *upload;
  portEXIT_CRITICAL(&s_lock);
}
static void worker(void *argument) {
  (void)argument;
  qm_upload_view_t view;
  quartermaster_upload_snapshot(&view);
  qm_upload_wire_t status = {.state = QM_UPLOAD_PREPARING};
  unsigned error = QM_UPLOAD_STORAGE;
  bool has_sd = quartermaster_storage_acquire(), begun = false, has_power = false;
  FILE *file = NULL;
  qm_log_entry_t selected = {0};
  char *keys = NULL;
  qm_upload_chunk_t chunk = {0};
  uint32_t token = esp_random() | 1U, start = millis(), offset = 0;
  if (power_manager_no_sleep_acquire() != ESP_OK) {
    error = QM_UPLOAD_BUSY;
    goto cleanup;
  }
  has_power = true;
  if (!has_sd || !vfs_sdcard_is_mounted() || usb_msc_get_state() != USB_MSC_IDLE)
    goto cleanup;
  if (view.listing) {
    bool ok = qm_logbook_list(QM_UPLOAD_ROOT, view.cursor, &view);
    portENTER_CRITICAL(&s_lock);
    memcpy(s_view.logs, view.logs, sizeof(view.logs));
    s_view.count = view.count;
    s_view.more = view.more;
    s_view.list_error = ok ? 0 : QM_UPLOAD_STORAGE;
    portEXIT_CRITICAL(&s_lock);
    error = QM_UPLOAD_OK;
    goto cleanup;
  }
  file = qm_logbook_open(QM_UPLOAD_ROOT, view.file_id, &selected);
  if (!file)
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  s_view.total = selected.bytes;
  portEXIT_CRITICAL(&s_lock);
  if (view.site == QM_SITE_WARDRIFT && selected.bytes > QM_WARDRIFT_LIMIT) {
    error = QM_UPLOAD_SIZE;
    goto cleanup;
  }
  keys = heap_caps_calloc(2, QM_UPLOAD_KEY_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!keys) {
    ESP_LOGE(TAG, "Credential buffer unavailable");
    error = QM_UPLOAD_KEYS;
    goto cleanup;
  }
  qm_credential_t field = view.site == QM_SITE_WIGLE     ? QM_KEY_WIGLE_NAME
                          : view.site == QM_SITE_WDGWARS ? QM_KEY_WDGWARS
                                                         : QM_KEY_WARDRIFT;
  if (quartermaster_preferences_read(field, keys, QM_UPLOAD_KEY_BYTES) != ESP_OK ||
      (view.site == QM_SITE_WIGLE &&
       quartermaster_preferences_read(
           QM_KEY_WIGLE_TOKEN, keys + QM_UPLOAD_KEY_BYTES, QM_UPLOAD_KEY_BYTES) != ESP_OK)) {
    error = QM_UPLOAD_KEYS;
    goto cleanup;
  }
  if (cancelled(view.owner))
    goto cleanup;
  qm_upload_begin_t begin = {
      .token = token, .file_id = view.file_id, .bytes = selected.bytes, .site = view.site};
  error = QM_UPLOAD_CONNECTION;
  if (rpc(SPI_ID_QM_UPLOAD_BEGIN, &begin, sizeof(begin), NULL, 0) != ESP_OK)
    goto cleanup;
  begun = true;
  for (unsigned i = 0; i < (view.site == QM_SITE_WIGLE ? 2U : 1U); i++) {
    size_t length = strlen(keys + i * QM_UPLOAD_KEY_BYTES);
    for (size_t at = 0; at < length;) {
      chunk = (qm_upload_chunk_t){
          .token = token,
          .offset = at,
          .field = i,
          .length = (uint16_t)((length - at) > QM_UPLOAD_CHUNK ? QM_UPLOAD_CHUNK : length - at)};
      memcpy(chunk.data, keys + i * QM_UPLOAD_KEY_BYTES + at, chunk.length);
      if (rpc(SPI_ID_QM_UPLOAD_KEY, &chunk, sizeof(chunk), NULL, 0) != ESP_OK)
        goto cleanup;
      at += chunk.length;
    }
  }
  qm_upload_wipe(keys, 2 * QM_UPLOAD_KEY_BYTES);
  free(keys);
  keys = NULL;
  qm_upload_wipe(&chunk, sizeof(chunk));
  if (rpc(SPI_ID_QM_UPLOAD_OPEN, &token, sizeof(token), NULL, 0) != ESP_OK)
    goto cleanup;
  chunk.token = token;
  for (;;) {
    if (cancelled(view.owner))
      break;
    if (millis() - start > QM_UPLOAD_DEADLINE_MS) {
      error = QM_UPLOAD_TIMEOUT;
      break;
    }
    if (rpc(SPI_ID_QM_UPLOAD_STATUS, &token, sizeof(token), &status, sizeof(status)) != ESP_OK) {
      error = QM_UPLOAD_UNCERTAIN;
      break;
    }
    if (status.token != token || status.sent > selected.bytes || status.accepted > selected.bytes ||
        status.state >= QM_UPLOAD_STATE_COUNT || status.error >= QM_UPLOAD_ERROR_COUNT ||
        !qm_upload_receipt_valid(status.receipt) ||
        ((status.state == QM_UPLOAD_ACCEPTED || status.state == QM_UPLOAD_DUPLICATE) &&
         (status.sent != selected.bytes || status.accepted != selected.bytes))) {
      error = QM_UPLOAD_REPLY;
      break;
    }
    publish(&status);
    if (qm_upload_finished(status.state)) {
      error = QM_UPLOAD_OK;
      if (status.state == QM_UPLOAD_ACCEPTED || status.state == QM_UPLOAD_DUPLICATE) {
        if (fclose(file)) {
          file = NULL;
          error = QM_UPLOAD_STORAGE;
          break;
        }
        file = NULL;
        if (!qm_logbook_receipt(QM_UPLOAD_ROOT, &selected, view.site, &status))
          error = QM_UPLOAD_STORAGE;
      }
      break;
    }
    if (status.state == QM_UPLOAD_SENDING && offset < selected.bytes) {
      if (!chunk.length) {
        chunk.offset = offset;
        chunk.length =
            (uint16_t)((selected.bytes - offset) > QM_UPLOAD_CHUNK ? QM_UPLOAD_CHUNK
                                                                   : selected.bytes - offset);
        if (fread(chunk.data, 1, chunk.length, file) != chunk.length) {
          error = QM_UPLOAD_STORAGE;
          break;
        }
      }
      esp_err_t sent = rpc(SPI_ID_QM_UPLOAD_DATA, &chunk, sizeof(chunk), NULL, 0);
      if (sent == ESP_OK) {
        offset += chunk.length;
        chunk.length = 0;
      } else if (sent != ESP_ERR_INVALID_STATE && sent != ESP_ERR_TIMEOUT) {
        error = QM_UPLOAD_CONNECTION;
        break;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
cleanup:
  if (keys) {
    qm_upload_wipe(keys, 2 * QM_UPLOAD_KEY_BYTES);
    free(keys);
  }
  qm_upload_wipe(&chunk, sizeof(chunk));
  if (file && fclose(file))
    error = QM_UPLOAD_STORAGE;
  if (begun) {
    uint32_t close_start = millis();
    do {
      rpc(SPI_ID_QM_UPLOAD_CANCEL, &token, sizeof(token), NULL, 0);
      qm_upload_wire_t closing;
      if (rpc(SPI_ID_QM_UPLOAD_STATUS, &token, sizeof(token), &closing, sizeof(closing)) ==
              ESP_OK &&
          !closing.active)
        break;
      vTaskDelay(pdMS_TO_TICKS(50));
    } while (millis() - close_start < QM_UPLOAD_LEASE_MS + 6000U);
  }
  if (has_sd)
    quartermaster_storage_release();
  if (has_power)
    power_manager_no_sleep_release();
  bool stopped = cancelled(view.owner);
  portENTER_CRITICAL(&s_lock);
  if (view.listing) {
    if (error) {
      s_view.list_error = error;
      s_view.count = 0;
      s_view.more = false;
    }
    s_view.listing = false;
  } else {
    if (!qm_upload_finished(s_view.upload.state))
      s_view.upload.state = stopped ? QM_UPLOAD_CANCELLED : QM_UPLOAD_FAILED;
    if (error)
      s_view.upload.error = stopped ? QM_UPLOAD_OK : error;
    s_view.upload.active = false;
  }
  s_view.busy = false;
  portEXIT_CRITICAL(&s_lock);
  if (error && !stopped) {
    ESP_LOGW(TAG, "Upload or log access failed (%u)", error);
    led_signal_warning();
  } else if (!view.listing && !stopped && status.state == QM_UPLOAD_FAILED) {
    ESP_LOGW(TAG, "Service rejected upload (%u)", status.error);
    led_signal_warning();
  } else if (!view.listing && !stopped) {
    ESP_LOGI(TAG, "Upload finished");
    led_signal_info();
  }
  vTaskDeleteWithCaps(NULL);
}
static esp_err_t launch(quartermaster_owner_t owner, uint32_t id, unsigned site, bool listing) {
  if (!quartermaster_owner_valid(owner) || site >= QM_SITE_COUNT)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_view.busy) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_view.busy = true;
  s_view.listing = listing;
  s_view.owner = owner;
  if (listing) {
    s_view.cursor = id;
    s_view.list_error = 0;
  } else {
    s_view.file_id = id;
    s_view.site = site;
    s_view.total = 0;
    s_view.upload = (qm_upload_wire_t){.state = QM_UPLOAD_PREPARING, .active = true};
  }
  atomic_store(&s_cancel, false);
  atomic_store(&s_polled, millis());
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "qm_uploader",
                                      QM_UPLOAD_STACK,
                                      NULL,
                                      SYS_PRIO_BACKGROUND_LO,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_view.busy = s_view.listing = false;
    s_view.upload.active = false;
    s_view.upload.state = QM_UPLOAD_FAILED;
    s_view.upload.error = QM_UPLOAD_BUSY;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Upload worker unavailable");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
esp_err_t quartermaster_upload_list(quartermaster_owner_t owner, uint32_t after) {
  return launch(owner, after, 0, true);
}
esp_err_t quartermaster_upload_start(quartermaster_owner_t owner, uint32_t id, qm_site_t site) {
  return launch(owner, id, site, false);
}
esp_err_t quartermaster_upload_cancel(quartermaster_owner_t owner) {
  portENTER_CRITICAL(&s_lock);
  bool active = s_view.busy, owns = s_view.owner == owner;
  if (active && owns)
    atomic_store(&s_cancel, true);
  portEXIT_CRITICAL(&s_lock);
  return active && !owns ? ESP_ERR_INVALID_STATE : ESP_OK;
}
