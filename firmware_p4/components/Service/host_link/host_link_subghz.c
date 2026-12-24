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

#include "host_link_subghz.h"
#include "host_link_rf_audio.h"
#include "esp_attr.h"
#include "esp_timer.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link.h"
#include "spi_protocol.h"
#include "subghz_receiver.h"
#include "subghz_settings.h"
#include "cc1101_rf_path.h"
#include "subghz_replay.h"
#include "subghz_spectrum.h"
#include "subghz_storage.h"
#include "subghz_transmitter.h"
#include "sys_prio.h"

static const char *TAG = "HOST_SUBGHZ";

#define SUBGHZ_DESCRIBE_MAX   2048U
#define SUBGHZ_TX_MAX_TIMINGS 512
#define SUBGHZ_TX_MAX_US      2000000ULL
#define SUBGHZ_TX_MARGIN_US   2000000LL
#define SUBGHZ_TX_POLL_MS     10
#define SUBGHZ_NAME_MAX       48
#define SUBGHZ_POLL_MS        30

static atomic_uint s_workers;
static TaskHandle_t s_rx_task = NULL;
static TaskHandle_t s_spec_task = NULL;
static atomic_bool s_rx_run = false;
static atomic_bool s_spec_run = false;
static int32_t s_tx_timings[SUBGHZ_TX_MAX_TIMINGS];
static bool s_storage_ready = false;
static atomic_bool s_owns_capture = false;
static atomic_bool s_owns_replay = false;
EXT_RAM_BSS_ATTR static subghz_rx_result_t s_capture_info;
EXT_RAM_BSS_ATTR static subghz_rx_history_entry_t s_history_info;
#define SUBGHZ_SEQUENCE_BYTES      4U
#define SUBGHZ_STATUS_BYTES        5U
#define SUBGHZ_CONFIG_HEADER_BYTES 10U
#define SUBGHZ_CONFIG_BYTES   (SUBGHZ_CONFIG_HEADER_BYTES + CC1101_CONFIG_COUNT * sizeof(uint32_t))
#define SUBGHZ_CONFIG_VERSION 1U
#define SUBGHZ_CONFIG_CUSTOM_FLAG 1U
#define SUBGHZ_CONFIG_FSK_FLAG    2U
#define SUBGHZ_CONFIG_FREQ        0U
#define SUBGHZ_CONFIG_PRESET      1U
#define SUBGHZ_CONFIG_STEP        2U
#define SUBGHZ_CONFIG_RESET       3U
#define SUBGHZ_CONFIG_THRESHOLD   4U

static uint32_t read_sequence(const uint8_t *payload) {
  return (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) | ((uint32_t)payload[2] << 16) |
         ((uint32_t)payload[3] << 24);
}

static uint8_t handle_config(bool is_save,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (capacity < SUBGHZ_CONFIG_BYTES || (!is_save && length != 0) ||
      (is_save && (payload == NULL || length == 0)))
    return SPI_STATUS_INVALID_ARG;
  subghz_settings_t settings = subghz_settings_get();
  if (is_save) {
    if (s_rx_task != NULL || s_spec_task != NULL)
      return SPI_STATUS_BUSY;
    esp_err_t error = ESP_OK;
    switch (payload[0]) {
      case SUBGHZ_CONFIG_FREQ: {
        if (length != 5)
          return SPI_STATUS_INVALID_ARG;
        uint32_t frequency = read_sequence(payload + 1);
        if (frequency != 0 && cc1101_rf_path_for_frequency(frequency) == CC1101_RF_PATH_NONE)
          return SPI_STATUS_INVALID_ARG;
        subghz_settings_set_freq(frequency);
        break;
      }
      case SUBGHZ_CONFIG_PRESET:
        if (length != 2 || cc1101_config_from_preset(payload[1], &settings.radio) != ESP_OK)
          return SPI_STATUS_INVALID_ARG;
        error = subghz_settings_set_radio(&settings.radio);
        break;
      case SUBGHZ_CONFIG_STEP:
        if (length != 3 || payload[1] >= CC1101_CONFIG_COUNT || payload[2] > 1)
          return SPI_STATUS_INVALID_ARG;
        error = cc1101_config_step(&settings.radio, payload[1], payload[2] ? 1 : -1);
        if (error == ESP_OK)
          error = subghz_settings_set_radio(&settings.radio);
        break;
      case SUBGHZ_CONFIG_RESET:
        if (length != 1)
          return SPI_STATUS_INVALID_ARG;
        error = cc1101_config_from_preset(settings.preset, &settings.radio);
        if (error == ESP_OK)
          error = subghz_settings_set_radio(&settings.radio);
        break;
      case SUBGHZ_CONFIG_THRESHOLD:
        if (length != 3)
          return SPI_STATUS_INVALID_ARG;
        error = subghz_settings_set_raw_rssi_threshold(
            (int16_t)((uint16_t)payload[1] | ((uint16_t)payload[2] << 8)));
        break;
      default:
        return SPI_STATUS_INVALID_ARG;
    }
    if (error != ESP_OK)
      return error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG : SPI_STATUS_ERROR;
    settings = subghz_settings_get();
  }
  out[0] = SUBGHZ_CONFIG_VERSION;
  out[1] = settings.preset;
  out[2] = (settings.has_custom_radio ? SUBGHZ_CONFIG_CUSTOM_FLAG : 0) |
           (cc1101_config_is_fsk(&settings.radio) ? SUBGHZ_CONFIG_FSK_FLAG : 0);
  out[3] = CC1101_CONFIG_COUNT;
  memcpy(out + 4, &settings.freq, sizeof(settings.freq));
  memcpy(out + 8, &settings.raw_rssi_threshold_dbm, sizeof(settings.raw_rssi_threshold_dbm));
  for (uint8_t field = 0; field < CC1101_CONFIG_COUNT; ++field) {
    uint32_t value = cc1101_config_value(&settings.radio, field);
    memcpy(out + SUBGHZ_CONFIG_HEADER_BYTES + field * sizeof(value), &value, sizeof(value));
  }
  *out_length = SUBGHZ_CONFIG_BYTES;
  return SPI_STATUS_OK;
}

static void ensure_storage(void) {
  if (!s_storage_ready) {
    subghz_storage_init();
    s_storage_ready = true;
  }
}

static void rx_poll_task(void *arg) {
  const uint32_t generation = (uint32_t)(uintptr_t)arg;
  subghz_rx_result_t res;
  uint32_t last_seq = 0;
  while (s_rx_run) {
    if (subghz_receiver_get_result(&res) && res.seq != 0 && res.seq != last_seq) {
      last_seq = res.seq;
      uint8_t buf[64];
      uint16_t n = 0;
      memcpy(buf + n, &res.seq, 4);
      n += 4;
      buf[n++] = res.data.is_format_only ? SPI_SUBGHZ_RX_FORMAT_ONLY
                 : res.decoded           ? SPI_SUBGHZ_RX_DECODED
                                         : SPI_SUBGHZ_RX_RAW;
      memcpy(buf + n, &res.freq, 4);
      n += 4;
      buf[n++] = res.data.bit_count;
      buf[n++] = res.data.btn;
      memcpy(buf + n, &res.data.serial, 4);
      n += 4;
      memcpy(buf + n, &res.data.raw_value, 4);
      n += 4;
      const char *proto = res.data.protocol_name ? res.data.protocol_name : "";
      uint8_t plen = (uint8_t)strnlen(proto, 24);
      buf[n++] = plen;
      memcpy(buf + n, proto, plen);
      n += plen;
      host_link_emit_stream_generation(
          generation, SPI_CAT_SUBGHZ, SPI_ID_SUBGHZ_RX_FRAME & 0xFF, buf, n);
    }
    vTaskDelay(pdMS_TO_TICKS(SUBGHZ_POLL_MS));
  }
  subghz_receiver_stop();
  s_rx_task = NULL;
  atomic_fetch_sub(&s_workers, 1);
  vTaskDelete(NULL);
}

static void spec_poll_task(void *arg) {
  const uint32_t generation = (uint32_t)(uintptr_t)arg;
  subghz_spectrum_line_t line;
  while (s_spec_run) {
    if (subghz_spectrum_get_line(&line)) {
      uint8_t buf[17 + SPECTRUM_SAMPLES];
      uint16_t n = 0;
      memcpy(buf + n, &line.center_freq, 4);
      n += 4;
      memcpy(buf + n, &line.span_hz, 4);
      n += 4;
      memcpy(buf + n, &line.start_freq, 4);
      n += 4;
      memcpy(buf + n, &line.step_hz, 4);
      n += 4;
      buf[n++] = SPECTRUM_SAMPLES;
      for (int i = 0; i < SPECTRUM_SAMPLES; i++)
        buf[n++] = (int8_t)line.dbm_values[i];
      host_link_emit_stream_generation(
          generation, SPI_CAT_SUBGHZ, SPI_ID_SUBGHZ_SPECTRUM_LINE & 0xFF, buf, n);
    }
    vTaskDelay(pdMS_TO_TICKS(SUBGHZ_POLL_MS));
  }
  subghz_spectrum_stop();
  s_spec_task = NULL;
  atomic_fetch_sub(&s_workers, 1);
  vTaskDelete(NULL);
}

void host_subghz_stop(void) {
  if (atomic_load(&s_owns_replay))
    subghz_tx_stop();
  s_rx_run = false;
  s_spec_run = false;
  for (int i = 0; i < 20 && (s_rx_task != NULL || s_spec_task != NULL); i++)
    vTaskDelay(pdMS_TO_TICKS(20));
  if (atomic_load(&s_owns_capture) && s_rx_task == NULL && !subghz_receiver_is_running()) {
    subghz_receiver_discard();
    atomic_store(&s_owns_capture, false);
  }
  subghz_tx_status_t status;
  subghz_tx_get_status(&status);
  if (!status.is_busy)
    atomic_store(&s_owns_replay, false);
}

uint8_t host_subghz_handle(uint16_t cmd,
                           const uint8_t *payload,
                           uint16_t plen,
                           uint8_t *out,
                           uint16_t out_cap,
                           uint16_t *out_len) {
  *out_len = 0;

  if (cmd >= SPI_ID_SUBGHZ_AUDIO_START && cmd <= SPI_ID_SUBGHZ_AUDIO_STOP)
    return host_rf_audio_handle(cmd, payload, plen, out, out_cap, out_len);
  if (host_rf_audio_is_active() &&
      (cmd == SPI_ID_SUBGHZ_RX_START || cmd == SPI_ID_SUBGHZ_TX_RAW ||
       cmd == SPI_ID_SUBGHZ_REPLAY || cmd == SPI_ID_SUBGHZ_REPLAY_CONTINUOUS ||
       cmd == SPI_ID_SUBGHZ_SPECTRUM_START || cmd == SPI_ID_SUBGHZ_CONFIG_SET))
    return SPI_STATUS_BUSY;
  switch (cmd) {
    case SPI_ID_SUBGHZ_DESCRIBE: {
      if (payload == NULL || plen == 0 || plen > SUBGHZ_DESCRIBE_MAX ||
          memchr(payload, 0, plen) != NULL || out == NULL || out_cap < SUBGHZ_REPLAY_DETAILS_SIZE)
        return SPI_STATUS_INVALID_ARG;
      if (host_subghz_is_active() || host_rf_audio_is_active())
        return SPI_STATUS_BUSY;
      char *fields = heap_caps_malloc((size_t)plen + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      esp_err_t error = ESP_ERR_NO_MEM;
      if (fields == NULL) {
        ESP_LOGE(TAG, "Cannot allocate signal description fields");
        goto describe_cleanup;
      }
      memcpy(fields, payload, plen);
      fields[plen] = '\0';
      error = subghz_replay_describe(fields, (char *)out, SUBGHZ_REPLAY_DETAILS_SIZE);
describe_cleanup:
      free(fields);
      if (error != ESP_OK)
        return SPI_STATUS_ERROR;
      *out_len = (uint16_t)strnlen((char *)out, SUBGHZ_REPLAY_DETAILS_SIZE);
      if (*out_len == SUBGHZ_REPLAY_DETAILS_SIZE) {
        *out_len = 0;
        return SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }

    case SPI_ID_SUBGHZ_CONFIG_GET:
    case SPI_ID_SUBGHZ_CONFIG_SET:
      return handle_config(cmd == SPI_ID_SUBGHZ_CONFIG_SET, payload, plen, out, out_cap, out_len);
    case SPI_ID_SUBGHZ_CAPTURE_INFO: {
      if (payload == NULL || plen != SUBGHZ_SEQUENCE_BYTES || !atomic_load(&s_owns_capture))
        return SPI_STATUS_INVALID_ARG;
      uint32_t sequence = read_sequence(payload);
      bool found = subghz_receiver_get_result(&s_capture_info) && s_capture_info.seq == sequence;
      for (uint32_t index = 0; !found && index < SUBGHZ_RX_HISTORY_CAPACITY; ++index) {
        if (!subghz_receiver_history_get(index, &s_history_info))
          break;
        if (s_history_info.result.seq == sequence) {
          s_capture_info = s_history_info.result;
          found = true;
        }
      }
      if (!found)
        return SPI_STATUS_NOT_FOUND;
      if (s_capture_info.data.is_format_only) {
        int size = snprintf((char *)out,
                            out_cap,
                            "%sFrequency: %lu\nPulses: %lu\nFrames: %lu\nDuration: %lu ms\n",
                            s_capture_info.data.protocol_fields,
                            (unsigned long)s_capture_info.freq,
                            (unsigned long)s_capture_info.pulse_count,
                            (unsigned long)s_capture_info.frame_count,
                            (unsigned long)s_capture_info.elapsed_ms);
        if (size < 0 || size >= out_cap)
          return SPI_STATUS_ERROR;
        *out_len = (uint16_t)size;
        return SPI_STATUS_OK;
      }
      int length = snprintf((char *)out,
                            out_cap,
                            "Protocol: %s\nBits: %u\nKey: %s\nFrequency: %lu\nSerial: 0x%08lX\n"
                            "Button: %u\nTE: %lu us\nGuard time: TE * %lu\nPulses: %lu\n"
                            "Frames: %lu\nDuration: %lu ms\n%s",
                            s_capture_info.name_buf,
                            (unsigned)s_capture_info.data.bit_count,
                            s_capture_info.data.key_text,
                            (unsigned long)s_capture_info.freq,
                            (unsigned long)s_capture_info.data.serial,
                            s_capture_info.data.btn,
                            (unsigned long)s_capture_info.data.te_us,
                            (unsigned long)s_capture_info.data.guard_time,
                            (unsigned long)s_capture_info.pulse_count,
                            (unsigned long)s_capture_info.frame_count,
                            (unsigned long)s_capture_info.elapsed_ms,
                            s_capture_info.data.protocol_fields);
      if (length < 0 || length >= out_cap)
        return SPI_STATUS_ERROR;
      *out_len = (uint16_t)length;
      return SPI_STATUS_OK;
    }
    case SPI_ID_SUBGHZ_CAPTURE_SAVE: {
      if (payload == NULL || plen <= SUBGHZ_SEQUENCE_BYTES ||
          plen >= SUBGHZ_SEQUENCE_BYTES + SUBGHZ_STORAGE_NAME_MAX ||
          memchr(payload + SUBGHZ_SEQUENCE_BYTES, 0, plen - SUBGHZ_SEQUENCE_BYTES) ||
          !atomic_load(&s_owns_capture))
        return SPI_STATUS_INVALID_ARG;
      char name[SUBGHZ_STORAGE_NAME_MAX];
      memcpy(name, payload + SUBGHZ_SEQUENCE_BYTES, plen - SUBGHZ_SEQUENCE_BYTES);
      name[plen - SUBGHZ_SEQUENCE_BYTES] = '\0';
      return subghz_receiver_save_async(read_sequence(payload), name) == ESP_OK ? SPI_STATUS_OK
                                                                                : SPI_STATUS_ERROR;
    }
    case SPI_ID_SUBGHZ_SAVE_STATUS: {
      if (payload == NULL || plen != SUBGHZ_SEQUENCE_BYTES || out_cap < SUBGHZ_STATUS_BYTES)
        return SPI_STATUS_INVALID_ARG;
      esp_err_t error = ESP_OK;
      out[0] = subghz_receiver_save_complete(read_sequence(payload), &error);
      memcpy(out + 1, &error, sizeof(error));
      *out_len = SUBGHZ_STATUS_BYTES;
      return SPI_STATUS_OK;
    }
    case SPI_ID_SUBGHZ_RX_FINISH:
      if (plen != 0 || !atomic_load(&s_owns_capture))
        return SPI_STATUS_INVALID_ARG;
      subghz_receiver_finish();
      return SPI_STATUS_OK;
    case SPI_ID_SUBGHZ_TX_STOP:
      if (plen != 0)
        return SPI_STATUS_INVALID_ARG;
      if (atomic_load(&s_owns_replay))
        subghz_tx_stop();
      return SPI_STATUS_OK;
    case SPI_ID_SUBGHZ_TX_STATUS: {
      if (plen != 0 || out_cap < SUBGHZ_STATUS_BYTES)
        return SPI_STATUS_INVALID_ARG;
      subghz_tx_status_t status;
      subghz_tx_get_status(&status);
      out[0] = status.is_busy;
      memcpy(out + 1, &status.error, sizeof(status.error));
      *out_len = SUBGHZ_STATUS_BYTES;
      return SPI_STATUS_OK;
    }

    case SPI_ID_SUBGHZ_SPECTRUM_STATUS: {
      if (plen != 0 || out_cap < SUBGHZ_STATUS_BYTES)
        return SPI_STATUS_INVALID_ARG;
      esp_err_t error = subghz_spectrum_get_error();
      out[0] = atomic_load(&s_spec_run);
      memcpy(out + 1, &error, sizeof(error));
      *out_len = SUBGHZ_STATUS_BYTES;
      return SPI_STATUS_OK;
    }

    case SPI_ID_SUBGHZ_RX_START: {
      if (payload == NULL || (plen != 1 && plen != 6))
        return SPI_STATUS_INVALID_ARG;
      if (s_rx_task != NULL || s_spec_task != NULL)
        return SPI_STATUS_BUSY;
      subghz_mode_t mode = (subghz_mode_t)payload[0];
      esp_err_t error;
      if (plen == 1) {
        subghz_settings_t settings = subghz_settings_get();
        if (mode == SUBGHZ_MODE_RAW) {
          error = subghz_receiver_start_raw(
              &settings.radio, settings.freq, settings.raw_rssi_threshold_dbm);
          if (error == ESP_OK) {
            error = subghz_receiver_raw_record();
            if (error != ESP_OK)
              subghz_receiver_stop();
          }
        } else {
          error = subghz_receiver_start_configured(mode, &settings.radio, settings.freq);
        }
      } else {
        error = subghz_receiver_start(mode, payload[1], read_sequence(payload + 2));
      }
      if (error != ESP_OK)
        return SPI_STATUS_ERROR;
      atomic_store(&s_owns_capture, true);
      s_rx_run = true;
      atomic_fetch_add(&s_workers, 1);
      if (xTaskCreatePinnedToCore(rx_poll_task,
                                  "sg_rx",
                                  4096,
                                  (void *)(uintptr_t)host_link_output_generation(),
                                  SYS_PRIO_SERVICE_LO,
                                  &s_rx_task,
                                  SYS_CORE_RADIO) != pdPASS) {
        atomic_fetch_sub(&s_workers, 1);
        s_rx_run = false;
        subghz_receiver_stop();
        return SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }

    case SPI_ID_SUBGHZ_RX_STOP:
      s_rx_run = false;
      for (int i = 0; i < 20 && s_rx_task != NULL; i++)
        vTaskDelay(pdMS_TO_TICKS(20));
      return SPI_STATUS_OK;

    case SPI_ID_SUBGHZ_TX_RAW: {
      if (payload == NULL || plen < 2)
        return SPI_STATUS_INVALID_ARG;
      uint16_t count = (uint16_t)(payload[0] | (payload[1] << 8));
      if (count == 0 || count > SUBGHZ_TX_MAX_TIMINGS)
        return SPI_STATUS_INVALID_ARG;
      if (plen < (uint16_t)(2 + count * sizeof(int32_t)))
        return SPI_STATUS_INVALID_ARG;
      memcpy(s_tx_timings, payload + 2, count * sizeof(int32_t));
      uint64_t duration_us = 0;
      for (uint16_t i = 0; i < count; ++i) {
        int64_t pulse = s_tx_timings[i];
        uint64_t pulse_us = pulse < 0 ? -pulse : pulse;
        if (pulse_us == 0 || pulse_us > SUBGHZ_TX_MAX_US - duration_us)
          return SPI_STATUS_INVALID_ARG;
        duration_us += pulse_us;
      }
      subghz_tx_status_t status;
      subghz_tx_get_status(&status);
      if (s_rx_task != NULL || s_spec_task != NULL || status.is_busy)
        return SPI_STATUS_BUSY;
      if (subghz_tx_init() != ESP_OK)
        return SPI_STATUS_ERROR;
      esp_err_t error = subghz_tx_send_raw(s_tx_timings, count);
      if (error == ESP_OK) {
        int64_t deadline_us = esp_timer_get_time() + duration_us + SUBGHZ_TX_MARGIN_US;
        TickType_t poll_ticks = pdMS_TO_TICKS(SUBGHZ_TX_POLL_MS);
        do {
          subghz_tx_get_status(&status);
          if (status.error != ESP_OK) {
            error = status.error;
            break;
          }
          if (!status.is_busy)
            break;
          if (esp_timer_get_time() >= deadline_us) {
            error = ESP_ERR_TIMEOUT;
            break;
          }
          vTaskDelay(poll_ticks != 0 ? poll_ticks : 1);
        } while (true);
      }
      subghz_tx_stop();
      subghz_tx_get_status(&status);
      if (error == ESP_OK && (status.is_busy || status.error != ESP_OK))
        error = status.error != ESP_OK ? status.error : ESP_ERR_TIMEOUT;
      return error == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_SUBGHZ_REPLAY:
    case SPI_ID_SUBGHZ_REPLAY_CONTINUOUS: {
      if (payload == NULL || plen == 0 || plen >= SUBGHZ_NAME_MAX ||
          memchr(payload, 0, plen) != NULL || memchr(payload, '/', plen) != NULL)
        return SPI_STATUS_INVALID_ARG;
      char name[SUBGHZ_NAME_MAX] = {0};
      memcpy(name, payload, plen);
      if (strstr(name, "..") != NULL)
        return SPI_STATUS_INVALID_ARG;
      subghz_tx_status_t status;
      subghz_tx_get_status(&status);
      if (s_rx_task != NULL || s_spec_task != NULL || status.is_busy)
        return SPI_STATUS_BUSY;
      ensure_storage();
      subghz_replay_t replay = {0};
      esp_err_t error = subghz_replay_load(name, &replay);
      if (error == ESP_OK) {
        replay.config.repeat_until_stopped = cmd == SPI_ID_SUBGHZ_REPLAY_CONTINUOUS;
        error = subghz_replay_send(&replay);
      }
      subghz_replay_free(&replay);
      if (error == ESP_OK)
        atomic_store(&s_owns_replay, true);
      return error == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_SUBGHZ_SPECTRUM_START: {
      if (payload == NULL || (plen != 8 && plen != 9))
        return SPI_STATUS_INVALID_ARG;
      if (s_rx_task != NULL || s_spec_task != NULL)
        return SPI_STATUS_BUSY;
      uint32_t center =
          (uint32_t)(payload[0] | (payload[1] << 8) | (payload[2] << 16) | (payload[3] << 24));
      uint32_t span =
          (uint32_t)(payload[4] | (payload[5] << 8) | (payload[6] << 16) | (payload[7] << 24));
      esp_err_t error;
      if (plen == 9) {
        cc1101_radio_config_t radio;
        if (payload[8] == CC1101_PRESET_IDLE) {
          radio = subghz_settings_get().radio;
          error = ESP_OK;
        } else {
          error = cc1101_config_from_preset((cc1101_preset_t)payload[8], &radio);
        }
        if (error == ESP_OK)
          error = subghz_spectrum_start_configured(center, span, &radio);
      } else {
        error = subghz_spectrum_start(center, span);
      }
      if (error != ESP_OK)
        return SPI_STATUS_ERROR;
      s_spec_run = true;
      atomic_fetch_add(&s_workers, 1);
      if (xTaskCreatePinnedToCore(spec_poll_task,
                                  "sg_spec",
                                  4096,
                                  (void *)(uintptr_t)host_link_output_generation(),
                                  SYS_PRIO_SERVICE_LO,
                                  &s_spec_task,
                                  SYS_CORE_RADIO) != pdPASS) {
        atomic_fetch_sub(&s_workers, 1);
        s_spec_run = false;
        subghz_spectrum_stop();
        return SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }

    case SPI_ID_SUBGHZ_SPECTRUM_STOP:
      s_spec_run = false;
      for (int i = 0; i < 20 && s_spec_task != NULL; i++)
        vTaskDelay(pdMS_TO_TICKS(20));
      return s_spec_task != NULL ? SPI_STATUS_BUSY : SPI_STATUS_OK;

    case SPI_ID_SUBGHZ_LIST: {
      ensure_storage();
      // Entry per row: [name 40][protocol 24][freq u32] = 68 bytes. P4-local ops
      // have no data pipe, so pack [count u8] + rows inline into the response.
      const uint16_t row = SUBGHZ_STORAGE_NAME_MAX + SUBGHZ_STORAGE_PROTO_MAX + 4;
      int max_rows = (out_cap - 1) / row;
      if (max_rows > 32)
        max_rows = 32;
      EXT_RAM_BSS_ATTR static subghz_storage_entry_t entries[32];
      int count = subghz_storage_list(entries, max_rows);
      if (count < 0)
        count = 0;
      uint16_t n = 0;
      out[n++] = (uint8_t)count;
      for (int i = 0; i < count; i++) {
        memcpy(out + n, entries[i].name, SUBGHZ_STORAGE_NAME_MAX);
        n += SUBGHZ_STORAGE_NAME_MAX;
        memcpy(out + n, entries[i].protocol, SUBGHZ_STORAGE_PROTO_MAX);
        n += SUBGHZ_STORAGE_PROTO_MAX;
        memcpy(out + n, &entries[i].frequency, 4);
        n += 4;
      }
      *out_len = n;
      return SPI_STATUS_OK;
    }

    case SPI_ID_SUBGHZ_DELETE: {
      if (payload == NULL || plen == 0 || plen >= SUBGHZ_NAME_MAX ||
          memchr(payload, 0, plen) != NULL || memchr(payload, '/', plen) != NULL)
        return SPI_STATUS_INVALID_ARG;
      char name[SUBGHZ_NAME_MAX] = {0};
      memcpy(name, payload, plen);
      if (strstr(name, "..") != NULL)
        return SPI_STATUS_INVALID_ARG;
      ensure_storage();
      return (subghz_storage_delete(name) == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}

bool host_subghz_is_active(void) {
  subghz_tx_status_t tx;
  subghz_tx_get_status(&tx);
  return atomic_load(&s_workers) != 0 ||
         (atomic_load(&s_owns_capture) && subghz_receiver_is_running()) ||
         (atomic_load(&s_owns_replay) && tx.is_busy);
}
