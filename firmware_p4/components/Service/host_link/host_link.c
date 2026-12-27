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

#include "host_link.h"
#include "led_control.h"
#include "host_pc_monitor.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "host_link_apps.h"
#include "host_link_audio.h"
#include "host_link_badusb.h"
#include "host_link_config.h"
#include "host_link_dispatch.h"
#include "companion_session.h"
#include "host_link_files.h"
#include "host_link_ir.h"
#include "host_link_ir_files.h"
#include "host_link_rf.h"
#include "host_link_port_scan.h"
#include "host_link_port_archive.h"
#include "host_link_gpio.h"
#include "host_link_header_spi.h"
#include "host_link_hotspot.h"
#include "host_link_ethernet.h"
#include "host_link_wallpaper.h"
#include "host_link_rfid_store.h"
#include "host_link_rfid.h"
#include "rfid_service.h"
#include "host_link_nfc_store.h"
#include "host_link_nfc_mutation.h"
#include "host_link_nfc_protocol.h"
#include "host_link_apdu.h"
#include "host_link_emv.h"
#include "host_link_nfc_config.h"
#include "host_link_nfc_catalog.h"
#include "host_link_nfc_dictionary.h"
#include "host_link_nfc_p2p.h"
#include "host_link_ble_preset.h"
#include "host_link_usb_route.h"
#include "host_link_charge.h"
#include "host_link_identity.h"
#include "host_link_power_regs.h"
#include "host_link_supply.h"
#include "host_link_i2c_scan.h"
#include "host_link_local_rf.h"
#include "host_link_led.h"
#include "host_link_lora.h"
#include "host_link_lora_lab.h"
#include "host_link_sec.h"
#include "host_link_state.h"
#include "host_link_stream.h"
#include "host_link_subghz.h"
#include "host_link_theme.h"
#include "host_link_update.h"
#include "host_link_scripts.h"
#include "host_link_player.h"
#include "host_link_storage.h"
#include "host_link_storage_test.h"
#include "host_link_wifi_capture.h"
#include "host_link_storage_format.h"
#include "host_link_speaker.h"
#include "host_link_rf_audio.h"
#include "host_link_recorder.h"
#include "host_link_motion.h"
#include "host_link_quartermaster.h"
#include "quartermaster_service.h"
#include "quartermaster_radio.h"
#include "quartermaster_upload.h"
#include "host_link_auth.h"
#include "host_link_time.h"
#include "host_link_audio_spectrum.h"
#include "host_link_diag.h"
#include "lvgl_screen_share.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "spi_timeouts.h"

static const char *TAG = "HOST_LINK";

// Largest host frame we accept/emit. Commands are small; file-write chunks and
// stream batches are the big ones — keep some headroom.
#define HOST_LINK_MAX_FRAME    4096
#define HOST_LINK_BODY_HDR     3   // type + category + op
#define HOST_LINK_LOG_TEXT_MAX 240 // per-LOG-frame text cap (keeps the payload small)

static host_link_writer_t s_writer = NULL;
static host_link_writer_t s_web_writer = NULL;
static host_link_writer_t s_ble_writer = NULL; // identifies the BLE transport
static __thread bool s_is_emitting = false;
// Host framing is CPU-only and does not require DMA-capable internal RAM.
// Keep both 4 KB staging buffers in PSRAM so USB/BLE transport support does
// not permanently consume the radio/display heap.
EXT_RAM_BSS_ATTR static uint8_t s_acc[HOST_LINK_MAX_FRAME]; // reassembly accumulator
static size_t s_acc_len = 0;
static uint32_t s_tx_counter = 0;
static SemaphoreHandle_t s_lock = NULL;
// Lock order: TX recursive mutex -> security recursive mutex. Neither is ever
// taken by ingress/line-state callbacks. The state spinlock protects only small
// snapshots; no queue, crypto, transport, handler or teardown runs under it.
static portMUX_TYPE s_state_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_generation = 1;
static uint32_t s_ready_generation = 0;
static uint32_t s_worker_generation = 0;
static uint32_t s_retired_generation = 0;
static host_link_writer_t s_reserved_writer = NULL;
static uint32_t s_dispatch_generation = 0;
static TaskHandle_t s_worker = NULL;
#define HOST_LINK_RX_CHUNK 64
#define HOST_LINK_RX_DEPTH 64
typedef struct {
  host_link_writer_t writer;
  uint32_t generation;
  uint8_t len;
  bool is_local_rf;
  uint8_t data[HOST_LINK_RX_CHUNK];
} rx_item_t;
static QueueHandle_t s_rx_queue = NULL;
static StaticQueue_t s_rx_queue_control;
static uint8_t *s_rx_queue_storage;
static bool s_initialized = false;
static bool s_started = false;
static atomic_bool s_has_gatt_session = false;
static atomic_bool s_has_tracker_session;
static bool s_is_gatt_stopping = false;
static void host_link_worker(void *arg);
static void reconcile_session(void);
static void parse_bytes(const uint8_t *data, size_t len);
static void teardown_session(void);
static void stop_gatt_session(void);
static void stop_tracker_session(void);
static void observe_gatt_status(const uint8_t *data, uint8_t length);

static void process_frame(const uint8_t *frame, size_t total);
static void handle_hello(const uint8_t *payload, uint16_t plen);
static void dispatch_cmd(uint8_t category, uint8_t op, const uint8_t *payload, uint8_t plen);
static uint8_t status_from_err(esp_err_t err);
static void emit_frame(uint32_t generation,
                       uint8_t type,
                       uint8_t category,
                       uint8_t op,
                       const uint8_t *payload,
                       uint16_t payload_len);
static void
send_resp(uint8_t category, uint8_t op, uint8_t status, const uint8_t *data, uint16_t data_len);
static void register_builtins(void);
static uint8_t screen_share_shim(uint16_t cmd,
                                 const uint8_t *payload,
                                 uint16_t plen,
                                 uint8_t *out,
                                 uint16_t out_cap,
                                 uint16_t *out_len);

esp_err_t host_link_init(void) {
  if (s_initialized)
    return ESP_OK;
  if (s_lock == NULL) {
    s_lock = xSemaphoreCreateRecursiveMutex();
    if (s_lock == NULL)
      return ESP_ERR_NO_MEM;
  }
  s_acc_len = 0;
  s_tx_counter = 0;

  esp_err_t err = host_local_rf_init();
  if (err != ESP_OK)
    return err;
  err = host_link_sec_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Security init failed: %s", esp_err_to_name(err));
    return err;
  }

  register_builtins();
  s_initialized = true;
#ifdef HOST_LINK_TEST
  return host_link_start_worker();
#else
  ESP_LOGI(TAG, "Host link initialized; worker deferred until transport use");
  return ESP_OK;
#endif
}

esp_err_t host_link_start_worker(void) {
  if (!s_initialized || s_lock == NULL)
    return ESP_ERR_INVALID_STATE;
  xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
  if (s_started) {
    (void)host_link_log_init();
    xSemaphoreGiveRecursive(s_lock);
    return ESP_OK;
  }
  if (s_rx_queue == NULL) {
    s_rx_queue_storage = heap_caps_malloc(HOST_LINK_RX_DEPTH * sizeof(rx_item_t),
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_rx_queue_storage == NULL) {
      ESP_LOGE(TAG, "Cannot allocate RX queue in PSRAM");
      xSemaphoreGiveRecursive(s_lock);
      return ESP_ERR_NO_MEM;
    }
    s_rx_queue = xQueueCreateStatic(
        HOST_LINK_RX_DEPTH, sizeof(rx_item_t), s_rx_queue_storage, &s_rx_queue_control);
    if (s_rx_queue == NULL) {
      heap_caps_free(s_rx_queue_storage);
      s_rx_queue_storage = NULL;
      ESP_LOGE(TAG, "Cannot create RX queue");
      xSemaphoreGiveRecursive(s_lock);
      return ESP_ERR_NO_MEM;
    }
  }
#ifndef HOST_LINK_TEST
  if (s_worker == NULL && xTaskCreatePinnedToCore(host_link_worker,
                                                  "host_link",
                                                  8192,
                                                  NULL,
                                                  SYS_PRIO_SERVICE_HI,
                                                  &s_worker,
                                                  SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create command worker");
    vQueueDelete(s_rx_queue);
    s_rx_queue = NULL;
    heap_caps_free(s_rx_queue_storage);
    s_rx_queue_storage = NULL;
    xSemaphoreGiveRecursive(s_lock);
    return ESP_ERR_NO_MEM;
  }
#endif
  (void)host_link_log_init();
  __atomic_store_n(&s_started, true, __ATOMIC_RELEASE);
  xSemaphoreGiveRecursive(s_lock);
  ESP_LOGI(TAG, "Host link worker started");
  return ESP_OK;
}

bool host_link_transport_reserve(host_link_writer_t writer) {
  if (writer == NULL)
    return false;
  portENTER_CRITICAL(&s_state_lock);
  bool can_reserve = (s_reserved_writer == NULL || s_reserved_writer == writer) &&
                     (s_writer == NULL || s_writer == writer);
  if (can_reserve)
    s_reserved_writer = writer;
  portEXIT_CRITICAL(&s_state_lock);
  return can_reserve;
}

bool host_link_transport_unreserve(host_link_writer_t writer) {
  if (!host_link_operations_are_idle())
    return false;
  portENTER_CRITICAL(&s_state_lock);
  bool is_retired = s_writer == NULL && s_retired_generation == s_generation;
  bool can_release = s_reserved_writer == writer && is_retired;
  if (can_release)
    s_reserved_writer = NULL;
  portEXIT_CRITICAL(&s_state_lock);
  return can_release;
}

bool host_link_session_acquire(host_link_writer_t writer) {
  if (writer == NULL || !__atomic_load_n(&s_started, __ATOMIC_ACQUIRE))
    return false;
  portENTER_CRITICAL(&s_state_lock);
  bool ok = (s_writer == NULL || s_writer == writer) &&
            (s_reserved_writer == NULL || s_reserved_writer == writer);
  if (ok && s_writer != writer) {
    s_writer = writer;
    if (++s_generation == 0)
      ++s_generation;
    s_ready_generation = 0;
  }
  portEXIT_CRITICAL(&s_state_lock);
  if (ok && s_rx_queue != NULL) {
    const rx_item_t wake = {0};
    xQueueSend(s_rx_queue, &wake, 0);
  }
  return ok;
}

static void release_generation(host_link_writer_t writer, uint32_t generation) {
  portENTER_CRITICAL(&s_state_lock);
  bool owned =
      (writer != NULL && s_writer == writer && (generation == 0 || generation == s_generation));
  if (owned) {
    s_writer = NULL;
    if (++s_generation == 0)
      ++s_generation;
    s_ready_generation = 0;
  }
  portEXIT_CRITICAL(&s_state_lock);
  if (owned && s_rx_queue != NULL) {
    const rx_item_t wake = {0};
    xQueueSend(s_rx_queue, &wake, 0);
  }
}

void host_link_session_release(host_link_writer_t writer) {
  release_generation(writer, 0);
}

void host_link_session_release_generation(host_link_writer_t writer, uint32_t generation) {
  if (generation != 0)
    release_generation(writer, generation);
}

bool host_link_peripherals_are_idle(void) {
  return !quartermaster_service_active() && !host_ethernet_is_active() &&
         !host_wifi_capture_is_active() && !host_stream_is_active() &&
         !atomic_load(&s_has_tracker_session) && !atomic_load(&s_has_gatt_session) &&
         !lvgl_screen_share_is_running() && !host_ir_is_active() && !host_subghz_is_active() &&
         !host_lora_is_active() && !host_lora_lab_is_active() && !host_rf_is_active() &&
         !host_badusb_is_active() && !host_scripts_is_active() && !host_player_is_active() &&
         !host_port_scan_is_active() && !host_port_archive_is_active() && !host_gpio_is_active() &&
         !host_header_spi_is_active() && !host_wallpaper_is_active() && !host_speaker_is_active() &&
         !host_rf_audio_is_active() && !host_recorder_is_active() && !host_motion_is_active() &&
         !host_auth_is_active() && !host_audio_spectrum_is_active() &&
         !host_storage_format_is_active() && !host_storage_test_is_active() &&
         !host_nfc_mutation_is_active() && !host_nfc_protocol_is_active() &&
         !host_apdu_is_active() && !host_emv_is_active() && !host_nfc_config_is_active() &&
         !host_nfc_dictionary_is_active() && !host_nfc_p2p_is_active() &&
         !host_nfc_catalog_is_active() && !rfid_service_is_active();
}

bool host_link_operations_are_idle(void) {
  return !host_usb_route_is_active() && host_link_peripherals_are_idle();
}

bool host_link_session_is_retired(void) {
  if (!__atomic_load_n(&s_started, __ATOMIC_ACQUIRE))
    return true;
  portENTER_CRITICAL(&s_state_lock);
  bool is_retired = s_writer == NULL && s_retired_generation == s_generation;
  portEXIT_CRITICAL(&s_state_lock);
  return is_retired;
}

bool host_link_session_owns(host_link_writer_t writer) {
  return host_link_session_generation(writer) != 0;
}

void host_link_reset_rx(void) {
  portENTER_CRITICAL(&s_state_lock);
  if (++s_generation == 0)
    ++s_generation;
  s_ready_generation = 0;
  portEXIT_CRITICAL(&s_state_lock);
  if (s_rx_queue != NULL) {
    const rx_item_t wake = {0};
    xQueueSend(s_rx_queue, &wake, 0);
  }
}

uint32_t host_link_session_generation(host_link_writer_t writer) {
  portENTER_CRITICAL(&s_state_lock);
  uint32_t generation = writer != NULL && writer == s_writer ? s_generation : 0;
  portEXIT_CRITICAL(&s_state_lock);
  return generation;
}

bool host_link_generation_matches(host_link_writer_t writer, uint32_t generation) {
  return generation != 0 && host_link_session_generation(writer) == generation;
}

uint32_t host_link_output_generation(void) {
  // A command that was already executing at disconnect must not borrow the
  // next owner's generation for its response or a newly spawned producer.
  if (s_worker != NULL && xTaskGetCurrentTaskHandle() == s_worker)
    return s_dispatch_generation;
  portENTER_CRITICAL(&s_state_lock);
  uint32_t generation = s_ready_generation;
  portEXIT_CRITICAL(&s_state_lock);
  return generation;
}

bool host_link_feed(host_link_writer_t writer,
                    uint32_t generation,
                    const uint8_t *data,
                    size_t len) {
  if (data == NULL || len == 0 || s_rx_queue == NULL ||
      !host_link_generation_matches(writer, generation))
    return false;
  while (len != 0) {
    if (!host_link_generation_matches(writer, generation))
      return false;
    rx_item_t item = {.writer = writer, .generation = generation};
    item.len = len > sizeof(item.data) ? sizeof(item.data) : len;
    memcpy(item.data, data, item.len);
    if (xQueueSend(s_rx_queue, &item, 0) != pdTRUE) {
      // Dropping a middle chunk would splice frames. Fail closed and require
      // a fresh open/HELLO instead; callback never waits for queue space.
      host_link_session_release_generation(writer, generation);
      return false;
    }
    data += item.len;
    len -= item.len;
  }
  return true;
}

static void teardown_session(void) {
  host_ethernet_stop();
  stop_tracker_session();
  stop_gatt_session();
  host_scripts_stop();
  host_player_stop();
  host_port_scan_stop();
  host_port_archive_stop();
  host_wallpaper_stop();
  host_speaker_stop();
  host_rf_audio_stop();
  host_recorder_stop();
  host_motion_stop();
  quartermaster_radio_cancel(QUARTERMASTER_OWNER_COMPANION);
  quartermaster_service_disconnect();
  quartermaster_upload_cancel(QUARTERMASTER_OWNER_COMPANION);
  host_auth_stop();
  host_audio_spectrum_stop();
  host_storage_format_stop();
  host_storage_test_stop();
  host_wifi_capture_stop();
  host_nfc_mutation_stop();
  host_nfc_protocol_disconnect();
  host_apdu_disconnect();
  host_emv_disconnect();
  host_nfc_config_disconnect();
  host_nfc_catalog_disconnect();
  host_nfc_dictionary_stop();
  host_nfc_p2p_disconnect();
  host_gpio_stop();
  host_header_spi_stop();
  host_badusb_stop();
  host_stream_teardown();
  lvgl_screen_share_stop();
  host_ir_stop_rx();
  host_ir_files_close();
  host_subghz_stop();
  host_lora_stop();
  host_lora_lab_stop();
  host_rfid_disconnect();
  host_rf_stop();
  host_usb_route_stop();
}

static void reconcile_session(void) {
  host_ethernet_tick();
  host_apdu_tick();
  host_usb_route_tick();
  if (host_usb_route_is_pending() && host_usb_route_result() != ESP_ERR_NOT_FINISHED)
    host_usb_route_stop();
  if (s_is_gatt_stopping)
    stop_gatt_session();
  for (;;) {
    portENTER_CRITICAL(&s_state_lock);
    uint32_t generation = s_generation;
    bool has_writer = s_writer != NULL;
    portEXIT_CRITICAL(&s_state_lock);
    if (s_worker_generation == generation) {
      if (!has_writer && !host_link_operations_are_idle())
        teardown_session();
      return;
    }
    // Worker alone owns the accumulator. Wait out any old TX before replacing
    // keys, but release TX before stopping tasks that might themselves emit.
    xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
    host_link_sec_reset();
    s_tx_counter = 0;
    xSemaphoreGiveRecursive(s_lock);
    s_acc_len = 0;
    s_dispatch_generation = 0;
    teardown_session();
    s_worker_generation = generation;
    portENTER_CRITICAL(&s_state_lock);
    s_retired_generation = generation;
    portEXIT_CRITICAL(&s_state_lock);
  }
}

esp_err_t host_link_schedule_local_rf(void) {
  if (s_rx_queue == NULL || xTaskGetCurrentTaskHandle() == s_worker)
    return ESP_ERR_INVALID_STATE;
  const rx_item_t item = {.is_local_rf = true};
  return xQueueSend(s_rx_queue, &item, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static bool pump(TickType_t wait) {
  reconcile_session();
  rx_item_t item;
  if (xQueueReceive(s_rx_queue, &item, wait) != pdTRUE)
    return false;
  reconcile_session();
  if (item.is_local_rf) {
    host_local_rf_process();
  } else if (item.len != 0 && host_link_generation_matches(item.writer, item.generation)) {
    s_dispatch_generation = item.generation;
    parse_bytes(item.data, item.len);
    s_dispatch_generation = 0;
  }
  reconcile_session();
  return true;
}

static void host_link_worker(void *arg) {
  (void)arg;
  for (;;)
    pump(pdMS_TO_TICKS(100));
}

#ifdef HOST_LINK_TEST
bool host_link_test_pump(void) {
  s_worker = xTaskGetCurrentTaskHandle();
  return pump(0);
}
#endif

bool host_link_is_emitting(void) {
  return s_is_emitting;
}

static void parse_bytes(const uint8_t *data, size_t len) {
  if (data == NULL || len == 0)
    return;

  for (size_t i = 0; i < len; i++) {
    if (s_acc_len < sizeof(s_acc)) {
      s_acc[s_acc_len++] = data[i];
    } else {
      // Overflow: drop the oldest half to recover sync rather than wedging.
      memmove(s_acc, s_acc + sizeof(s_acc) / 2, sizeof(s_acc) / 2);
      s_acc_len = sizeof(s_acc) / 2;
      s_acc[s_acc_len++] = data[i];
    }
  }

  // Parse as many complete frames as the accumulator holds.
  for (;;) {
    // Resync to MAGIC.
    if (s_acc_len >= 1 && s_acc[0] != HOST_LINK_MAGIC0) {
      size_t drop = 1;
      while (drop < s_acc_len && s_acc[drop] != HOST_LINK_MAGIC0)
        drop++;
      memmove(s_acc, s_acc + drop, s_acc_len - drop);
      s_acc_len -= drop;
    }
    if (s_acc_len < HOST_LINK_HDR_SIZE)
      return;
    if (s_acc[1] != HOST_LINK_MAGIC1) {
      // Second magic byte wrong — drop the first and retry.
      memmove(s_acc, s_acc + 1, s_acc_len - 1);
      s_acc_len -= 1;
      continue;
    }

    uint8_t flags = s_acc[3];
    uint16_t body_len = (uint16_t)s_acc[8] | ((uint16_t)s_acc[9] << 8);
    size_t mac = (flags & HOST_LINK_FLAG_AUTH) ? HOST_LINK_MAC_SIZE : 0;
    size_t total = HOST_LINK_HDR_SIZE + body_len + mac;

    if (body_len + HOST_LINK_HDR_SIZE + mac > sizeof(s_acc)) {
      // Bogus oversized length — drop the magic byte and resync.
      memmove(s_acc, s_acc + 1, s_acc_len - 1);
      s_acc_len -= 1;
      continue;
    }
    if (s_acc_len < total)
      return; // wait for the rest

    process_frame(s_acc, total);
    if (s_dispatch_generation == 0)
      return; // HELLO consumed/reset its transcript

    portENTER_CRITICAL(&s_state_lock);
    bool still_current = s_generation == s_worker_generation;
    portEXIT_CRITICAL(&s_state_lock);
    if (!still_current)
      return; // reconcile owns reset; no post-dispatch underflow

    memmove(s_acc, s_acc + total, s_acc_len - total);
    s_acc_len -= total;
  }
}

// Static functions

static void process_frame(const uint8_t *frame, size_t total) {
  uint8_t ver = frame[2];
  uint8_t flags = frame[3];
  uint32_t counter = (uint32_t)frame[4] | ((uint32_t)frame[5] << 8) | ((uint32_t)frame[6] << 16) |
                     ((uint32_t)frame[7] << 24);
  uint16_t body_len = (uint16_t)frame[8] | ((uint16_t)frame[9] << 8);
  (void)total;

  if (ver != HOST_LINK_VER || (flags & ~HOST_LINK_FLAG_AUTH) != 0) {
    ESP_LOGW(TAG, "Unsupported host-link version %u", ver);
    return;
  }
  if (body_len < HOST_LINK_BODY_HDR)
    return;

  const uint8_t *body = frame + HOST_LINK_HDR_SIZE;
  uint8_t type = body[0];
  uint8_t category = body[1];
  uint8_t op = body[2];
  const uint8_t *payload = body + HOST_LINK_BODY_HDR;
  uint16_t plen16 = body_len - HOST_LINK_BODY_HDR;

  // Pre-auth handshake: the only frame accepted before keys exist.
  if (type == HOST_TYPE_HELLO) {
    if (flags != 0 || category != 0 || op != 0)
      return;
    handle_hello(payload, plen16);
    return;
  }

  if (type == HOST_TYPE_HELLO_FINISH) {
    if (flags != HOST_LINK_FLAG_AUTH || category != 0 || op != 0 || plen16 != 0)
      return;
    const uint8_t *mac = frame + HOST_LINK_HDR_SIZE + body_len;
    size_t span_len = HOST_LINK_HDR_SIZE + body_len - 2;
    xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
    portENTER_CRITICAL(&s_state_lock);
    bool current = s_generation == s_dispatch_generation && s_ready_generation == s_generation;
    portEXIT_CRITICAL(&s_state_lock);
    if (current && host_link_sec_finish(frame + 2, span_len, mac, counter))
      emit_frame(s_dispatch_generation, HOST_TYPE_HELLO_READY, 0, 0, NULL, 0);
    xSemaphoreGiveRecursive(s_lock);
    return;
  }

  // Every other inbound frame must be authenticated: MAC-valid and fresh. The
  // MAC covers [VER .. end of BODY); the 16-byte MAC follows the body.
  if (!(flags & HOST_LINK_FLAG_AUTH) || !host_link_sec_is_authenticated()) {
    ESP_LOGW(TAG, "Dropping unauthenticated frame type 0x%02X", type);
    return;
  }
  const uint8_t *mac = frame + HOST_LINK_HDR_SIZE + body_len;
  size_t span_len = (size_t)(HOST_LINK_HDR_SIZE + body_len) - 2; // from VER (offset 2)
  if (!host_link_sec_verify_inbound(frame + 2, span_len, mac, counter)) {
    ESP_LOGW(TAG, "Dropping frame with bad MAC/counter (type 0x%02X)", type);
    return;
  }

  if (type != HOST_TYPE_CMD) {
    ESP_LOGW(TAG, "Ignoring non-CMD frame type 0x%02X from host", type);
    return;
  }
  portENTER_CRITICAL(&s_state_lock);
  bool current = s_dispatch_generation == s_generation && s_ready_generation == s_generation;
  portEXIT_CRITICAL(&s_state_lock);
  if (!current)
    return;

  // RF captures use request objects; other local handlers use the registry.
  // Unclaimed commands relay to the C5. Registered handlers may exceed the 255-byte relay cap
  // (file/IR/Sub-GHz chunks), so the cap only guards the relay path below.
  uint16_t cmd = SPI_CMD(category, op);
  EXT_RAM_BSS_ATTR static uint8_t scratch[HOST_FILE_CHUNK];
  if (cmd == SPI_ID_HOST_USB_ROUTE_SET || cmd == SPI_ID_HOST_USB_ROUTE_STATUS) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_usb_route_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if (host_usb_route_is_pending()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd == SPI_ID_HOST_BLE_PRESET_GET || cmd == SPI_ID_HOST_BLE_PRESET_SAVE ||
      cmd == SPI_ID_HOST_BLE_PRESET_STATUS) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_ble_preset_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if (cmd >= SPI_ID_NFC_P2P_START && cmd <= SPI_ID_NFC_P2P_STOP) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_p2p_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_nfc_p2p_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_CATALOG_START && cmd <= SPI_ID_NFC_CATALOG_STOP) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_catalog_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_nfc_catalog_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_DICT_START && cmd <= SPI_ID_NFC_DICT_ADD) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_dictionary_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_nfc_dictionary_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_CONFIG_START && cmd <= SPI_ID_NFC_CONFIG_SUBMIT) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_config_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_nfc_config_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_EMV_START && cmd <= SPI_ID_NFC_EMV_CARD) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_emv_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_emv_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_APDU_START && cmd <= SPI_ID_NFC_APDU_CLEAR) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_apdu_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_apdu_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_PROTOCOL_START && cmd <= SPI_ID_NFC_PROTOCOL_WRITE_T4T) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_protocol_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && host_nfc_protocol_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd >= SPI_ID_NFC_STORE_DELETE && cmd <= SPI_ID_NFC_IDENTIFIED_SAVE) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_mutation_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if (category == SPI_CAT_NFC && host_nfc_mutation_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd == SPI_ID_NFC_STORE_LIST) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_nfc_store_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if (cmd >= SPI_ID_RFID_START && cmd <= SPI_ID_RFID_TIMER) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_rfid_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if ((category == SPI_CAT_NFC || category == SPI_CAT_RFID) && rfid_service_is_active()) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd == SPI_ID_RFID_STORE_LIST || cmd == SPI_ID_RFID_STORE_ADD ||
      cmd == SPI_ID_RFID_STORE_DELETE) {
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = scratch,
                                 .capacity = sizeof(scratch)};
    uint8_t status = host_rfid_store_handle(&request);
    send_resp(category, op, status, scratch, request.out_length);
    return;
  }
  if (category == SPI_CAT_NFC || category == SPI_CAT_RFID) {
    uint8_t response[HOST_RF_IDENTIFIED_RESPONSE_MAX];
    host_rf_request_t request = {.command = cmd,
                                 .payload = payload,
                                 .length = plen16,
                                 .out = response,
                                 .capacity = sizeof(response)};
    uint8_t status = host_rf_handle(&request);
    send_resp(category, op, status, response, request.out_length);
    return;
  }
  // The host-link worker serializes callbacks and owns this response buffer.

  host_link_dispatch_request_t request = {.command = cmd,
                                          .payload = payload,
                                          .length = plen16,
                                          .out = scratch,
                                          .capacity = sizeof(scratch)};
  if (host_link_dispatch_invoke(&request)) {
    send_resp(category, op, request.status, scratch, request.out_length);
    return;
  }

  if (plen16 > SPI_MAX_PAYLOAD) {
    send_resp(category, op, SPI_STATUS_INVALID_ARG, NULL, 0);
    return;
  }
  dispatch_cmd(category, op, payload, (uint8_t)plen16);
}

static void handle_hello(const uint8_t *payload, uint16_t plen) {
  if (payload == NULL || plen != HOST_LINK_HELLO_SIZE || payload[0] != HOST_LINK_PAIR_VERSION) {
    ESP_LOGW(TAG, "HELLO rejected: invalid pairing payload size/version");
    return;
  }
  // Rekey is also a generation boundary. Invalidate queued input and every old
  // producer before deriving; do not let an old log precede the new ACK.
  portENTER_CRITICAL(&s_state_lock);
  bool current = s_generation == s_dispatch_generation && s_writer != NULL;
  bool is_web = s_writer != NULL && s_writer == s_web_writer;
  if (current) {
    if (++s_generation == 0)
      ++s_generation;
    s_ready_generation = 0;
  }
  uint32_t generation = s_generation;
  portEXIT_CRITICAL(&s_state_lock);
  if (!current)
    return;
  // No TX lock held during teardown (producers may be finishing a write).
  teardown_session();
  xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
  host_link_sec_reset();
  s_tx_counter = 0;
  uint8_t ack[HOST_LINK_HELLO_ACK_SIZE];
  size_t ack_len = 0;
  esp_err_t err = is_web ? host_link_sec_handle_web_hello(payload, plen, ack, sizeof(ack), &ack_len)
                         : host_link_sec_handle_hello(payload, plen, ack, sizeof(ack), &ack_len);
  if (err != ESP_OK) {
    xSemaphoreGiveRecursive(s_lock);
    ESP_LOGW(TAG, "HELLO rejected: %s", esp_err_to_name(err));
    return;
  }

  // HELLO_ACK travels unauthenticated (its proof is mac_psk in the payload).
  emit_frame(generation, HOST_TYPE_HELLO_ACK, 0x00, 0x00, ack, (uint16_t)ack_len);
  portENTER_CRITICAL(&s_state_lock);
  if (s_generation == generation && s_writer != NULL)
    s_ready_generation = generation;
  portEXIT_CRITICAL(&s_state_lock);
  xSemaphoreGiveRecursive(s_lock);
  // Discard trailing bytes from the previous transcript. The next ingress
  // chunk is tagged by the transport with the new generation.
  s_acc_len = 0;
  s_worker_generation = generation;
  s_dispatch_generation = 0;
}

static void dispatch_cmd(uint8_t category, uint8_t op, const uint8_t *payload, uint8_t plen) {
  // Phase 1: route every command through the existing SPI bridge HAL. Local P4
  // handlers (file ops, device state) are added in later phases.
  uint16_t cmd = SPI_CMD(category, op);
  spi_header_t resp_hdr = {0};
  uint8_t resp_buf[SPI_MAX_PAYLOAD];

  if (cmd == SPI_ID_BT_TRACKER_START && atomic_load(&s_has_tracker_session)) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  if (cmd == SPI_ID_BT_APP_GATT_EXP && atomic_load(&s_has_gatt_session)) {
    send_resp(category, op, SPI_STATUS_BUSY, NULL, 0);
    return;
  }
  esp_err_t ret = spi_bridge_send_command(
      cmd, payload, plen, &resp_hdr, resp_buf, sizeof(resp_buf), spi_bridge_get_timeout(cmd));
  if (cmd == SPI_ID_BT_TRACKER_START &&
      (ret == ESP_OK || ret == ESP_ERR_TIMEOUT || ret == ESP_ERR_INVALID_RESPONSE))
    atomic_store(&s_has_tracker_session, true);
  if (cmd == SPI_ID_BT_TRACKER_STOP && ret == ESP_OK)
    atomic_store(&s_has_tracker_session, false);
  if (cmd == SPI_ID_BT_APP_GATT_EXP &&
      (ret == ESP_OK || ret == ESP_ERR_TIMEOUT || ret == ESP_ERR_INVALID_RESPONSE)) {
    atomic_store(&s_has_gatt_session, true);
    s_is_gatt_stopping = ret != ESP_OK;
  }
  if (ret == ESP_OK && cmd == SPI_ID_BT_GATT_STATUS)
    observe_gatt_status(resp_buf, resp_hdr.length);
  if (cmd == SPI_ID_BT_GATT_STOP && atomic_load(&s_has_gatt_session))
    s_is_gatt_stopping = true;

  if (cmd == SPI_ID_WIFI_REGION_SET) {
    if (ret == ESP_OK) {
      ESP_LOGI(TAG, "Companion Wi-Fi region applied and saved");
      led_signal_info();
    } else {
      ESP_LOGW(TAG, "Companion Wi-Fi region not confirmed: %s", esp_err_to_name(ret));
      led_signal_warning();
    }
  }

  uint8_t status = status_from_err(ret);
  uint8_t data_len = (ret == ESP_OK) ? resp_hdr.length : 0;
  send_resp(category, op, status, resp_buf, data_len);
}

static void observe_gatt_status(const uint8_t *data, uint8_t length) {
  if (length != sizeof(spi_gatt_status_t))
    return;
  spi_gatt_status_t status;
  memcpy(&status, data, sizeof(status));
  if (status.state == SPI_GATT_IDLE || status.state == SPI_GATT_ERROR) {
    atomic_store(&s_has_gatt_session, false);
    s_is_gatt_stopping = false;
  }
}

static void stop_tracker_session(void) {
  if (!atomic_load(&s_has_tracker_session))
    return;
  esp_err_t error = spi_bridge_send_command(SPI_ID_BT_TRACKER_STOP,
                                            NULL,
                                            0,
                                            NULL,
                                            NULL,
                                            0,
                                            spi_bridge_get_timeout(SPI_ID_BT_TRACKER_STOP));
  if (error == ESP_OK)
    atomic_store(&s_has_tracker_session, false);
}

static void stop_gatt_session(void) {
  if (!atomic_load(&s_has_gatt_session))
    return;
  s_is_gatt_stopping = true;
  esp_err_t error = spi_bridge_send_command(
      SPI_ID_BT_GATT_STOP, NULL, 0, NULL, NULL, 0, spi_bridge_get_timeout(SPI_ID_BT_GATT_STOP));
  if (error != ESP_OK)
    return;
  spi_header_t header = {0};
  spi_gatt_status_t status = {0};
  error = spi_bridge_send_command(SPI_ID_BT_GATT_STATUS,
                                  NULL,
                                  0,
                                  &header,
                                  (uint8_t *)&status,
                                  sizeof(status),
                                  spi_bridge_get_timeout(SPI_ID_BT_GATT_STATUS));
  if (error == ESP_OK)
    observe_gatt_status((const uint8_t *)&status, header.length);
}

static uint8_t status_from_err(esp_err_t err) {
  switch (err) {
    case ESP_OK:
      return SPI_STATUS_OK;
    case ESP_ERR_INVALID_STATE:
      return SPI_STATUS_BUSY;
    case ESP_ERR_NOT_SUPPORTED:
      return SPI_STATUS_UNSUPPORTED;
    case ESP_ERR_INVALID_ARG:
      return SPI_STATUS_INVALID_ARG;
    default:
      return SPI_STATUS_ERROR;
  }
}

// Assemble and write one host frame. Holds s_lock across the counter bump and
// the transport write so frames stay atomic and the per-direction counter stays
// monotonic even when RESP (command worker) and LOG (log worker) race.
static void emit_frame(uint32_t generation,
                       uint8_t type,
                       uint8_t category,
                       uint8_t op,
                       const uint8_t *payload,
                       uint16_t payload_len) {
  if (generation == 0 || s_lock == NULL)
    return;

  EXT_RAM_BSS_ATTR static uint8_t frame[HOST_LINK_MAX_FRAME];
  if (payload_len >
      HOST_LINK_MAX_FRAME - HOST_LINK_HDR_SIZE - HOST_LINK_BODY_HDR - HOST_LINK_MAC_SIZE)
    return;
  uint16_t body_len = (uint16_t)(HOST_LINK_BODY_HDR + payload_len);

  // Handshake frames are always unauthenticated; everything else carries a MAC
  // once the session is up.
  bool is_handshake = (type == HOST_TYPE_HELLO || type == HOST_TYPE_HELLO_ACK);
  xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
  portENTER_CRITICAL(&s_state_lock);
  host_link_writer_t writer = s_writer;
  bool current = writer != NULL && generation == s_generation &&
                 (is_handshake || generation == s_ready_generation);
  portEXIT_CRITICAL(&s_state_lock);
  bool authed = !is_handshake && host_link_sec_is_authenticated();
  if (!current || (!is_handshake && !authed)) {
    xSemaphoreGiveRecursive(s_lock);
    return;
  }
  size_t span = (size_t)HOST_LINK_HDR_SIZE + body_len;
  size_t out_len = span + (authed ? HOST_LINK_MAC_SIZE : 0);
  if (out_len > sizeof(frame)) {
    xSemaphoreGiveRecursive(s_lock);
    return;
  }
  if (s_tx_counter == UINT32_MAX) {
    xSemaphoreGiveRecursive(s_lock);
    host_link_session_release_generation(writer, generation);
    return;
  }
  s_is_emitting = true;
  uint32_t counter = s_tx_counter++;

  frame[0] = HOST_LINK_MAGIC0;
  frame[1] = HOST_LINK_MAGIC1;
  frame[2] = HOST_LINK_VER;
  frame[3] = authed ? HOST_LINK_FLAG_AUTH : 0x00;
  frame[4] = (uint8_t)(counter & 0xFF);
  frame[5] = (uint8_t)((counter >> 8) & 0xFF);
  frame[6] = (uint8_t)((counter >> 16) & 0xFF);
  frame[7] = (uint8_t)((counter >> 24) & 0xFF);
  frame[8] = (uint8_t)(body_len & 0xFF);
  frame[9] = (uint8_t)((body_len >> 8) & 0xFF);
  frame[HOST_LINK_HDR_SIZE + 0] = type;
  frame[HOST_LINK_HDR_SIZE + 1] = category;
  frame[HOST_LINK_HDR_SIZE + 2] = op;
  if (payload_len > 0 && payload != NULL)
    memcpy(frame + HOST_LINK_HDR_SIZE + HOST_LINK_BODY_HDR, payload, payload_len);

  // MAC covers [VER .. end of BODY) and is appended after the body.
  if (authed && !host_link_sec_sign_outbound(frame + 2, span - 2, frame + span)) {
    s_is_emitting = false;
    xSemaphoreGiveRecursive(s_lock);
    return;
  }

  if (host_link_generation_matches(writer, generation))
    writer(generation, frame, out_len);
  s_is_emitting = false;
  xSemaphoreGiveRecursive(s_lock);
}

static void
send_resp(uint8_t category, uint8_t op, uint8_t status, const uint8_t *data, uint16_t data_len) {
  // [status][data...]. Sized for the largest local response (a file chunk).
  // Single-session guarantees only one dispatcher runs at a time.
  EXT_RAM_BSS_ATTR static uint8_t payload[1 + HOST_FILE_CHUNK];
  if (data_len > HOST_FILE_CHUNK)
    data_len = HOST_FILE_CHUNK;
  payload[0] = status;
  if (data_len > 0 && data != NULL)
    memcpy(payload + 1, data, data_len);
  emit_frame(
      s_dispatch_generation, HOST_TYPE_RESP, category, op, payload, (uint16_t)(1 + data_len));
}

// screen share exposes size_t out_cap; adapt it to the registry's uint16_t.
static uint8_t screen_share_shim(uint16_t cmd,
                                 const uint8_t *payload,
                                 uint16_t plen,
                                 uint8_t *out,
                                 uint16_t out_cap,
                                 uint16_t *out_len) {
  return lvgl_screen_share_handle(cmd, payload, plen, out, out_cap, out_len);
}

static void register_builtins(void) {
  static bool done = false;
  if (done)
    return;
  done = true;

  const host_link_handler_t builtins[] = {
      {SPI_CAT_WIFI,
       SPI_ID_HOST_WIFI_CAPTURE_START & 0xFF,
       SPI_ID_HOST_WIFI_CAPTURE_DETAILS & 0xFF,
       HOST_FILE_CHUNK,
       host_wifi_capture_handle,
       "wifi-sd-capture"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_SUPPLY_STATUS & 0xFF,
       SPI_ID_HOST_SUPPLY_STATUS & 0xFF,
       22,
       host_supply_handle,
       "supply-status"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_I2C_SCAN & 0xFF,
       SPI_ID_HOST_I2C_SCAN & 0xFF,
       19,
       host_i2c_scan_handle,
       "i2c-scan"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_SESSION_RESTART & 0xFF,
       SPI_ID_HOST_SESSION_RESTART & 0xFF,
       0,
       companion_session_restart_handle,
       "session_restart"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_POWER_REGISTERS & 0xFF,
       SPI_ID_HOST_POWER_REGISTERS & 0xFF,
       27,
       host_power_regs_handle,
       "power-registers"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_QUARTERMASTER_CONTROL & 0xFF,
       SPI_ID_HOST_QUARTERMASTER_STATUS & 0xFF,
       1024,
       host_quartermaster_handle,
       "quartermaster"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_MOTION_START & 0xFF,
       SPI_ID_HOST_MOTION_CONTROL & 0xFF,
       124,
       host_motion_handle,
       "motion"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_STORAGE_FORMAT_START & 0xFF,
       SPI_ID_HOST_STORAGE_FORMAT_STOP & 0xFF,
       HOST_FILE_CHUNK,
       host_storage_format_handle,
       "storage-format"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_STORAGE_TEST_START & 0xFF,
       SPI_ID_HOST_STORAGE_TEST_STOP & 0xFF,
       HOST_FILE_CHUNK,
       host_storage_test_handle,
       "storage-test"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_STORAGE_REMOUNT & 0xFF,
       SPI_ID_HOST_STORAGE_REMOUNT & 0xFF,
       sizeof(int32_t),
       host_storage_handle,
       "storage-remount"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_STORAGE_EJECT & 0xFF,
       SPI_ID_HOST_STORAGE_EJECT & 0xFF,
       sizeof(int32_t),
       host_storage_handle,
       "storage-eject"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_STORAGE_INFO & 0xFF,
       SPI_ID_HOST_STORAGE_INFO & 0xFF,
       HOST_FILE_CHUNK,
       host_storage_handle,
       "storage-info"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_WALLPAPER_GET & 0xFF,
       SPI_ID_HOST_WALLPAPER_CANCEL & 0xFF,
       HOST_FILE_CHUNK,
       host_wallpaper_handle,
       "wallpaper"},
      {SPI_CAT_ETHERNET,
       SPI_ID_HOST_ETHERNET_START & 0xFF,
       SPI_ID_HOST_ETHERNET_STOP & 0xFF,
       HOST_FILE_CHUNK,
       host_ethernet_handle,
       "ethernet-sharing"},
      {SPI_CAT_WIFI,
       SPI_ID_HOST_HOTSPOT_GET & 0xFF,
       SPI_ID_HOST_HOTSPOT_STATUS & 0xFF,
       HOST_FILE_CHUNK,
       host_hotspot_handle,
       "hotspot-preferences"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_HEADER_SPI_OPEN & 0xFF,
       SPI_ID_HOST_HEADER_SPI_STATUS & 0xFF,
       HOST_FILE_CHUNK,
       host_header_spi_handle,
       "header-spi"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_GPIO_INFO & 0xFF,
       SPI_ID_HOST_GPIO_CLOSE & 0xFF,
       HOST_FILE_CHUNK,
       host_gpio_handle,
       "gpio"},
      {SPI_CAT_WIFI,
       SPI_ID_HOST_PORT_ARCHIVE_BROWSE & 0xFF,
       SPI_ID_HOST_PORT_ARCHIVE_CLOSE & 0xFF,
       HOST_FILE_CHUNK,
       host_port_archive_handle,
       "port-archives"},
      {SPI_CAT_WIFI,
       SPI_ID_HOST_PORT_SCAN_START & 0xFF,
       SPI_ID_HOST_PORT_SCAN_RESULTS & 0xFF,
       HOST_FILE_CHUNK,
       host_port_scan_handle,
       "port-scanner"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_DIAGNOSTICS & 0xFF,
       SPI_ID_HOST_LAST_CRASH & 0xFF,
       HOST_FILE_CHUNK,
       host_diag_handle,
       "diagnostics"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_SCRIPT_START & 0xFF,
       SPI_ID_HOST_SCRIPT_AUTHORIZE & 0xFF,
       HOST_FILE_CHUNK,
       host_scripts_handle,
       "scripts"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_UPDATE_START & 0xFF,
       SPI_ID_HOST_UPDATE_CANCEL & 0xFF,
       HOST_FILE_DATA_MAX,
       host_update_handle,
       "online-update"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_PC_MONITOR & 0xFF,
       SPI_ID_SYSTEM_PC_MONITOR & 0xFF,
       1,
       host_pc_monitor_handle,
       "pc-monitor"},
      {SPI_CAT_SYSTEM,
       SPI_ID_FILE_LIST & 0xFF,
       SPI_ID_FILE_MKDIR & 0xFF,
       HOST_FILE_CHUNK,
       host_files_handle,
       "files"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_DEVICE_STATE & 0xFF,
       SPI_ID_SYSTEM_SET_SETTINGS & 0xFF,
       HOST_FILE_DATA_MAX,
       host_state_handle,
       "state"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_CONFIG_GET & 0xFF,
       SPI_ID_SYSTEM_CONFIG_GET & 0xFF,
       HOST_FILE_DATA_MAX,
       host_config_handle,
       "config-get"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_SET_THEME & 0xFF,
       SPI_ID_SYSTEM_SET_THEME & 0xFF,
       HOST_FILE_DATA_MAX,
       host_theme_handle,
       "theme"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_THEME_STATUS & 0xFF,
       SPI_ID_SYSTEM_THEME_STATUS & 0xFF,
       HOST_FILE_DATA_MAX,
       host_theme_handle,
       "theme-status"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_WEB_ACCOUNT_GET & 0xFF,
       SPI_ID_HOST_WEB_ACCOUNT_SET & 0xFF,
       HOST_LINK_WEB_USER_SIZE,
       host_link_sec_web_account_handle,
       "web_account"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_IDENTITY & 0xFF,
       SPI_ID_HOST_IDENTITY & 0xFF,
       43,
       host_identity_handle,
       "identity"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_CHARGE_REQUEST & 0xFF,
       SPI_ID_HOST_CHARGE_REQUEST & 0xFF,
       1,
       host_charge_handle,
       "charge-request"},
      {SPI_CAT_SYSTEM,
       SPI_ID_HOST_BATTERY_STATUS & 0xFF,
       SPI_ID_HOST_BATTERY_STATUS & 0xFF,
       HOST_FILE_DATA_MAX,
       host_diag_handle,
       "battery-status"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_CONFIG_SET & 0xFF,
       SPI_ID_SYSTEM_CONFIG_SET & 0xFF,
       HOST_FILE_DATA_MAX,
       host_config_handle,
       "config-set"},
      {SPI_CAT_SYSTEM,
       SPI_ID_SYSTEM_CONFIG_STATUS & 0xFF,
       SPI_ID_SYSTEM_CONFIG_STATUS & 0xFF,
       HOST_FILE_DATA_MAX,
       host_config_handle,
       "config-status"},
      {SPI_CAT_SYSTEM,
       SPI_ID_APP_LIST & 0xFF,
       SPI_ID_APP_GRANT & 0xFF,
       HOST_FILE_DATA_MAX,
       host_apps_handle,
       "apps"},
      {SPI_CAT_SESSION, 0x00, 0xFF, 8, host_stream_session_ctrl, "session"},
      {SPI_CAT_WIFI,
       SPI_ID_WIFI_APP_SNIFFER & 0xFF,
       SPI_ID_WIFI_APP_SNIFFER & 0xFF,
       8,
       host_stream_start,
       "wifi-sniffer"},
      {SPI_CAT_BT,
       SPI_ID_BT_APP_SNIFFER & 0xFF,
       SPI_ID_BT_APP_SNIFFER & 0xFF,
       8,
       host_stream_start,
       "ble-sniffer"},
      {SPI_CAT_BT,
       SPI_ID_BT_APP_SKIMMER & 0xFF,
       SPI_ID_BT_APP_TRACKER & 0xFF,
       8,
       host_stream_start,
       "ble-detectors"},
      {SPI_CAT_SCREEN, 0x00, 0xFF, 8, screen_share_shim, "screen"},
      {SPI_CAT_IR, 0x00, 0xFF, HOST_FILE_CHUNK, host_ir_handle, "ir"},
      {SPI_CAT_SUBGHZ, 0x00, 0xFF, HOST_FILE_CHUNK, host_subghz_handle, "subghz"},
      {SPI_CAT_AUDIO, 0x00, 0xFF, HOST_FILE_DATA_MAX, host_audio_handle, "audio"},
      {SPI_CAT_LED, 0x00, 0xFF, 8, host_led_handle, "led"},
      {SPI_CAT_TIME, 0x00, 0xFF, HOST_FILE_DATA_MAX, host_time_handle, "clock"},
      {SPI_CAT_AUTH, 0x00, 0xFF, HOST_FILE_DATA_MAX, host_auth_handle, "authenticator"},
      {SPI_CAT_BADUSB, 0x00, 0xFF, HOST_FILE_DATA_MAX, host_badusb_handle, "badusb"},
      {SPI_CAT_LORACFG, 0x00, 0xFF, HOST_FILE_DATA_MAX, host_lora_handle, "loracfg"},
      {SPI_CAT_LORACHAT, 0x00, 0xFF, HOST_FILE_DATA_MAX, host_lora_handle, "lorachat"},
  };
  _Static_assert(sizeof(builtins) / sizeof(builtins[0]) + HOST_LINK_DYNAMIC_HANDLERS <=
                     HOST_LINK_MAX_HANDLERS,
                 "Companion dispatch table capacity exceeded");
  for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
    esp_err_t err = host_link_register(&builtins[i]);
    if (err != ESP_OK)
      ESP_LOGE(TAG, "register builtin '%s' failed: %s", builtins[i].name, esp_err_to_name(err));
  }
}

bool host_link_is_ble_transport(void) {
  portENTER_CRITICAL(&s_state_lock);
  bool is_ble = s_writer != NULL && s_writer == s_ble_writer;
  portEXIT_CRITICAL(&s_state_lock);
  return is_ble;
}

bool host_link_is_usb_transport(void) {
  portENTER_CRITICAL(&s_state_lock);
  bool is_usb = s_writer != NULL && s_writer != s_ble_writer && s_writer != s_web_writer;
  portEXIT_CRITICAL(&s_state_lock);
  return is_usb;
}

void host_link_mark_web_writer(host_link_writer_t writer) {
  portENTER_CRITICAL(&s_state_lock);
  s_web_writer = writer;
  portEXIT_CRITICAL(&s_state_lock);
}

void host_link_mark_ble_writer(host_link_writer_t writer) {
  portENTER_CRITICAL(&s_state_lock);
  s_ble_writer = writer;
  portEXIT_CRITICAL(&s_state_lock);
}

// Emit one LOG frame. Background logs (gate_ble=true) are suppressed over BLE
// when the log-over-BLE toggle is off; USB always carries them, and console
// output (gate_ble=false) is always delivered.
static void emit_log_frame(uint32_t generation,
                           host_log_source_t source,
                           host_log_level_t level,
                           const char *text,
                           size_t text_len,
                           bool gate_ble) {
  if (text == NULL)
    return;
  portENTER_CRITICAL(&s_state_lock);
  bool ble = s_writer != NULL && s_writer == s_ble_writer;
  portEXIT_CRITICAL(&s_state_lock);
  if (gate_ble && ble && !host_settings_log_over_ble_enabled()) {
    return;
  }

  if (text_len > HOST_LINK_LOG_TEXT_MAX)
    text_len = HOST_LINK_LOG_TEXT_MAX;

  uint8_t payload[2 + HOST_LINK_LOG_TEXT_MAX]; // [source][level][text...]
  payload[0] = (uint8_t)source;
  payload[1] = (uint8_t)level;
  memcpy(payload + 2, text, text_len);
  // Log events lose their terminator in the tee; console calls are stream chunks.
  bool needs_newline = gate_ble && (text_len == 0 || text[text_len - 1] != '\n');
  if (needs_newline && text_len < HOST_LINK_LOG_TEXT_MAX) {
    payload[2 + text_len++] = '\n';
    needs_newline = false;
  }
  emit_frame(generation, HOST_TYPE_LOG, 0x00, 0x00, payload, (uint16_t)(2 + text_len));
  if (needs_newline) {
    payload[2] = '\n';
    emit_frame(generation, HOST_TYPE_LOG, 0x00, 0x00, payload, 3);
  }
}

void host_link_emit_log(host_log_source_t source,
                        host_log_level_t level,
                        const char *text,
                        size_t text_len) {
  emit_log_frame(host_link_output_generation(), source, level, text, text_len, true);
}

void host_link_emit_console(const char *text, size_t text_len) {
  emit_log_frame(
      host_link_output_generation(), HOST_LOG_SRC_P4, HOST_LOG_LEVEL_INFO, text, text_len, false);
}

void host_link_emit_stream(uint8_t category, uint8_t op, const uint8_t *data, uint16_t len) {
  emit_frame(host_link_output_generation(), HOST_TYPE_STREAM, category, op, data, len);
}

void host_link_emit_stream_generation(
    uint32_t generation, uint8_t category, uint8_t op, const uint8_t *data, uint16_t len) {
  emit_frame(generation, HOST_TYPE_STREAM, category, op, data, len);
}

void host_link_emit_log_generation(uint32_t generation,
                                   host_log_source_t source,
                                   host_log_level_t level,
                                   const char *text,
                                   size_t text_len) {
  emit_log_frame(generation, source, level, text, text_len, true);
}
