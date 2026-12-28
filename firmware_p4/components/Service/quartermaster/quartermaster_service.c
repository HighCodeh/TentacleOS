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

#include "quartermaster_service.h"
#include "quartermaster_radio.h"
#include "quartermaster_node.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "audio_i2s.h"
#include "led_control.h"
#include "qm_storage.h"
#include "resource_mgr.h"
#include "spi_session.h"
#include "sys_prio.h"
#include "usb_msc.h"
#include "vfs_sdcard.h"
#include "wardrive.h"

#define QM_STOCK_ROOT             "/sdcard/quartermaster"
#define QM_STOCK_QUEUE_DEPTH      64U
#define QM_STOCK_NMEA_BYTES       512U
#define QM_STOCK_STACK_BYTES      8192U
#define QM_STOCK_TICK_MS          25U
#define QM_STOCK_FLUSH_MS         1000U
#define QM_STOCK_LEASE_MS         30000U
#define QM_STOCK_SOUND_GAP_MS     1000U
#define QM_STOCK_CLEANUP_RETRY_MS 250U
#define QM_STOCK_QUIET_MS         600000U
#define QM_STOCK_BAUD_COUNT       6U
#define QM_STOCK_US_PER_MS        1000U
#define QM_STOCK_NOTE_HZ          1568U
#define QM_STOCK_NOTE_MS          60U
#define QM_STOCK_NOTE_AMPLITUDE   0.35f
#define QM_STOCK_NMEA             1U
#define QM_STOCK_WIFI             2U
#define QM_STOCK_BLE              3U
#define QM_STOCK_RADIO            4U
#define QM_STOCK_NAME_AD          9U
#define QM_STOCK_SHORT_NAME_AD    8U

typedef struct {
  uint8_t kind;
  uint16_t length;
  uint32_t received_ms;
  union {
    uint8_t nmea[QM_STOCK_NMEA_BYTES];
    wardrive_capture_ap_t ap;
    qm_observation_t ble;
    qm_radio_event_t radio;
  } data;
} quartermaster_event_t;
static const char *TAG = "QUARTERMASTER";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static qm_snapshot_t s_snapshot;
static StaticQueue_t s_queue_control;
static QueueHandle_t s_queue;
static atomic_bool s_active, s_stop, s_pause, s_failed;
static atomic_uint s_quiet_until;
static atomic_uint s_ble_session;
static atomic_uint s_dropped, s_last_poll, s_owner;
static uint32_t s_baud = 9600U;
static bool s_baud_selected;
static const uint32_t BAUDS[QM_STOCK_BAUD_COUNT] = {4800, 9600, 19200, 38400, 57600, 115200};

static unsigned s_storage_users;
bool quartermaster_storage_acquire(void) {
  portENTER_CRITICAL(&s_lock);
  bool ok = s_storage_users > 0 || vfs_sdcard_try_acquire();
  if (ok)
    s_storage_users++;
  portEXIT_CRITICAL(&s_lock);
  return ok;
}
void quartermaster_storage_release(void) {
  portENTER_CRITICAL(&s_lock);
  if (s_storage_users && !--s_storage_users)
    vfs_sdcard_release();
  portEXIT_CRITICAL(&s_lock);
}
static void worker(void *argument);
static uint32_t millis(void) {
  return (uint32_t)(esp_timer_get_time() / QM_STOCK_US_PER_MS);
}
static void publish(const qm_core_t *core) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot = core->view;
  portEXIT_CRITICAL(&s_lock);
}
static void enqueue(const quartermaster_event_t *event) {
  portENTER_CRITICAL(&s_lock);
  if (s_queue != NULL && xQueueSend(s_queue, event, 0) != pdTRUE)
    atomic_fetch_add(&s_dropped, 1);
  portEXIT_CRITICAL(&s_lock);
}
bool quartermaster_service_radio_event(const qm_radio_event_t *radio) {
  if (radio == NULL)
    return false;
  quartermaster_event_t event = {
      .kind = QM_STOCK_RADIO, .received_ms = radio->received_ms, .data.radio = *radio};
  bool accepted = true;
  portENTER_CRITICAL(&s_lock);
  if (s_queue != NULL && !atomic_load(&s_stop) && !atomic_load(&s_pause)) {
    accepted = xQueueSend(s_queue, &event, 0) == pdTRUE;
    if (!accepted)
      atomic_fetch_add(&s_dropped, 1);
  }
  portEXIT_CRITICAL(&s_lock);
  return accepted;
}
static void on_nmea(const uint8_t *bytes, size_t length, uint32_t received_ms) {
  if (bytes == NULL || length > QM_STOCK_NMEA_BYTES)
    return;
  quartermaster_event_t event = {
      .kind = QM_STOCK_NMEA, .length = length, .received_ms = received_ms};
  memcpy(event.data.nmea, bytes, length);
  enqueue(&event);
}
static void on_ap(const wardrive_capture_ap_t *ap) {
  quartermaster_event_t event = {.kind = QM_STOCK_WIFI, .received_ms = ap->received_ms};
  event.data.ap = *ap;
  enqueue(&event);
}
static void on_ble(const uint8_t *bytes, uint8_t length) {
  if (spi_session_callback_id() != atomic_load(&s_ble_session))
    return;
  if (bytes == NULL || length < sizeof(spi_ble_sniffer_frame_t))
    return;
  spi_ble_sniffer_frame_t frame;
  memcpy(&frame, bytes, sizeof(frame));
  if (frame.len > sizeof(frame.data) || frame.len > QM_BLE_BYTES)
    return;
  quartermaster_event_t event = {.kind = QM_STOCK_BLE, .received_ms = millis()};
  qm_observation_t *observation = &event.data.ble;
  observation->source = QM_BLE;
  observation->received_ms = event.received_ms;
  observation->rssi = frame.rssi;
  observation->address_type = frame.addr_type;
  // NimBLE's native byte order is the reverse of the displayed advertiser address.
  for (size_t i = 0; i < sizeof(observation->mac); i++)
    observation->mac[i] = frame.addr[sizeof(observation->mac) - 1 - i];
  observation->adv_length = frame.len;
  memcpy(observation->adv, frame.data, frame.len);
  for (size_t offset = 0; offset < frame.len;) {
    uint8_t size = frame.data[offset];
    if (size == 0 || offset + size >= frame.len)
      break;
    uint8_t kind = frame.data[offset + 1];
    if (size > 1 && (kind == QM_STOCK_NAME_AD || kind == QM_STOCK_SHORT_NAME_AD)) {
      size_t count = size - 1;
      if (count >= sizeof(observation->name))
        count = sizeof(observation->name) - 1;
      memcpy(observation->name, frame.data + offset + 2, count);
      observation->name[count] = 0;
    }
    offset += size + 1;
  }
  enqueue(&event);
}
static void observe(qm_core_t *core, const quartermaster_event_t *event, uint32_t minimum_ms) {
  if (event->kind == QM_STOCK_NMEA) {
    qm_core_nmea(core, (const char *)event->data.nmea, event->length, event->received_ms);
    return;
  }
  if ((int32_t)(event->received_ms - minimum_ms) < 0)
    return;
  if (event->kind == QM_STOCK_RADIO) {
    if (!core->view.running || core->view.paused)
      return;
    qm_core_radio_alert(core, &event->data.radio);
    wardrive_fix_t fix;
    bool located = qm_core_position(core, event->received_ms, &fix);
    if (!qm_storage_radio(core->context, &event->data.radio, located ? &fix : NULL)) {
      core->view.storage_ok = false;
      core->view.storage_errors++;
    }
  } else if (event->kind == QM_STOCK_BLE) {
    qm_core_observe(core, &event->data.ble);
  } else if (event->kind == QM_STOCK_WIFI) {
    const wardrive_capture_ap_t *ap = &event->data.ap;
    qm_observation_t observation = {.source = QM_WIFI,
                                    .received_ms = ap->received_ms,
                                    .rssi = ap->rssi,
                                    .channel = ap->channel,
                                    .auth = ap->auth};
    memcpy(observation.mac, ap->bssid, sizeof(observation.mac));
    memcpy(observation.name, ap->ssid, sizeof(ap->ssid));
    qm_core_observe_with_fix(core, &observation, &ap->fix);
  }
}
esp_err_t quartermaster_service_start(quartermaster_owner_t owner) {
  if (!quartermaster_owner_valid(owner))
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_active, &expected, true)) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  atomic_store(&s_owner, owner);
  atomic_store(&s_failed, false);
  atomic_store(&s_stop, false);
  atomic_store(&s_pause, false);
  atomic_store(&s_dropped, 0);
  atomic_store(&s_last_poll, millis());
  memset(&s_snapshot, 0, sizeof(s_snapshot));
  s_snapshot.finishing = true;
  snprintf(s_snapshot.message, sizeof(s_snapshot.message), "Opening session");
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "quartermaster",
                                      QM_STOCK_STACK_BYTES,
                                      NULL,
                                      SYS_PRIO_BACKGROUND,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS)
    return ESP_OK;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.finishing = false;
  snprintf(s_snapshot.message, sizeof(s_snapshot.message), "Cannot allocate session worker");
  portEXIT_CRITICAL(&s_lock);
  atomic_store(&s_active, false);
  atomic_store(&s_failed, true);
  ESP_LOGE(TAG, "Worker allocation failed");
  led_signal_error();
  return ESP_ERR_NO_MEM;
}
esp_err_t quartermaster_service_control(quartermaster_owner_t owner,
                                        quartermaster_control_t control) {
  if (!quartermaster_owner_valid(owner) || control >= QUARTERMASTER_CONTROL_COUNT)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (atomic_load(&s_active) && (atomic_load(&s_owner) != owner || control == QUARTERMASTER_BAUD)) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  if (control == QUARTERMASTER_BAUD) {
    s_baud_selected = true;
    for (size_t i = 0; i < QM_STOCK_BAUD_COUNT; i++) {
      if (s_baud == BAUDS[i]) {
        s_baud = BAUDS[(i + 1) % QM_STOCK_BAUD_COUNT];
        break;
      }
    }
  } else if (control == QUARTERMASTER_STOP)
    atomic_store(&s_stop, true);
  else if (control == QUARTERMASTER_PAUSE)
    atomic_store(&s_pause, !atomic_load(&s_pause));
  else if (control == QUARTERMASTER_PAUSE_ON || control == QUARTERMASTER_PAUSE_OFF)
    atomic_store(&s_pause, control == QUARTERMASTER_PAUSE_ON);
  else {
    uint32_t now = millis(), until = atomic_load(&s_quiet_until);
    bool quiet = control == QUARTERMASTER_QUIET_ON ||
                 (control == QUARTERMASTER_QUIET && (int32_t)(until - now) <= 0);
    atomic_store(&s_quiet_until, quiet ? now + QM_STOCK_QUIET_MS : 0);
  }
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}
void quartermaster_service_snapshot(qm_snapshot_t *out) {
  if (out == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out = s_snapshot;
  out->gps_baud = s_baud;
  portEXIT_CRITICAL(&s_lock);
  quartermaster_radio_snapshot(out);
  out->quiet_until_ms = atomic_load(&s_quiet_until);
  out->quiet = out->quiet_until_ms != 0 && (int32_t)(out->quiet_until_ms - millis()) > 0;
  if (!atomic_load(&s_active)) {
    out->gps_online = false;
    out->has_fix = false;
    out->storage_ok = out->storage_errors == 0 && vfs_sdcard_is_mounted();
    out->radio_ok =
        !atomic_load(&s_failed) && resource_available(RES_WIFI, RES_LANE_MAIN, RES_OWNER_UI);
  }
}
bool quartermaster_service_active(void) {
  return atomic_load(&s_active);
}
quartermaster_owner_t quartermaster_service_owner(void) {
  return (quartermaster_owner_t)atomic_load(&s_owner);
}
void quartermaster_service_disconnect(void) {
  quartermaster_node_cancel(QUARTERMASTER_OWNER_COMPANION);
  if (atomic_load(&s_active) && atomic_load(&s_owner) == QUARTERMASTER_OWNER_COMPANION)
    atomic_store(&s_stop, true);
}
void quartermaster_service_keepalive(void) {
  atomic_store(&s_last_poll, millis());
}

static void worker(void *argument) {
  (void)argument;
  qm_core_t *core = heap_caps_calloc(1, sizeof(*core), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t *queue_bytes = heap_caps_malloc(QM_STOCK_QUEUE_DEPTH * sizeof(quartermaster_event_t),
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  qm_storage_t storage = {0};
  bool has_sd = false, has_capture = false, has_storage = false;
  uint32_t ble_session = SPI_SESSION_INVALID_ID, minimum_ms = millis();
  esp_err_t error = ESP_OK;
  if (core == NULL || queue_bytes == NULL) {
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  qm_config_t config;
  qm_config_defaults(&config);
  qm_core_init(core, &config);
  has_sd = quartermaster_storage_acquire();
  if (!has_sd || !vfs_sdcard_is_mounted() || usb_msc_get_state() != USB_MSC_IDLE) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  qm_storage_recover(QM_STOCK_ROOT);
  qm_storage_config(QM_STOCK_ROOT "/quartermaster.conf", &config);
  portENTER_CRITICAL(&s_lock);
  if (s_baud_selected)
    config.gps_baud = s_baud;
  else
    s_baud = config.gps_baud;
  portEXIT_CRITICAL(&s_lock);
  qm_core_init(core, &config);
  core->record = qm_storage_observation;
  core->alert = qm_storage_alert;
  core->context = &storage;
  if (!qm_storage_open(&storage, QM_STOCK_ROOT, esp_random())) {
    error = ESP_FAIL;
    goto cleanup;
  }
  has_storage = true;
  core->view.storage_ok = true;
  QueueHandle_t queue = xQueueCreateStatic(
      QM_STOCK_QUEUE_DEPTH, sizeof(quartermaster_event_t), queue_bytes, &s_queue_control);
  if (queue == NULL) {
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  portENTER_CRITICAL(&s_lock);
  s_queue = queue;
  portEXIT_CRITICAL(&s_lock);
  wardrive_capture_config_t capture = {.band = SPI_WIFI_BAND_DUAL,
                                       .keep_connection = true,
                                       .gps_baud = config.gps_baud,
                                       .on_ap = on_ap,
                                       .on_nmea = on_nmea};
  error = wardrive_capture_start(&capture);
  if (error != ESP_OK)
    goto cleanup;
  has_capture = true;
  for (;;) {
    wardrive_status_t startup;
    wardrive_get_status(&startup);
    if (atomic_load(&s_stop)) {
      wardrive_stop();
      goto cleanup;
    }
    if (!startup.running) {
      error = startup.radio_error;
      goto cleanup;
    }
    if (startup.capture_ready)
      break;
    vTaskDelay(pdMS_TO_TICKS(QM_STOCK_TICK_MS));
  }
  if (resource_available(RES_BLE, RES_LANE_MAIN, RES_OWNER_UI))
    ble_session = spi_session_start(SPI_ID_BT_APP_SNIFFER, NULL, 0, on_ble, NULL);
  atomic_store(&s_ble_session, ble_session);
  core->view.ble_ok = ble_session != SPI_SESSION_INVALID_ID;
  qm_core_start(core, minimum_ms);
  uint32_t last_flush = minimum_ms, last_sound = minimum_ms - QM_STOCK_SOUND_GAP_MS;
  uint32_t previous_drops = 0, sounded = 0, capture_drops = 0, uart_errors = 0;
  ESP_LOGI(TAG, "Drive started");
  led_signal_info();
  for (;;) {
    uint32_t now = millis();
    if (atomic_load(&s_owner) == QUARTERMASTER_OWNER_COMPANION &&
        now - atomic_load(&s_last_poll) >= QM_STOCK_LEASE_MS)
      atomic_store(&s_stop, true);
    core->view.quiet_until_ms = atomic_load(&s_quiet_until);
    core->view.quiet =
        core->view.quiet_until_ms != 0 && (int32_t)(core->view.quiet_until_ms - now) > 0;
    bool paused = atomic_load(&s_pause);
    if (core->view.paused && !paused)
      minimum_ms = now;
    core->view.paused = paused;
    wardrive_pause(paused);
    if (!core->view.storage_ok)
      atomic_store(&s_stop, true);
    if (atomic_load(&s_stop)) {
      core->view.finishing = true;
      wardrive_stop();
    }
    quartermaster_event_t event;
    for (size_t i = 0; i < QM_STOCK_QUEUE_DEPTH && xQueueReceive(queue, &event, 0) == pdTRUE; i++)
      observe(core, &event, minimum_ms);
    uint32_t dropped = atomic_load(&s_dropped);
    if (dropped != previous_drops) {
      wardrive_gps_init(&core->gps);
      memset(core->fixes, 0, sizeof(core->fixes));
      core->fix_count = core->fix_head = 0;
      core->view.dropped += dropped - previous_drops;
      previous_drops = dropped;
    }
    qm_core_tick(core, now);
    wardrive_status_t status;
    wardrive_get_status(&status);
    core->view.dropped += status.dropped - capture_drops;
    capture_drops = status.dropped;
    if (status.uart_errors != uart_errors) {
      wardrive_gps_init(&core->gps);
      memset(core->fixes, 0, sizeof(core->fixes));
      core->fix_count = core->fix_head = 0;
      core->view.has_fix = false;
      uart_errors = status.uart_errors;
    }
    core->view.gps_errors = status.checksum_errors + status.uart_errors;
    core->view.radio_ok = status.running && status.radio_error == ESP_OK;
    core->view.ble_ok = ble_session != SPI_SESSION_INVALID_ID && spi_session_is_active(ble_session);
    core->view.power_ok = true;
    if (status.radio_error != ESP_OK)
      snprintf(core->view.message,
               sizeof(core->view.message),
               "Capture: %s",
               esp_err_to_name(status.radio_error));
    if (now - last_flush >= QM_STOCK_FLUSH_MS) {
      if (!qm_storage_flush(&storage)) {
        core->view.storage_ok = false;
        core->view.storage_errors++;
        atomic_store(&s_stop, true);
      }
      last_flush = now;
    }
    if (core->view.alert_count != sounded && now - last_sound >= QM_STOCK_SOUND_GAP_MS) {
      sounded = core->view.alert_count;
      if (!core->view.quiet && !atomic_load(&s_stop)) {
        const audio_note_t note = {QM_STOCK_NOTE_HZ, QM_STOCK_NOTE_MS};
        esp_err_t sound = audio_i2s_play_song(&note, 1, QM_STOCK_NOTE_AMPLITUDE);
        if (sound != ESP_OK)
          snprintf(core->view.message,
                   sizeof(core->view.message),
                   "Alert saved; speaker busy/unavailable");
        led_signal_warning();
      }
      last_sound = now;
    }
    publish(core);
    if (!status.running) {
      error = status.radio_error;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(QM_STOCK_TICK_MS));
  }
cleanup:
  if (has_capture) {
    wardrive_stop();
    while (wardrive_is_running())
      vTaskDelay(pdMS_TO_TICKS(QM_STOCK_TICK_MS));
  }
  atomic_store(&s_ble_session, SPI_SESSION_INVALID_ID);
  if (ble_session != SPI_SESSION_INVALID_ID) {
    for (;;) {
      esp_err_t stopped = spi_session_stop(ble_session);
      if (stopped == ESP_OK || stopped == ESP_ERR_NOT_FOUND)
        break;
      core->view.finishing = true;
      snprintf(core->view.message,
               sizeof(core->view.message),
               "Waiting for BLE shutdown: %s",
               esp_err_to_name(stopped));
      publish(core);
      vTaskDelay(pdMS_TO_TICKS(QM_STOCK_CLEANUP_RETRY_MS));
    }
  }
  portENTER_CRITICAL(&s_lock);
  QueueHandle_t old_queue = s_queue;
  s_queue = NULL;
  portEXIT_CRITICAL(&s_lock);
  if (old_queue != NULL) {
    quartermaster_event_t event;
    while (xQueueReceive(old_queue, &event, 0) == pdTRUE)
      observe(core, &event, minimum_ms);
    vQueueDelete(old_queue);
  }
  if (core != NULL) {
    qm_core_stop(core);
    core->view.finishing = false;
    core->view.ble_ok = false;
    if (has_storage && !qm_storage_finish(&storage, &core->view)) {
      core->view.storage_errors++;
      core->view.storage_ok = false;
      error = ESP_FAIL;
    }
    snprintf(core->view.message,
             sizeof(core->view.message),
             "%s",
             error == ESP_OK ? "Drive saved"
             : has_storage   ? "Session stopped with errors; inspect files"
                             : "Check SD, GPS pins and radio ownership");
    publish(core);
  }
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Drive saved and resources released");
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Session failed: %s", esp_err_to_name(error));
    led_signal_error();
  }
  atomic_store(&s_failed, error != ESP_OK);
  if (core == NULL) {
    portENTER_CRITICAL(&s_lock);
    s_snapshot.finishing = false;
    snprintf(s_snapshot.message, sizeof(s_snapshot.message), "Session allocation failed");
    portEXIT_CRITICAL(&s_lock);
  }
  free(queue_bytes);
  free(core);
  if (has_sd)
    quartermaster_storage_release();
  atomic_store(&s_active, false);
  vTaskDeleteWithCaps(NULL);
}
