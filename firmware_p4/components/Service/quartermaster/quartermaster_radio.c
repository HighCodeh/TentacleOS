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

#include "quartermaster_radio.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "led_control.h"
#include "lora_session.h"
#include "power_manager.h"
#include "sdr_spectrum.h"
#include "sx1262.h"
#include "sx1262_regs.h"
#include "sys_prio.h"

#define QM_RADIO_STACK           8192U
#define QM_RADIO_POLL_MS         25U
#define QM_RADIO_LEASE_MS        30000U
#define QM_RADIO_RETRY_MS        100U
#define QM_RADIO_PACKET_BUDGET   8U
#define QM_RADIO_AIRCRAFT_LOG_MS 1000U
#define QM_RADIO_SPECTRUM_RATE   1024000U
#define QM_RADIO_ADSB_RATE       2000000U
#define QM_RADIO_ADSB_HZ         1090000000U
#define QM_RADIO_FM_HZ           100100000U
#define QM_RADIO_LORA_EVENT      1U
#define QM_RADIO_AIRCRAFT_EVENT  2U
#define QM_RADIO_COUNT           2U
static const char *TAG = "QUARTERMASTER_RADIO";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static qm_lora_view_t s_lora;
EXT_RAM_BSS_ATTR static qm_sdr_view_t s_sdr;
static bool s_active[QM_RADIO_COUNT];
static quartermaster_owner_t s_owner[QM_RADIO_COUNT];
static atomic_bool s_stop[QM_RADIO_COUNT];
static atomic_uint s_polled;
static uint8_t s_lora_token, s_sdr_token;
typedef struct {
  qm_sdr_decoder_t decoder;
  qm_sdr_view_t view;
  uint32_t logged_at[QM_AIRCRAFT_COUNT], logged_id[QM_AIRCRAFT_COUNT];
} quartermaster_sdr_context_t;

static uint32_t millis(void) {
  return (uint32_t)(esp_timer_get_time() / 1000U);
}
static bool cancelled(unsigned receiver) {
  quartermaster_owner_t owner;
  portENTER_CRITICAL(&s_lock);
  owner = s_owner[receiver];
  portEXIT_CRITICAL(&s_lock);
  return atomic_load(&s_stop[receiver]) || (owner == QUARTERMASTER_OWNER_COMPANION &&
                                            millis() - atomic_load(&s_polled) >= QM_RADIO_LEASE_MS);
}
static void lora_publish(const qm_lora_view_t *view) {
  portENTER_CRITICAL(&s_lock);
  s_lora = *view;
  portEXIT_CRITICAL(&s_lock);
}
static void sdr_status(uint8_t state, const char *message) {
  portENTER_CRITICAL(&s_lock);
  s_sdr.state = state;
  snprintf(s_sdr.message, sizeof(s_sdr.message), "%s", message);
  portEXIT_CRITICAL(&s_lock);
}
static void finished(unsigned receiver, esp_err_t error) {
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "%s receiver stopped", receiver ? "SDR" : "LoRa");
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "%s receiver: %s", receiver ? "SDR" : "LoRa", esp_err_to_name(error));
    led_signal_warning();
  }
  portENTER_CRITICAL(&s_lock);
  s_active[receiver] = false;
  portEXIT_CRITICAL(&s_lock);
}
static void lora_worker(void *argument) {
  (void)argument;
  qm_lora_view_t view;
  portENTER_CRITICAL(&s_lock);
  view = s_lora;
  portEXIT_CRITICAL(&s_lock);
  bool awake = false, reserved = false, hal = false;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK) {
    snprintf(view.message, sizeof(view.message), "LoRa power lease unavailable");
    goto cleanup;
  }
  awake = true;
  error = lora_session_radio_reserve(&s_lora_token);
  if (error != ESP_OK) {
    snprintf(view.message, sizeof(view.message), "LoRa busy in another app");
    goto cleanup;
  }
  reserved = true;
  if (cancelled(0))
    goto cleanup;
  const qm_lora_profile_t *profile = qm_lora_profile(view.profile);
  sx1262_config_t config = {.frequency_hz = profile->frequency_hz,
                            .sf = profile->spreading_factor,
                            .bw = profile->bandwidth_khz == 250 ? SX1262_LORA_BW_250
                                                                : SX1262_LORA_BW_125,
                            .cr = profile->coding_rate,
                            .preamble_len = profile->preamble,
                            .is_crc_on = true,
                            .sync_word = profile->sync_word,
                            .is_public_network = profile->protocol == QM_LORA_LORAWAN,
                            .tx_power_dbm = 0};
  error = sx1262_hal_create(&config.hal);
  if (error != ESP_OK)
    goto cleanup;
  hal = true;
  error = sx1262_init(&config);
  if (error == ESP_OK)
    error = sx1262_start();
  if (error == ESP_OK)
    error = sx1262_receive_continuous();
  if (error != ESP_OK)
    goto cleanup;
  view.state = QM_RECEIVER_LISTENING;
  snprintf(view.message, sizeof(view.message), "Listening / one preset");
  lora_publish(&view);
  ESP_LOGI(TAG, "LoRa listening at %lu Hz", (unsigned long)profile->frequency_hz);
  led_signal_info();
  uint32_t last_stats = millis();
  uint16_t crc_before = 0, header_before = 0;
  while (!cancelled(0)) {
    sx1262_packet_t packet;
    for (unsigned i = 0; i < QM_RADIO_PACKET_BUDGET && sx1262_get_packet(&packet) == ESP_OK; i++) {
      if (packet.has_crc_error || packet.has_header_error)
        continue;
      qm_lora_packet_t input = {.received_ms = millis(),
                                .length = packet.len,
                                .rssi = packet.rssi_pkt_dbm,
                                .snr = packet.snr_pkt_db};
      memcpy(input.bytes, packet.buf, packet.len);
      if (qm_lora_accept(&view, &input)) {
        qm_radio_event_t event = {
            .kind = QM_RADIO_LORA_EVENT, .received_ms = input.received_ms, .lora = view.recent[0]};
        if (!quartermaster_service_radio_event(&event))
          view.dropped++;
      }
    }
    if (millis() - last_stats >= QM_RADIO_AIRCRAFT_LOG_MS) {
      sx1262_stats_t stats;
      error = sx1262_get_stats(&stats);
      if (error != ESP_OK)
        break;
      view.errors += (uint16_t)(stats.nb_crc_error - crc_before) +
                     (uint16_t)(stats.nb_header_error - header_before);
      crc_before = stats.nb_crc_error;
      header_before = stats.nb_header_error;
      last_stats = millis();
    }
    lora_publish(&view);
    vTaskDelay(pdMS_TO_TICKS(QM_RADIO_POLL_MS));
  }
cleanup:
  view.state = error == ESP_OK ? QM_RECEIVER_STARTING : QM_RECEIVER_ERROR;
  if (error == ESP_OK)
    snprintf(view.message, sizeof(view.message), "Stopping LoRa...");
  else if (!reserved) { /* Preserve ownership diagnostic. */
  } else
    snprintf(view.message, sizeof(view.message), "LoRa error 0x%lx", (unsigned long)error);
  lora_publish(&view);
  if (hal) {
    while (sx1262_deinit() != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(QM_RADIO_RETRY_MS));
  }
  if (reserved) {
    while (lora_session_radio_release(&s_lora_token) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(QM_RADIO_RETRY_MS));
  }
  if (awake)
    power_manager_no_sleep_release();
  view.state = error == ESP_OK ? QM_RECEIVER_OFF : QM_RECEIVER_ERROR;
  if (error == ESP_OK)
    snprintf(view.message, sizeof(view.message), "Receiver stopped");
  else
    view.errors++;
  lora_publish(&view);
  finished(0, error);
  vTaskDeleteWithCaps(NULL);
}
static void receive_iq(const uint8_t *data, size_t length, uint32_t drops, void *argument) {
  quartermaster_sdr_context_t *context = argument;
  qm_sdr_view_t *view = &context->view;
  if (view->dropped != drops) {
    uint64_t samples = context->decoder.samples;
    memset(&context->decoder, 0, sizeof(context->decoder));
    context->decoder.samples = samples;
  }
  view->dropped = drops;
  uint32_t before[QM_AIRCRAFT_COUNT];
  for (unsigned i = 0; i < QM_AIRCRAFT_COUNT; i++)
    before[i] = view->aircraft[i].messages;
  uint32_t now = millis();
  qm_sdr_time(&context->decoder, view, now);
  qm_sdr_iq(&context->decoder, view, data, length);
  for (unsigned i = 0; i < view->aircraft_count; i++) {
    qm_aircraft_t *aircraft = &view->aircraft[i];
    if (before[i] == aircraft->messages && context->logged_id[i] == aircraft->icao)
      continue;
    if (context->logged_id[i] == aircraft->icao &&
        now - context->logged_at[i] < QM_RADIO_AIRCRAFT_LOG_MS)
      continue;
    context->logged_id[i] = aircraft->icao;
    context->logged_at[i] = now;
    qm_radio_event_t event = {
        .kind = QM_RADIO_AIRCRAFT_EVENT, .received_ms = now, .aircraft = *aircraft};
    quartermaster_service_radio_event(&event);
  }
  portENTER_CRITICAL(&s_lock);
  uint8_t state = s_sdr.state;
  char message[sizeof(s_sdr.message)];
  memcpy(message, s_sdr.message, sizeof(message));
  s_sdr = *view;
  s_sdr.state = state;
  memcpy(s_sdr.message, message, sizeof(message));
  portEXIT_CRITICAL(&s_lock);
}
static void sdr_worker(void *argument) {
  (void)argument;
  uint32_t session = 0;
  esp_err_t error = ESP_OK;
  quartermaster_sdr_context_t *context =
      heap_caps_calloc(1, sizeof(*context), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (context == NULL) {
    ESP_LOGE(TAG, "SDR decoder PSRAM unavailable");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  portENTER_CRITICAL(&s_lock);
  context->view = s_sdr;
  portEXIT_CRITICAL(&s_lock);
  sdr_spectrum_config_t config = {.center_hz = context->view.frequency_hz,
                                  .sample_rate_hz = context->view.sample_rate,
                                  .require_r820t2 = true,
                                  .configure_gain = true,
                                  .manual_gain = context->view.manual_gain,
                                  .gain_tenth_db = context->view.gain_tenth_db,
                                  .on_iq = receive_iq,
                                  .context = context};
  if (cancelled(1))
    goto cleanup;
  error = sdr_spectrum_start_config(&s_sdr_token, &config, &session);
  if (error != ESP_OK) {
    sdr_status(QM_RECEIVER_ERROR, "USB receiver busy/unavailable");
    goto cleanup;
  }
  while (!cancelled(1)) {
    sdr_spectrum_frame_t frame;
    error = sdr_spectrum_poll(&s_sdr_token, session, &frame);
    if (error != ESP_OK) {
      sdr_status(QM_RECEIVER_ERROR, "Receiver status unavailable");
      break;
    }
    if (frame.state == SDR_SPECTRUM_ERROR) {
      char stage[40], message[64];
      sdr_spectrum_diagnostics(&s_sdr_token, session, stage, sizeof(stage));
      snprintf(message, sizeof(message), "%s / 0x%lx", stage, (unsigned long)frame.error);
      sdr_status(QM_RECEIVER_ERROR, message);
      error = frame.error;
      break;
    }
    sdr_status(frame.state == SDR_SPECTRUM_RECEIVING ? QM_RECEIVER_LISTENING : QM_RECEIVER_STARTING,
               frame.state == SDR_SPECTRUM_UNPLUG      ? "Disconnect computer USB"
               : frame.state == SDR_SPECTRUM_WAITING   ? "Attach RTL2832U / R820T2"
               : frame.state == SDR_SPECTRUM_RECEIVING ? "Receiving / bias-T off"
                                                       : "Starting USB receiver...");
    vTaskDelay(pdMS_TO_TICKS(QM_RADIO_POLL_MS));
  }
cleanup:
  if (error == ESP_OK)
    sdr_status(QM_RECEIVER_STARTING, "Stopping USB...");
  if (session != 0) {
    while (sdr_spectrum_stop(&s_sdr_token, session) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(QM_RADIO_RETRY_MS));
  }
  free(context);
  if (error == ESP_OK)
    sdr_status(QM_RECEIVER_OFF, "Receiver stopped");
  else if (error == ESP_ERR_NO_MEM)
    sdr_status(QM_RECEIVER_ERROR, "SDR needs PSRAM");
  finished(1, error);
  vTaskDeleteWithCaps(NULL);
}
esp_err_t quartermaster_radio_control(quartermaster_owner_t owner,
                                      quartermaster_radio_control_t control) {
  if (!quartermaster_owner_valid(owner) || (unsigned)control >= QUARTERMASTER_RADIO_CONTROL_COUNT)
    return ESP_ERR_INVALID_ARG;
  unsigned receiver = control >= QUARTERMASTER_SDR_START;
  bool start = control == QUARTERMASTER_LORA_START || control == QUARTERMASTER_SDR_START;
  bool stop = control == QUARTERMASTER_LORA_STOP || control == QUARTERMASTER_SDR_STOP;
  portENTER_CRITICAL(&s_lock);
  if (s_active[receiver]) {
    esp_err_t error = stop && s_owner[receiver] == owner ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (error == ESP_OK)
      atomic_store(&s_stop[receiver], true);
    portEXIT_CRITICAL(&s_lock);
    return error;
  }
  if (stop) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
  }
  if (!s_sdr.frequency_hz) {
    qm_sdr_prepare(&s_sdr);
  }
  if (!start) {
    if (control == QUARTERMASTER_LORA_PROFILE)
      s_lora.profile = (s_lora.profile + 1U) % qm_lora_profile_count();
    else if (control < QUARTERMASTER_SDR_MODE ||
             !qm_sdr_configure(&s_sdr,
                               (qm_sdr_config_action_t)(control - QUARTERMASTER_SDR_MODE))) {
      portEXIT_CRITICAL(&s_lock);
      return ESP_ERR_INVALID_STATE;
    }
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
  }
  if (receiver) {
    qm_sdr_prepare(&s_sdr);
    s_sdr.state = QM_RECEIVER_STARTING;
    s_sdr.peak_dbfs = -120;
    snprintf(s_sdr.message, sizeof(s_sdr.message), "Starting USB receiver...");
  } else {
    uint8_t profile = s_lora.profile;
    memset(&s_lora, 0, sizeof(s_lora));
    s_lora.profile = profile;
    s_lora.state = QM_RECEIVER_STARTING;
    snprintf(s_lora.message, sizeof(s_lora.message), "Starting LoRa...");
  }
  s_active[receiver] = true;
  s_owner[receiver] = owner;
  atomic_store(&s_stop[receiver], false);
  atomic_store(&s_polled, millis());
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCoreWithCaps(receiver ? sdr_worker : lora_worker,
                                      receiver ? "qm_sdr" : "qm_lora",
                                      QM_RADIO_STACK,
                                      NULL,
                                      SYS_PRIO_BACKGROUND,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_active[receiver] = false;
    if (receiver) {
      s_sdr.state = QM_RECEIVER_ERROR;
      snprintf(s_sdr.message, sizeof(s_sdr.message), "Cannot start SDR worker");
    } else {
      s_lora.state = QM_RECEIVER_ERROR;
      snprintf(s_lora.message, sizeof(s_lora.message), "Cannot start LoRa worker");
    }
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Cannot allocate receiver worker");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
void quartermaster_radio_snapshot(qm_snapshot_t *out) {
  if (out == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  out->lora = s_lora;
  out->sdr = s_sdr;
  portEXIT_CRITICAL(&s_lock);
  if (!out->sdr.frequency_hz) {
    qm_sdr_prepare(&out->sdr);
  }
  qm_adsb_expire(&out->sdr, millis());
}
quartermaster_owner_t quartermaster_radio_owner(bool sdr) {
  portENTER_CRITICAL(&s_lock);
  quartermaster_owner_t owner = s_active[sdr] ? s_owner[sdr] : QUARTERMASTER_OWNER_NONE;
  portEXIT_CRITICAL(&s_lock);
  return owner;
}
void quartermaster_radio_cancel(quartermaster_owner_t owner) {
  quartermaster_radio_control(owner, QUARTERMASTER_LORA_STOP);
  quartermaster_radio_control(owner, QUARTERMASTER_SDR_STOP);
}
void quartermaster_radio_keepalive(void) {
  atomic_store(&s_polled, millis());
}
