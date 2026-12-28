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

#include "sdr_spectrum.h"
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_rtl_sdr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "battery_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "led_control.h"
#include "power_manager.h"
#include "sdr_fft.h"
#include "sys_prio.h"
#include "tusb_desc.h"
#define SDR_READ_BYTES           8192U
#define SDR_RING_BYTES           (256U * 1024U)
#define SDR_READ_TIMEOUT_MS      10U
#define SDR_USB_SETTLE_MS        350U
#define SDR_WORKER_STACK         6144U
#define SDR_POLL_MS              50U
#define SDR_USB_CURRENT_MA       1400U
#define SDR_STOP_WAIT_MS         100U
#define SDR_TRANSFER_BYTES       4096U
#define SDR_TRANSFER_COUNT       4U
#define SDR_BOOST_MIN_MV         3300U
#define SDR_POWER_CHECK_US       1000000LL
#define SDR_STREAM_TIMEOUT_US    5000000LL
#define SDR_START_INTERNAL_BYTES (64U * 1024U)
#define SDR_RUN_INTERNAL_BYTES   (16U * 1024U)
#define SDR_ENUM_TIMEOUT_US      30000000LL
static const char *TAG = "SDR_SPECTRUM";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static void *s_owner;
static uint32_t s_session, s_next_session;
static bool s_done;
static atomic_bool s_stop;
static sdr_spectrum_frame_t s_frame;
static uint8_t *s_iq;
static uint32_t s_iq_sequence;
static const char *s_stage = "Idle";
static sdr_spectrum_config_t s_config;

static void stage(const char *text) {
  portENTER_CRITICAL(&s_lock);
  s_stage = text;
  portEXIT_CRITICAL(&s_lock);
}

static bool has_internal_headroom(size_t minimum) {
  size_t available = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (available >= minimum)
    return true;
  stage("Internal memory reserve");
  ESP_LOGE(TAG, "SDR internal memory: %u bytes; need %u", (unsigned)available, (unsigned)minimum);
  return false;
}
static void publish(uint32_t state, esp_err_t error) {
  portENTER_CRITICAL(&s_lock);
  s_frame.state = state;
  s_frame.error = error;
  portEXIT_CRITICAL(&s_lock);
}
static void receive_event(esp_rtl_sdr_event_t event, const void *payload, void *context) {
  (void)context;
  if (event != ESP_RTL_SDR_EVT_IQ_BLOCK || payload == NULL)
    return;
  const esp_rtl_sdr_iq_block_t *block = payload;
  if (block->data == NULL || block->bytes < SDR_FFT_SIZE * 2U)
    return;
  portENTER_CRITICAL(&s_lock);
  if (s_iq != NULL) {
    memcpy(s_iq, block->data, SDR_FFT_SIZE * 2U);
    ++s_iq_sequence;
  }
  portEXIT_CRITICAL(&s_lock);
}
static void worker(void *unused) {
  (void)unused;
  esp_rtl_sdr_handle_t radio = NULL;
  bool awake = false, claimed = false, role = false, routed = false, powered = false;
  uint8_t *samples = NULL;
  float *fft = NULL;
  uint32_t last_sequence = 0;
  stage("Power lease");
  esp_err_t result = power_manager_no_sleep_acquire();
  if (result != ESP_OK)
    goto cleanup;
  awake = true;
  stage("USB ownership");
  claimed = busb_host_claim();
  if (!claimed) {
    result = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  routed = true;
  stage("Spectrum memory");
  samples = heap_caps_malloc(s_config.on_iq ? SDR_READ_BYTES : SDR_FFT_SIZE * 2U,
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  fft = heap_caps_malloc(SDR_FFT_SIZE * 2U * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t *mailbox = heap_caps_malloc(SDR_FFT_SIZE * 2U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  portENTER_CRITICAL(&s_lock);
  s_iq = mailbox;
  s_iq_sequence = 0;
  portEXIT_CRITICAL(&s_lock);
  if (samples == NULL || fft == NULL || mailbox == NULL) {
    ESP_LOGE(TAG, "Cannot allocate spectrum buffers in PSRAM");
    result = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  publish(SDR_SPECTRUM_UNPLUG, ESP_OK);
  while (!atomic_load(&s_stop)) {
    battery_snapshot_t battery;
    if (battery_service_get(&battery) && battery.valid && !battery.vbus_present)
      break;
    vTaskDelay(pdMS_TO_TICKS(SDR_POLL_MS));
  }
  if (atomic_load(&s_stop))
    goto cleanup;
  stage("USB-C host role");
  result = husb320_set_host_mode(true);
  role = husb320_host_mode();
  if (result != ESP_OK)
    goto cleanup;
  publish(SDR_SPECTRUM_WAITING, ESP_OK);
  stage("Waiting for USB-C device");
  while (!atomic_load(&s_stop)) {
    bool attached = false;
    result = husb320_host_attached(&attached);
    if (result != ESP_OK)
      goto cleanup;
    if (attached)
      break;
    vTaskDelay(pdMS_TO_TICKS(SDR_POLL_MS));
  }
  if (atomic_load(&s_stop))
    goto cleanup;
  esp_rtl_sdr_config_t config;
  esp_rtl_sdr_config_default(&config);
  config.transfer_bytes = SDR_TRANSFER_BYTES;
  config.transfer_count = SDR_TRANSFER_COUNT;
  config.delivery_mode = s_config.on_iq ? ESP_RTL_SDR_DELIVERY_READ : ESP_RTL_SDR_DELIVERY_CALLBACK;
  config.pull_ring_bytes = s_config.on_iq ? SDR_RING_BYTES : 0;
  config.event_cb = s_config.on_iq ? NULL : receive_event;
  config.usb_task_priority = SYS_PRIO_SERVICE_HI;
  config.usb_task_core_id = SYS_CORE_RADIO;
  if (!has_internal_headroom(SDR_START_INTERNAL_BYTES)) {
    result = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  stage("USB power output");
  powered = true;
  result = bq25896_host_power_with_limit(true, SDR_USB_CURRENT_MA);
  if (result != ESP_OK)
    goto cleanup;
  int64_t powered_since = esp_timer_get_time();
  for (unsigned elapsed = 0; elapsed < SDR_USB_SETTLE_MS; elapsed += SDR_POLL_MS) {
    if (atomic_load(&s_stop))
      goto cleanup;
    bool attached = false;
    result = husb320_host_attached(&attached);
    if (result != ESP_OK || !attached) {
      if (result == ESP_OK)
        result = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    vTaskDelay(pdMS_TO_TICKS(SDR_POLL_MS));
  }
  stage("USB routing");
  result = usb_mux_set_host(true);
  if (result != ESP_OK)
    goto cleanup;
  stage("USB driver startup");
  result = esp_rtl_sdr_install(&config, &radio);
  if (result != ESP_OK)
    goto cleanup;
  publish(SDR_SPECTRUM_WAITING, ESP_OK);
  while (!atomic_load(&s_stop)) {
    if (!has_internal_headroom(SDR_RUN_INTERNAL_BYTES)) {
      result = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    bool attached = false;
    stage("USB-C attachment");
    result = husb320_host_attached(&attached);
    if (result != ESP_OK)
      goto cleanup;
    if (attached && !powered) {
      stage("USB power output");
      powered = true;
      result = bq25896_host_power_with_limit(true, SDR_USB_CURRENT_MA);
      if (result != ESP_OK)
        goto cleanup;
      powered_since = esp_timer_get_time();
    }
    if (powered) {
      stage("Battery/boost check");
      battery_charge_snapshot_t battery = {0};
      if (!attached || !battery_service_get_charge(&battery) || !battery.valid ||
          !battery.charger.adc_valid || battery.charger.vbat_mv < SDR_BOOST_MIN_MV ||
          battery.charger.boost_fault || battery.charger.thermal_regulation ||
          !usb_mux_is_native()) {
        result = ESP_ERR_INVALID_STATE;
        goto cleanup;
      }
      if (esp_timer_get_time() - powered_since > SDR_ENUM_TIMEOUT_US) {
        result = ESP_ERR_TIMEOUT;
        goto cleanup;
      }
    }
    stage("USB enumeration");
    if (esp_rtl_sdr_get_state(radio) == ESP_RTL_SDR_STATE_FAULT) {
      result = esp_rtl_sdr_get_last_error(radio);
      if (result == ESP_OK)
        result = ESP_FAIL;
      goto cleanup;
    }
    esp_rtl_sdr_device_info_t info = {0};
    if (esp_rtl_sdr_get_device_info(radio, &info) == ESP_OK && info.present)
      break;
    vTaskDelay(pdMS_TO_TICKS(SDR_POLL_MS));
  }
  if (atomic_load(&s_stop))
    goto cleanup;
  publish(SDR_SPECTRUM_TUNING, ESP_OK);
  stage("R820T2 identification");
  if (s_config.require_r820t2 && esp_rtl_sdr_get_profile(radio) != ESP_RTL_SDR_PROFILE_BLOG_V3) {
    result = ESP_ERR_NOT_SUPPORTED;
    goto cleanup;
  }
  stage("Tuner / IQ startup");
  result = esp_rtl_sdr_start_hz(radio, s_config.center_hz, s_config.sample_rate_hz);
  if (result != ESP_OK)
    goto cleanup;
  stage("Bias-T disable");
  result = esp_rtl_sdr_set_bias_tee(radio, false);
  if (result != ESP_OK)
    goto cleanup;
  if (s_config.configure_gain) {
    stage("Tuner gain request");
    result = s_config.manual_gain
                 ? esp_rtl_sdr_set_tuner_gain(radio, s_config.gain_tenth_db)
                 : esp_rtl_sdr_set_tuner_gain_mode(radio, ESP_RTL_SDR_GAIN_MODE_AUTO);
    if (result != ESP_OK)
      goto cleanup;
  }
  ESP_LOGI(TAG,
           "Receiving at %lu Hz; %lu samples/s; bias-T OFF",
           (unsigned long)s_config.center_hz,
           (unsigned long)s_config.sample_rate_hz);
  led_signal_info();
  int64_t next_power = 0, last_iq = esp_timer_get_time();
  while (!atomic_load(&s_stop)) {
    int64_t now = esp_timer_get_time();
    if (now >= next_power) {
      if (!has_internal_headroom(SDR_RUN_INTERNAL_BYTES)) {
        result = ESP_ERR_NO_MEM;
        goto cleanup;
      }
      stage("Battery/boost check");
      bool attached = false;
      battery_charge_snapshot_t battery = {0};
      if (husb320_host_attached(&attached) != ESP_OK || !attached ||
          !battery_service_get_charge(&battery) || !battery.valid || !battery.charger.adc_valid ||
          battery.charger.vbat_mv < SDR_BOOST_MIN_MV || battery.charger.boost_fault ||
          battery.charger.thermal_regulation || !usb_mux_is_native()) {
        result = ESP_ERR_INVALID_STATE;
        goto cleanup;
      }
      next_power = now + SDR_POWER_CHECK_US;
    }
    if (esp_rtl_sdr_get_state(radio) == ESP_RTL_SDR_STATE_FAULT) {
      result = esp_rtl_sdr_get_last_error(radio);
      if (result == ESP_OK)
        result = ESP_FAIL;
      goto cleanup;
    }
    stage("IQ reception");
    if (s_config.on_iq != NULL) {
      size_t received = 0;
      result = esp_rtl_sdr_read(radio, samples, SDR_READ_BYTES, SDR_READ_TIMEOUT_MS, &received);
      if (result != ESP_OK && result != ESP_ERR_TIMEOUT && result != ESP_RTL_SDR_ERR_TIMEOUT)
        goto cleanup;
      result = ESP_OK;
      if (received != 0) {
        esp_rtl_sdr_metrics_t metrics = {0};
        result = esp_rtl_sdr_get_metrics(radio, &metrics);
        if (result != ESP_OK)
          goto cleanup;
        uint32_t drops = metrics.slot_starve_blocks + metrics.ring_overrun_blocks +
                         metrics.pull_lock_miss_blocks;
        s_config.on_iq(samples, received, drops, s_config.context);
        portENTER_CRITICAL(&s_lock);
        ++s_frame.sequence;
        s_frame.state = SDR_SPECTRUM_RECEIVING;
        portEXIT_CRITICAL(&s_lock);
        last_iq = now;
      } else if (now - last_iq > SDR_STREAM_TIMEOUT_US) {
        result = ESP_ERR_TIMEOUT;
        goto cleanup;
      }
      vTaskDelay(1);
      continue;
    }
    bool fresh = false;
    portENTER_CRITICAL(&s_lock);
    if (s_iq_sequence != last_sequence) {
      memcpy(samples, s_iq, SDR_FFT_SIZE * 2U);
      last_sequence = s_iq_sequence;
      fresh = true;
    }
    portEXIT_CRITICAL(&s_lock);
    if (fresh) {
      int8_t bins[SDR_SPECTRUM_BINS];
      sdr_fft_compute(samples, fft, bins);
      portENTER_CRITICAL(&s_lock);
      memcpy(s_frame.dbfs, bins, sizeof(bins));
      ++s_frame.sequence;
      s_frame.state = SDR_SPECTRUM_RECEIVING;
      portEXIT_CRITICAL(&s_lock);
      last_iq = now;
    } else if (now - last_iq > SDR_STREAM_TIMEOUT_US) {
      result = ESP_ERR_TIMEOUT;
      goto cleanup;
    }
    vTaskDelay(pdMS_TO_TICKS(SDR_POLL_MS));
  }
cleanup:
  publish(result == ESP_OK ? SDR_SPECTRUM_STOPPING : SDR_SPECTRUM_ERROR, result);
  if (result != ESP_OK) {
    ESP_LOGE(TAG, "SDR stopped at %s: %s (%d)", s_stage, esp_err_to_name(result), result);
    led_signal_error();
  }
  if (powered)
    while (bq25896_host_power(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SDR_STOP_WAIT_MS));
  if (radio != NULL)
    while (esp_rtl_sdr_uninstall(radio) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SDR_STOP_WAIT_MS));
  if (routed)
    while (usb_mux_set_host(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SDR_STOP_WAIT_MS));
  if (role)
    while (husb320_set_host_mode(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SDR_STOP_WAIT_MS));
  if (claimed)
    busb_host_release();
  if (awake)
    power_manager_no_sleep_release();
  portENTER_CRITICAL(&s_lock);
  uint8_t *old_iq = s_iq;
  s_iq = NULL;
  portEXIT_CRITICAL(&s_lock);
  free(old_iq);
  free(samples);
  free(fft);
  portENTER_CRITICAL(&s_lock);
  s_done = true;
  portEXIT_CRITICAL(&s_lock);
  vTaskDeleteWithCaps(NULL);
}
esp_err_t sdr_spectrum_start(void *owner, uint32_t *out_session) {
  const sdr_spectrum_config_t config = {.center_hz = SDR_SPECTRUM_CENTER_HZ,
                                        .sample_rate_hz = SDR_SPECTRUM_RATE_HZ};
  return sdr_spectrum_start_config(owner, &config, out_session);
}
esp_err_t
sdr_spectrum_start_config(void *owner, const sdr_spectrum_config_t *config, uint32_t *out_session) {
  if (owner == NULL || out_session == NULL || config == NULL || config->center_hz < 24000000U ||
      config->center_hz > 1700000000U ||
      (config->sample_rate_hz != SDR_SPECTRUM_RATE_HZ && config->sample_rate_hz != 2000000U) ||
      (config->configure_gain && (config->gain_tenth_db < 0 || config->gain_tenth_db > 496)))
    return ESP_ERR_INVALID_ARG;
  *out_session = 0;
  portENTER_CRITICAL(&s_lock);
  if (s_owner != NULL || s_next_session == UINT32_MAX) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_config = *config;
  s_stage = "Worker startup";
  s_owner = owner;
  s_session = ++s_next_session;
  s_done = false;
  s_frame = (sdr_spectrum_frame_t){.state = SDR_SPECTRUM_STARTING,
                                   .center_hz = config->center_hz,
                                   .sample_rate_hz = config->sample_rate_hz};
  atomic_store(&s_stop, false);
  uint32_t session = s_session;
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "sdr_spectrum",
                                      SDR_WORKER_STACK,
                                      NULL,
                                      SYS_PRIO_SERVICE_LO,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_owner = NULL;
    s_done = true;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Cannot create SDR worker");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  *out_session = session;
  return ESP_OK;
}
esp_err_t sdr_spectrum_poll(void *owner, uint32_t session, sdr_spectrum_frame_t *out_frame) {
  if (out_frame == NULL || owner == NULL || session == 0)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  esp_err_t result = s_owner == owner && s_session == session ? ESP_OK : ESP_ERR_INVALID_STATE;
  if (result == ESP_OK)
    *out_frame = s_frame;
  portEXIT_CRITICAL(&s_lock);
  return result;
}
esp_err_t sdr_spectrum_stop(void *owner, uint32_t session) {
  if (owner == NULL || session == 0)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_owner != owner || session != s_session) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  atomic_store(&s_stop, true);
  bool done = s_done;
  if (done) {
    s_owner = NULL;
    s_session = 0;
  }
  portEXIT_CRITICAL(&s_lock);
  return done ? ESP_OK : ESP_ERR_TIMEOUT;
}
void sdr_spectrum_cancel_owner(void *owner) {
  for (;;) {
    portENTER_CRITICAL(&s_lock);
    uint32_t session = owner != NULL && s_owner == owner ? s_session : 0;
    portEXIT_CRITICAL(&s_lock);
    if (session == 0 || sdr_spectrum_stop(owner, session) == ESP_OK)
      return;
    vTaskDelay(pdMS_TO_TICKS(SDR_STOP_WAIT_MS));
  }
}

esp_err_t
sdr_spectrum_diagnostics(void *owner, uint32_t session, char *out_stage, uint32_t capacity) {
  if (owner == NULL || session == 0 || out_stage == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  out_stage[0] = '\0';
  portENTER_CRITICAL(&s_lock);
  esp_err_t result = s_owner == owner && s_session == session ? ESP_OK : ESP_ERR_INVALID_STATE;
  if (result == ESP_OK) {
    uint32_t i = 0;
    while (i + 1 < capacity && s_stage[i] != '\0') {
      out_stage[i] = s_stage[i];
      ++i;
    }
    out_stage[i] = '\0';
  }
  portEXIT_CRITICAL(&s_lock);
  return result;
}
