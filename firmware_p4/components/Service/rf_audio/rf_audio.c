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

#include "rf_audio.h"
#include "rf_audio_live.h"
#include "rf_audio_wire.h"
#include "cc1101_audio.h"
#include "cc1101_bench.h"
#include "cc1101_lease.h"
#include "audio_i2s.h"
#include "power_manager.h"
#include "led_control.h"
#include "sys_prio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>
#define RF_AUDIO_STACK_BYTES 6144U
#define RF_AUDIO_TIMEOUT_US  120000000LL
#define RF_AUDIO_POLL_MS     2U
#define RF_AUDIO_CLEANUP_MS  100U
#define RF_AUDIO_PCM_CHUNK   128U
#define RF_AUDIO_PCM_SCALE   256
#define RF_AUDIO_PCM_CENTER  128
static const char *TAG = "RF_AUDIO";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static rf_audio_status_t s_status;
static atomic_bool s_stop;
static const void *s_owner;
static const char s_local_owner;
static void publish(const rf_audio_status_t *status) {
  portENTER_CRITICAL(&s_lock);
  s_status = *status;
  if (!status->active)
    s_owner = NULL;
  portEXIT_CRITICAL(&s_lock);
}
void rf_audio_get_status(rf_audio_status_t *status) {
  if (!status)
    return;
  portENTER_CRITICAL(&s_lock);
  *status = s_status;
  portEXIT_CRITICAL(&s_lock);
}
bool rf_audio_session_is_active(const void *owner) {
  portENTER_CRITICAL(&s_lock);
  bool is_active = owner != NULL && s_owner == owner && s_status.active;
  portEXIT_CRITICAL(&s_lock);
  return is_active;
}
esp_err_t rf_audio_session_stop(const void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool is_owned = s_owner == owner && s_status.active;
  if (is_owned)
    atomic_store(&s_stop, true);
  portEXIT_CRITICAL(&s_lock);
  return is_owned ? ESP_OK : ESP_ERR_NOT_FOUND;
}
void rf_audio_stop(void) {
  (void)rf_audio_session_stop(&s_local_owner);
}
static void worker(void *unused) {
  if (unused) {
    rf_audio_live_run(&s_stop, publish);
    vTaskDelete(NULL);
    return;
  }
  rf_audio_status_t status = {.active = true, .phase = RF_AUDIO_LISTENING, .rssi_half_dbm = -240};
  rf_audio_assembly_t assembly = {0};
  uint8_t *pcm = heap_caps_malloc(RF_AUDIO_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bool lease = false, power = false, prepared = false, audio = false;
  esp_err_t err = pcm ? power_manager_no_sleep_acquire() : ESP_ERR_NO_MEM;
  if (err == ESP_OK) {
    power = true;
    err = cc1101_lease_acquire();
  }
  if (err == ESP_OK) {
    lease = true;
    prepared = true;
    err = cc1101_audio_prepare(RF_AUDIO_FREQUENCY);
  }
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Waiting for RF audio at %lu Hz", (unsigned long)RF_AUDIO_FREQUENCY);
    led_signal_info();
  }
  publish(&status);
  int64_t deadline = esp_timer_get_time() + RF_AUDIO_TIMEOUT_US;
  while (err == ESP_OK && !atomic_load(&s_stop) && !assembly.complete) {
    if (esp_timer_get_time() >= deadline) {
      err = ESP_ERR_TIMEOUT;
      break;
    }
    uint8_t packet[RF_AUDIO_PACKET_SIZE];
    bool present, crc_ok;
    err = cc1101_audio_receive(packet, &present, &crc_ok, &status.rssi_half_dbm);
    if (err != ESP_OK)
      break;
    if (present) {
      if (!crc_ok)
        ++status.bad_crc;
      else {
        ++status.packets;
        rf_audio_accept(&assembly, pcm, packet);
        status.received = assembly.received;
        status.total = assembly.total;
        status.duplicates = assembly.duplicates;
        status.rejected = assembly.rejected;
        status.crc = assembly.crc;
        status.session = assembly.session;
        memcpy(status.name, assembly.name, sizeof(status.name));
        if (assembly.total)
          status.phase = RF_AUDIO_RECEIVING;
      }
    }
    publish(&status);
    vTaskDelay(pdMS_TO_TICKS(RF_AUDIO_POLL_MS) ? pdMS_TO_TICKS(RF_AUDIO_POLL_MS) : 1);
  }
  status.error = err;
  /* Keep the task-owned radio lease until checked restoration succeeds. */
  if (prepared) {
    do {
      status.cleanup_error = cc1101_bench_restore();
      if (status.cleanup_error != ESP_OK) {
        status.phase = RF_AUDIO_STOPPING;
        publish(&status);
        vTaskDelay(pdMS_TO_TICKS(RF_AUDIO_CLEANUP_MS));
      }
    } while (status.cleanup_error != ESP_OK);
  }
  if (lease) {
    do {
      status.cleanup_error = cc1101_lease_release();
      if (status.cleanup_error != ESP_OK)
        vTaskDelay(pdMS_TO_TICKS(RF_AUDIO_CLEANUP_MS));
    } while (status.cleanup_error != ESP_OK);
  }
  if (err == ESP_OK && assembly.complete && !assembly.valid)
    err = ESP_ERR_INVALID_CRC;
  status.integrity_ok = assembly.complete && assembly.valid;
  if (err == ESP_OK && status.integrity_ok && !atomic_load(&s_stop)) {
    ESP_LOGI(TAG,
             "RF verified session=%08lx bytes=%lu crc=%08lx packets=%lu duplicates=%lu bad=%lu",
             (unsigned long)status.session,
             (unsigned long)status.total,
             (unsigned long)status.crc,
             (unsigned long)status.packets,
             (unsigned long)status.duplicates,
             (unsigned long)status.bad_crc);
    led_signal_info();
    status.phase = RF_AUDIO_PLAYING;
    publish(&status);
    err = audio_i2s_stream_start(RF_AUDIO_RATE);
    audio = err == ESP_OK;
    for (uint32_t offset = 0; err == ESP_OK && offset < assembly.total && !atomic_load(&s_stop);) {
      int16_t samples[RF_AUDIO_PCM_CHUNK];
      size_t count = assembly.total - offset;
      if (count > RF_AUDIO_PCM_CHUNK)
        count = RF_AUDIO_PCM_CHUNK;
      for (size_t i = 0; i < count; ++i)
        samples[i] = ((int)pcm[offset + i] - RF_AUDIO_PCM_CENTER) * RF_AUDIO_PCM_SCALE;
      if (audio_i2s_stream_write(samples, count) != (int)count) {
        err = ESP_FAIL;
        break;
      }
      offset += count;
      status.played_samples = offset;
      publish(&status);
    }
  }
  if (audio)
    audio_i2s_stream_stop();
  if (power)
    power_manager_no_sleep_release();
  free(pcm);
  status.error = err;
  status.active = false;
  status.phase = atomic_load(&s_stop) ? RF_AUDIO_IDLE
                 : err == ESP_OK      ? RF_AUDIO_DONE
                                      : RF_AUDIO_ERROR;
  publish(&status);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Audio transfer/playback failed: %s", esp_err_to_name(err));
    led_signal_error();
  }
  ESP_LOGI(TAG,
           "END phase=%u received=%lu/%lu played=%lu integrity=%u error=%s cleanup=%s",
           status.phase,
           (unsigned long)status.received,
           (unsigned long)status.total,
           (unsigned long)status.played_samples,
           status.integrity_ok,
           esp_err_to_name(status.error),
           esp_err_to_name(status.cleanup_error));
  vTaskDelete(NULL);
}
esp_err_t rf_audio_session_start(const void *owner, bool live) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool busy = s_status.active;
  if (!busy) {
    memset(&s_status, 0, sizeof(s_status));
    s_status.active = true;
    s_status.phase = RF_AUDIO_LISTENING;
    s_status.live = live;
    s_owner = owner;
    atomic_store(&s_stop, false);
  }
  portEXIT_CRITICAL(&s_lock);
  if (busy)
    return ESP_ERR_INVALID_STATE;
  if (xTaskCreatePinnedToCore(worker,
                              "rf_audio",
                              RF_AUDIO_STACK_BYTES,
                              live ? (void *)1 : NULL,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    rf_audio_status_t failure = {.phase = RF_AUDIO_ERROR, .error = ESP_ERR_NO_MEM};
    publish(&failure);
    ESP_LOGE(TAG, "Unable to create RF audio task");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t rf_audio_start(void) {
  return rf_audio_session_start(&s_local_owner, false);
}
esp_err_t rf_audio_start_live(void) {
  return rf_audio_session_start(&s_local_owner, true);
}
