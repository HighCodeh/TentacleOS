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

#include "host_link_recorder.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link_audio_spectrum.h"
#include "host_link_player.h"
#include "host_link_rf_audio.h"
#include "host_link_speaker.h"
#include "led_control.h"
#include "mic_recording_buffer.h"
#include "mic_recording_capture.h"
#include "mic_recording_codec.h"
#include "mic_recording_playback.h"
#include "mic_recording_store.h"
#include "spi_protocol.h"
#include "sys_prio.h"

#define RECORDER_STACK_BYTES     8192U
#define RECORDER_LEASE_MS        10000U
#define RECORDER_POLL_MS         50U
#define RECORDER_STATUS_BYTES    112U
#define RECORDER_TARGET_STEP     3400
#define RECORDER_LEVEL_MIN       1U
#define RECORDER_LEVEL_MAX       5U
#define RECORDER_ERROR_OFFSET    4U
#define RECORDER_SAMPLES_OFFSET  8U
#define RECORDER_POSITION_OFFSET 12U
#define RECORDER_REPEATS_OFFSET  16U
#define RECORDER_PEAK_OFFSET     20U
#define RECORDER_RMS_OFFSET      24U
#define RECORDER_PATH_OFFSET     28U

typedef enum {
  RECORDER_IDLE,
  RECORDER_OPENING,
  RECORDER_RECORDING,
  RECORDER_PLAYING,
  RECORDER_SAVING,
  RECORDER_STOPPING,
  RECORDER_CLOSED,
  RECORDER_PHASE_COUNT
} host_recorder_phase_t;

typedef struct {
  bool busy;
  bool looping;
  host_recorder_phase_t phase;
  esp_err_t error;
  uint32_t samples, position, repeats;
  int32_t peak, rms;
  char path[MIC_RECORDING_STORE_PATH_SIZE];
} host_recorder_snapshot_t;

static const char *TAG = "HOST_RECORDER";
static atomic_bool s_active, s_closing, s_cancel;
static atomic_uint_least32_t s_last_poll;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static host_recorder_snapshot_t s_snapshot;
static uint16_t s_job;
static uint8_t s_option;
static uint32_t s_ticket;
static const uint8_t s_owner;

bool host_recorder_is_active(void) {
  return atomic_load(&s_active);
}

void host_recorder_stop(void) {
  atomic_store(&s_closing, true);
  atomic_store(&s_cancel, true);
}

static bool cancelled(void *context) {
  (void)context;
  if ((TickType_t)(xTaskGetTickCount() - atomic_load(&s_last_poll)) >=
      pdMS_TO_TICKS(RECORDER_LEASE_MS)) {
    host_recorder_stop();
    portENTER_CRITICAL(&s_lock);
    s_snapshot.error = ESP_ERR_TIMEOUT;
    portEXIT_CRITICAL(&s_lock);
  }
  return atomic_load(&s_cancel) || atomic_load(&s_closing);
}

static void level(int32_t peak, int32_t rms, void *context) {
  (void)context;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.peak = peak;
  s_snapshot.rms = rms;
  portEXIT_CRITICAL(&s_lock);
}

static void progress(size_t position, uint32_t repeats, void *context) {
  (void)context;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.position = (uint32_t)position;
  s_snapshot.repeats = repeats;
  portEXIT_CRITICAL(&s_lock);
}

static void worker(void *argument) {
  (void)argument;
  mic_recording_buffer_t *buffer = NULL;
  esp_err_t error = ESP_OK;
  if (atomic_load(&s_closing))
    goto cleanup;
  error = mic_recording_buffer_create(&buffer);
  if (error != ESP_OK)
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.busy = false;
  s_snapshot.phase = RECORDER_IDLE;
  portEXIT_CRITICAL(&s_lock);
  while (!atomic_load(&s_closing)) {
    (void)cancelled(NULL);
    if (atomic_load(&s_closing))
      break;
    portENTER_CRITICAL(&s_lock);
    uint16_t job = s_job;
    uint8_t option = s_option;
    s_job = 0;
    portEXIT_CRITICAL(&s_lock);
    if (job == 0) {
      vTaskDelay(pdMS_TO_TICKS(RECORDER_POLL_MS));
      continue;
    }
    error = mic_recording_buffer_acquire(buffer);
    if (error != ESP_OK)
      break;
    size_t count = mic_recording_buffer_count(buffer);
    char path[MIC_RECORDING_STORE_PATH_SIZE] = {0};
    if (cancelled(NULL)) {
      error = ESP_OK;
    } else if (job == SPI_ID_AUDIO_RECORDER_RECORD) {
      error =
          mic_recording_capture_run(&s_owner,
                                    mic_recording_buffer_samples(buffer),
                                    MIC_RECORDING_CODEC_MAX_SAMPLES,
                                    MIC_RECORDING_CODEC_TARGET_MIN + option * RECORDER_TARGET_STEP,
                                    cancelled,
                                    level,
                                    NULL,
                                    &count);
      (void)mic_recording_buffer_set_count(buffer, count);
    } else if (job == SPI_ID_AUDIO_RECORDER_PLAY) {
      error = mic_recording_playback_run(
          mic_recording_buffer_samples(buffer), count, option != 0, cancelled, progress, NULL);
    } else {
      error =
          mic_recording_store_save(mic_recording_buffer_samples(buffer), count, path, sizeof(path));
    }
    mic_recording_buffer_release(buffer);
    portENTER_CRITICAL(&s_lock);
    if (s_snapshot.error != ESP_ERR_TIMEOUT)
      s_snapshot.error = error;
    s_snapshot.samples = (uint32_t)count;
    if (path[0] != '\0')
      memcpy(s_snapshot.path, path, sizeof(path));
    s_snapshot.busy = false;
    s_snapshot.phase = RECORDER_IDLE;
    portEXIT_CRITICAL(&s_lock);
  }
cleanup:
  mic_recording_buffer_retire(buffer);
  portENTER_CRITICAL(&s_lock);
  if (s_snapshot.error == ESP_OK)
    s_snapshot.error = error;
  s_snapshot.phase = RECORDER_CLOSED;
  s_snapshot.busy = false;
  portEXIT_CRITICAL(&s_lock);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Recorder session ended: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_active, false);
  vTaskDelete(NULL);
}

uint8_t host_recorder_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_AUDIO_RECORDER_OPEN) {
    if (length != 0 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    if (host_audio_spectrum_is_active() || host_player_is_active() || host_speaker_is_active() ||
        host_rf_audio_is_active())
      return SPI_STATUS_BUSY;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_active, &expected, true))
      return SPI_STATUS_BUSY;
    atomic_store(&s_cancel, false);
    atomic_store(&s_closing, false);
    atomic_store(&s_last_poll, xTaskGetTickCount());
    portENTER_CRITICAL(&s_lock);
    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.phase = RECORDER_OPENING;
    s_snapshot.busy = true;
    s_job = 0;
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCore(worker,
                                "host_recorder",
                                RECORDER_STACK_BYTES,
                                NULL,
                                SYS_PRIO_SERVICE_LO,
                                NULL,
                                SYS_CORE_RADIO) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate recorder supervisor");
      led_signal_error();
      portENTER_CRITICAL(&s_lock);
      s_snapshot.busy = false;
      s_snapshot.phase = RECORDER_CLOSED;
      s_snapshot.error = ESP_ERR_NO_MEM;
      portEXIT_CRITICAL(&s_lock);
      atomic_store(&s_active, false);
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (command < SPI_ID_AUDIO_RECORDER_RECORD || command > SPI_ID_AUDIO_RECORDER_CLOSE)
    return SPI_STATUS_UNSUPPORTED;
  bool is_close = command == SPI_ID_AUDIO_RECORDER_CLOSE;
  bool has_option =
      command == SPI_ID_AUDIO_RECORDER_RECORD || command == SPI_ID_AUDIO_RECORDER_PLAY;
  bool is_session_close = is_close && length == 0;
  if ((!is_session_close && length != sizeof(s_ticket) + (has_option ? 1U : 0U)) ||
      capacity < RECORDER_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_close) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  uint8_t option = has_option ? payload[sizeof(s_ticket)] : 0;
  if ((command == SPI_ID_AUDIO_RECORDER_RECORD &&
       (option < RECORDER_LEVEL_MIN || option > RECORDER_LEVEL_MAX)) ||
      (command == SPI_ID_AUDIO_RECORDER_PLAY && option > 1))
    return SPI_STATUS_INVALID_ARG;
  atomic_store(&s_last_poll, xTaskGetTickCount());
  if (is_close)
    host_recorder_stop();
  else if (command == SPI_ID_AUDIO_RECORDER_STOP)
    atomic_store(&s_cancel, true);
  else if (command != SPI_ID_AUDIO_RECORDER_STATUS) {
    if (!atomic_load(&s_active) || atomic_load(&s_closing))
      return SPI_STATUS_BUSY;
    portENTER_CRITICAL(&s_lock);
    if (s_snapshot.busy || (command != SPI_ID_AUDIO_RECORDER_RECORD && s_snapshot.samples == 0)) {
      portEXIT_CRITICAL(&s_lock);
      return SPI_STATUS_BUSY;
    }
    atomic_store(&s_cancel, false);
    s_job = command;
    s_option = option;
    s_snapshot.busy = true;
    s_snapshot.error = ESP_OK;
    s_snapshot.position = s_snapshot.repeats = 0;
    s_snapshot.peak = s_snapshot.rms = 0;
    s_snapshot.looping = command == SPI_ID_AUDIO_RECORDER_PLAY && option != 0;
    s_snapshot.path[0] = '\0';
    s_snapshot.phase = command == SPI_ID_AUDIO_RECORDER_RECORD ? RECORDER_RECORDING
                       : command == SPI_ID_AUDIO_RECORDER_PLAY ? RECORDER_PLAYING
                                                               : RECORDER_SAVING;
    portEXIT_CRITICAL(&s_lock);
  }
  host_recorder_snapshot_t value;
  portENTER_CRITICAL(&s_lock);
  value = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
  memset(out, 0, RECORDER_STATUS_BYTES);
  out[0] = atomic_load(&s_active);
  out[1] = value.busy;
  out[2] = out[0] && (atomic_load(&s_closing) || (value.busy && atomic_load(&s_cancel)))
               ? RECORDER_STOPPING
               : value.phase;
  out[3] = value.looping;
  memcpy(out + RECORDER_ERROR_OFFSET, &value.error, sizeof(value.error));
  memcpy(out + RECORDER_SAMPLES_OFFSET, &value.samples, sizeof(value.samples));
  memcpy(out + RECORDER_POSITION_OFFSET, &value.position, sizeof(value.position));
  memcpy(out + RECORDER_REPEATS_OFFSET, &value.repeats, sizeof(value.repeats));
  memcpy(out + RECORDER_PEAK_OFFSET, &value.peak, sizeof(value.peak));
  memcpy(out + RECORDER_RMS_OFFSET, &value.rms, sizeof(value.rms));
  memcpy(out + RECORDER_PATH_OFFSET, value.path, sizeof(value.path));
  *out_length = RECORDER_STATUS_BYTES;
  return SPI_STATUS_OK;
}
