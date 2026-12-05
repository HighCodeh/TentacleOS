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

#include "sdr_service.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include "battery_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "tusb_desc.h"
#include "power_manager.h"
#include "led_control.h"
#include "audio_i2s.h"
#include "rtl_sdr_usb.h"
#define WORKER_STACK      8192U
#define POLL_MS           10U
#define POWER_INTERVAL_US 1000000LL
#define ENUM_TIMEOUT_US   20000000LL
#define STREAM_TIMEOUT_US 3000000LL
#define FRAME_INTERVAL_US 50000LL
#define MIN_BATTERY_MV    3500U
#define HOST_CURRENT_MA   500U
#define AUDIO_SAMPLE_RATE 240000U
#define WARMUP_BLOCKS     4U
#define ROLE_SETTLE_US    2000000LL
#define ROUTE_WAIT_US     1000000LL
static const char *TAG = "SDR";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static sdr_snapshot_t s_snapshot;
static sdr_config_t s_config;
static uint32_t s_config_version;
static atomic_bool s_running, s_stop;
static void state(uint32_t value, esp_err_t error, const char *detail) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot.state = value;
  s_snapshot.error = error;
  snprintf(s_snapshot.detail, sizeof(s_snapshot.detail), "%s", detail ? detail : "");
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG,
           "state=%lu error=%s %s",
           (unsigned long)value,
           esp_err_to_name(error),
           detail ? detail : "");
  if (error != ESP_OK)
    led_signal_error();
  else if (value == SDR_STATE_LIVE)
    led_signal_info();
}
static bool valid(const sdr_config_t *c) {
  return c && c->frequency_hz >= 24000000 && c->frequency_hz <= 1766000000 &&
         (c->sample_rate == 240000 || c->sample_rate == 1024000 || c->sample_rate == 2048000) &&
         c->mode < SDR_MODE_COUNT && c->volume <= 100 && c->ppm >= -200 && c->ppm <= 200 &&
         c->squelch_dbfs >= -120 && c->squelch_dbfs <= 0;
}
static esp_err_t enter_source(void) {
  // The charger and Type-C detector observe cable removal at different times.
  int64_t deadline = esp_timer_get_time() + ROLE_SETTLE_US;
  esp_err_t ret;
  do {
    if (atomic_load(&s_stop))
      return ESP_OK;
    ret = husb320_set_host_mode(true);
    if (ret != ESP_ERR_INVALID_STATE || husb320_host_mode())
      return ret;
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return ret;
}
static esp_err_t route_host(void) {
  // The mux monitor briefly owns the same lock; contention is not a failed route.
  int64_t deadline = esp_timer_get_time() + ROUTE_WAIT_US;
  esp_err_t ret;
  do {
    if (atomic_load(&s_stop))
      return ESP_OK;
    ret = usb_mux_set_host(true);
    if (ret != ESP_ERR_INVALID_STATE)
      return ret;
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return ret;
}
static void power_error(esp_err_t error) {
  bq25896_telem_t battery = {0};
  esp_err_t sampled = bq25896_read_telemetry(&battery);
  char detail[64];
  if (sampled == ESP_OK)
    snprintf(detail,
             sizeof(detail),
             "5V: %umV f%02X adc%d vb%d r%d s%02X",
             battery.vbat_mv,
             battery.fault_live,
             battery.adc_valid,
             battery.vbus_good,
             battery.is_recovery_required,
             battery.raw_status);
  else
    snprintf(detail, sizeof(detail), "5V start; battery read %s", esp_err_to_name(sampled));
  state(SDR_STATE_ERROR, error, detail);
}
static void worker(void *unused) {
  (void)unused;
  bool awake = false, phy = false, role = false, host = false, routed = false, powered = false,
       audio = false;
  sdr_dsp_t *dsp = NULL;
  int16_t *pcm = NULL;
  uint8_t *block = NULL;
  const char *stage = "Power lease";
  esp_err_t ret = power_manager_no_sleep_acquire();
  if (ret != ESP_OK)
    goto cleanup;
  awake = true;
  phy = busb_host_claim();
  if (!phy) {
    ret = ESP_ERR_INVALID_STATE;
    state(SDR_STATE_ERROR, ret, "USB is already in use");
    goto cleanup;
  }
  routed = true;
  dsp = heap_caps_malloc(sizeof(*dsp), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  pcm = heap_caps_malloc(SDR_AUDIO_MAX * sizeof(*pcm), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  block = heap_caps_malloc(RTL_SDR_USB_BLOCK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!dsp || !pcm || !block) {
    ESP_LOGE(TAG, "DSP buffers unavailable");
    ret = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  state(SDR_STATE_UNPLUG, ESP_OK, "Unplug Mac; connect RTL-SDR");
  while (!atomic_load(&s_stop)) {
    battery_snapshot_t battery;
    if (battery_service_get(&battery) && !battery.vbus_present)
      break;
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  if (atomic_load(&s_stop))
    goto cleanup;
  stage = "USB-C source";
  ret = enter_source();
  role = husb320_host_mode();
  if (ret != ESP_OK || atomic_load(&s_stop))
    goto cleanup;
  stage = "USB Host install";
  host = true;
  ret = rtl_sdr_usb_start();
  if (ret != ESP_OK)
    goto cleanup;
  stage = "USB data route";
  ret = route_host();
  if (ret != ESP_OK || atomic_load(&s_stop))
    goto cleanup;
  state(SDR_STATE_WAIT, ESP_OK, "Connect RTL-SDR via USB-C");
  int64_t enum_deadline = 0, next_power = 0, last_data = 0, next_frame = 0,
          rate_start = esp_timer_get_time();
  uint64_t bytes = 0, rate_bytes = 0;
  uint32_t applied = 0, blocks = 0, warmup = 0, pattern_errors = 0;
  unsigned expected_byte = 0;
  bool pattern_valid = false, configured = false;
  sdr_config_t config = {0};
  int16_t spectrum[SDR_BINS];
  for (unsigned i = 0; i < SDR_BINS; i++)
    spectrum[i] = -1200;
  while (!atomic_load(&s_stop)) {
    int64_t now = esp_timer_get_time();
    if (!powered) {
      stage = "USB-C attach";
      bool attached = false;
      ret = husb320_host_attached(&attached);
      if (ret != ESP_OK)
        break;
      if (attached) {
        stage = "5V boost start";
        ret = bq25896_host_power_with_limit(true, HOST_CURRENT_MA);
        if (ret != ESP_OK) {
          power_error(ret);
          break;
        }
        powered = true;
        enum_deadline = now + ENUM_TIMEOUT_US;
      }
    }
    if (powered && now >= next_power) {
      battery_charge_snapshot_t battery = {0};
      if (!battery_service_get_charge(&battery) || !battery.valid || !battery.charger.adc_valid ||
          battery.charger.vbat_mv < MIN_BATTERY_MV || battery.charger.boost_fault ||
          battery.charger.thermal_regulation) {
        char detail[64];
        snprintf(detail,
                 sizeof(detail),
                 "USB power: battery %u mV / fault %02X",
                 battery.charger.vbat_mv,
                 battery.charger.fault_live);
        ret = ESP_ERR_INVALID_STATE;
        state(SDR_STATE_ERROR, ret, detail);
        break;
      }
      next_power = now + POWER_INTERVAL_US;
    }
    stage = "USB enumeration";
    ret = rtl_sdr_usb_poll();
    if (ret != ESP_OK)
      break;
    if (!rtl_sdr_usb_connected()) {
      if (enum_deadline && now > enum_deadline) {
        ret = ESP_ERR_TIMEOUT;
        state(SDR_STATE_ERROR, ret, "USB enumeration timed out");
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
      continue;
    }
    if (!configured) {
      stage = "Tuner detect";
      state(SDR_STATE_SETUP, ESP_OK, "Identifying tuner");
      ret = rtl_sdr_frontend_init(rtl_sdr_usb_control, NULL);
      if (ret != ESP_OK)
        break;
      configured = true;
    }
    uint32_t version;
    portENTER_CRITICAL(&s_lock);
    version = s_config_version;
    portEXIT_CRITICAL(&s_lock);
    if (version != applied) {
      stage = "USB stream stop";
      ret = rtl_sdr_usb_stream(false);
      if (ret != ESP_OK)
        break;
      if (audio) {
        audio_i2s_stream_stop();
        audio = false;
      }
      portENTER_CRITICAL(&s_lock);
      config = s_config;
      applied = s_config_version;
      portEXIT_CRITICAL(&s_lock);
      rtl_sdr_config_t frontend = {
          .frequency_hz = config.frequency_hz,
          .sample_rate = config.mode == SDR_MODE_SPECTRUM ? config.sample_rate : AUDIO_SAMPLE_RATE,
          .gain_tenth_db = config.gain_tenth_db,
          .ppm = config.ppm,
          .automatic_gain = config.automatic_gain};
      stage = "Tuner configure";
      ret = rtl_sdr_frontend_configure(&frontend);
      if (ret != ESP_OK)
        break;
      rtl_sdr_identity_t identity;
      rtl_sdr_frontend_identity(&identity);
      portENTER_CRITICAL(&s_lock);
      s_snapshot.identity = identity;
      s_snapshot.actual_rate = identity.actual_rate;
      s_snapshot.applied_frequency = config.frequency_hz;
      portEXIT_CRITICAL(&s_lock);
      sdr_dsp_init(dsp, config.mode);
      if (config.mode != SDR_MODE_SPECTRUM && !config.test_pattern) {
        stage = "Audio start";
        ret = audio_i2s_stream_start(SDR_AUDIO_RATE);
        if (ret != ESP_OK)
          break;
        audio = true;
      }
      stage = "USB buffer reset";
      ret = rtl_sdr_frontend_reset(config.test_pattern);
      if (ret != ESP_OK)
        break;
      stage = "USB stream start";
      ret = rtl_sdr_usb_stream(true);
      if (ret != ESP_OK)
        break;
      warmup = WARMUP_BLOCKS;
      pattern_valid = false;
      last_data = esp_timer_get_time();
      state(SDR_STATE_LIVE,
            ESP_OK,
            config.test_pattern ? "USB counter test (no RF)" : identity.tuner);
    }
    const uint8_t *data = NULL;
    size_t length = 0;
    stage = "USB I/Q read";
    ret = rtl_sdr_usb_receive(&data, &length);
    if (ret != ESP_OK)
      break;
    if (!data) {
      if (now - last_data > STREAM_TIMEOUT_US) {
        ret = ESP_ERR_TIMEOUT;
        state(SDR_STATE_ERROR, ret, "No I/Q data from USB");
        break;
      }
      vTaskDelay(1);
      continue;
    }
    // Return the DMA slot before DSP/audio work. No USB callbacks retain app memory.
    stage = "USB I/Q resubmit";
    memcpy(block, data, length);
    ret = rtl_sdr_usb_consume();
    if (ret != ESP_OK)
      break;
    last_data = now;
    bytes += length;
    blocks++;
    if (warmup) {
      warmup--;
      continue;
    }
    uint32_t clipped = 0;
    for (size_t i = 0; i < length; i++) {
      if (block[i] < 2 || block[i] > 253)
        clipped++;
      if (config.test_pattern) {
        if (pattern_valid && block[i] != expected_byte)
          pattern_errors++;
        expected_byte = (block[i] + 1) & 255;
        pattern_valid = true;
      }
    }
    if (!config.test_pattern && now >= next_frame && length >= 2 * SDR_FFT_SIZE) {
      sdr_dsp_spectrum(dsp, block, spectrum);
      portENTER_CRITICAL(&s_lock);
      memcpy(s_snapshot.bins, spectrum, sizeof(spectrum));
      s_snapshot.sequence++;
      portEXIT_CRITICAL(&s_lock);
      next_frame = now + FRAME_INTERVAL_US;
    }
    if (audio) {
      size_t count = sdr_dsp_audio(dsp, block, length, pcm, SDR_AUDIO_MAX);
      int16_t peak = -1200;
      for (unsigned i = 0; i < SDR_BINS; i++)
        if (spectrum[i] > peak)
          peak = spectrum[i];
      bool squelched = config.squelch_dbfs > -120 && peak < config.squelch_dbfs * 10;
      for (size_t i = 0; i < count; i++)
        pcm[i] = squelched ? 0 : (int32_t)pcm[i] * config.volume / 100;
      if (audio_i2s_stream_write(pcm, count) != (int)count) {
        stage = "Audio write";
        ret = ESP_FAIL;
        break;
      }
    }
    portENTER_CRITICAL(&s_lock);
    s_snapshot.blocks = blocks;
    s_snapshot.received_bytes = bytes;
    s_snapshot.pattern_errors = pattern_errors;
    s_snapshot.clipped_per_mille = length ? (uint64_t)clipped * 1000 / length : 0;
    if (now - rate_start >= POWER_INTERVAL_US) {
      s_snapshot.bytes_per_second = (bytes - rate_bytes) * 1000000 / (now - rate_start);
      rate_start = now;
      rate_bytes = bytes;
    }
    portEXIT_CRITICAL(&s_lock);
  }
cleanup:
  if (ret != ESP_OK) {
    sdr_snapshot_t current;
    sdr_service_get(&current);
    if (current.state != SDR_STATE_ERROR) {
      char detail[64];
      snprintf(detail, sizeof(detail), "%s: %s", stage, esp_err_to_name(ret));
      state(SDR_STATE_ERROR, ret, detail);
    }
  } else
    state(SDR_STATE_STOPPING, ESP_OK, "Stopping receiver");
  if (audio)
    audio_i2s_stream_stop();
  if (role)
    while (bq25896_host_power(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  if (host)
    while (rtl_sdr_usb_stop() != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  if (routed)
    while (usb_mux_set_host(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  if (role)
    while (husb320_set_host_mode(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  if (phy)
    busb_host_release();
  free(block);
  free(pcm);
  free(dsp);
  if (awake)
    power_manager_no_sleep_release();
  if (ret == ESP_OK)
    state(SDR_STATE_IDLE, ESP_OK, "Receiver stopped");
  atomic_store(&s_running, false);
  vTaskDelete(NULL);
}
esp_err_t sdr_service_start(const sdr_config_t *config) {
  if (!valid(config))
    return ESP_ERR_INVALID_ARG;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_running, &expected, true))
    return ESP_ERR_INVALID_STATE;
  atomic_store(&s_stop, false);
  portENTER_CRITICAL(&s_lock);
  s_snapshot = (sdr_snapshot_t){0};
  s_config = *config;
  s_config_version = 1;
  for (unsigned i = 0; i < SDR_BINS; i++)
    s_snapshot.bins[i] = -1200;
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(
          worker, "sdr", WORKER_STACK, NULL, SYS_PRIO_SERVICE_LO, NULL, SYS_CORE_RADIO) != pdPASS) {
    state(SDR_STATE_ERROR, ESP_ERR_NO_MEM, "Cannot allocate SDR worker");
    atomic_store(&s_running, false);
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
esp_err_t sdr_service_configure(const sdr_config_t *config) {
  if (!valid(config))
    return ESP_ERR_INVALID_ARG;
  if (!atomic_load(&s_running))
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_lock);
  s_config = *config;
  s_config_version++;
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}
void sdr_service_get(sdr_snapshot_t *out) {
  if (!out)
    return;
  portENTER_CRITICAL(&s_lock);
  *out = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
}
void sdr_service_stop(void) {
  atomic_store(&s_stop, true);
}
bool sdr_service_running(void) {
  return atomic_load(&s_running);
}
