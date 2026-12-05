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
#include "freertos/semphr.h"
#include <stdlib.h>
#define LIVE_PREFILL_SAMPLES   1280U
#define LIVE_OUTPUT_MULTIPLIER 4U
#define LIVE_OUTPUT_RATE       (RF_AUDIO_RATE * LIVE_OUTPUT_MULTIPLIER)
#define LIVE_STACK_BYTES       4096U
#define LIVE_TIMEOUT_US        120000000LL
#define LIVE_CLEANUP_MS        100U
#define LIVE_CENTER            128
#define LIVE_SCALE             256
static const char *TAG = "RF_AUDIO_LIVE";
typedef struct {
  rf_audio_assembly_t assembly;
  uint8_t pcm[RF_AUDIO_MAX_BYTES];
  SemaphoreHandle_t mutex;
  atomic_bool cancel, done;
  atomic_uint played, missing, latency_ms;
  atomic_int error;
  int64_t first_packet_us;
} rf_audio_live_t;
static void play(void *arg) {
  rf_audio_live_t *live = arg;
  esp_err_t err = audio_i2s_stream_start(LIVE_OUTPUT_RATE);
  bool opened = err == ESP_OK;
  uint32_t total = live->assembly.total;
  for (uint32_t offset = 0;
       opened && err == ESP_OK && offset < total && !atomic_load(&live->cancel);) {
    int16_t samples[RF_AUDIO_DATA_SIZE * LIVE_OUTPUT_MULTIPLIER];
    uint32_t count = total - offset;
    if (count > RF_AUDIO_DATA_SIZE)
      count = RF_AUDIO_DATA_SIZE;
    xSemaphoreTake(live->mutex, portMAX_DELAY);
    uint32_t seq = offset / RF_AUDIO_DATA_SIZE;
    bool present = (live->assembly.bitmap[seq / 8U] & (1U << (seq % 8U))) != 0;
    for (uint32_t i = 0; i < count; ++i) {
      int16_t sample = present ? ((int)live->pcm[offset + i] - LIVE_CENTER) * LIVE_SCALE : 0;
      for (uint32_t j = 0; j < LIVE_OUTPUT_MULTIPLIER; ++j)
        samples[i * LIVE_OUTPUT_MULTIPLIER + j] = sample;
    }
    xSemaphoreGive(live->mutex);
    if (!present)
      atomic_fetch_add(&live->missing, count);
    if (!offset)
      atomic_store(&live->latency_ms, (esp_timer_get_time() - live->first_packet_us) / 1000);
    if (audio_i2s_stream_write(samples, count * LIVE_OUTPUT_MULTIPLIER) !=
        (int)(count * LIVE_OUTPUT_MULTIPLIER)) {
      err = ESP_FAIL;
      break;
    }
    offset += count;
    atomic_store(&live->played, offset);
  }
  if (opened)
    audio_i2s_stream_stop();
  atomic_store(&live->error, err);
  atomic_store(&live->done, true);
  vTaskDelete(NULL);
}
void rf_audio_live_run(atomic_bool *stop, void (*publish)(const rf_audio_status_t *)) {
  rf_audio_status_t status = {.active = true, .live = true, .phase = RF_AUDIO_LISTENING};
  rf_audio_live_t *live = heap_caps_calloc(1, sizeof(*live), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bool power = false, lease = false, prepared = false, player = false;
  esp_err_t err = live ? ESP_OK : ESP_ERR_NO_MEM;
  if (live) {
    live->mutex = xSemaphoreCreateMutex();
    if (!live->mutex)
      err = ESP_ERR_NO_MEM;
  }
  if (err == ESP_OK) {
    err = power_manager_no_sleep_acquire();
    power = err == ESP_OK;
  }
  if (err == ESP_OK) {
    err = cc1101_lease_acquire();
    lease = err == ESP_OK;
  }
  if (err == ESP_OK) {
    prepared = true;
    err = cc1101_audio_prepare_live(RF_AUDIO_FREQUENCY);
  }
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Listening for low-latency audio");
    led_signal_info();
  }
  int64_t deadline = esp_timer_get_time() + LIVE_TIMEOUT_US;
  publish(&status);
  while (err == ESP_OK && !atomic_load(stop) && !(player && atomic_load(&live->done))) {
    if (esp_timer_get_time() >= deadline) {
      err = ESP_ERR_TIMEOUT;
      break;
    }
    uint8_t packet[RF_AUDIO_PACKET_SIZE];
    bool present, crc_ok;
    err = cc1101_audio_receive_live(packet, &present, &crc_ok, &status.rssi_half_dbm);
    if (err != ESP_OK)
      break;
    if (present && !crc_ok)
      ++status.bad_crc;
    if (present && crc_ok) {
      ++status.packets;
      xSemaphoreTake(live->mutex, portMAX_DELAY);
      rf_audio_accept(&live->assembly, live->pcm, packet);
      rf_audio_assembly_t *a = &live->assembly;
      status.received = a->received;
      status.total = a->total;
      status.session = a->session;
      status.crc = a->crc;
      status.duplicates = a->duplicates;
      status.rejected = a->rejected;
      status.integrity_ok = a->complete && a->valid;
      memcpy(status.name, a->name, sizeof(status.name));
      xSemaphoreGive(live->mutex);
      if (status.total && !live->first_packet_us)
        live->first_packet_us = esp_timer_get_time();
      if (!player && (status.received >= LIVE_PREFILL_SAMPLES ||
                      (status.total && status.received == status.total))) {
        if (xTaskCreatePinnedToCore(play,
                                    "rf_audio_live",
                                    LIVE_STACK_BYTES,
                                    live,
                                    SYS_PRIO_SERVICE_HI,
                                    NULL,
                                    SYS_CORE_RADIO) != pdPASS) {
          err = ESP_ERR_NO_MEM;
          break;
        }
        player = true;
      }
    }
    status.phase = player         ? RF_AUDIO_PLAYING
                   : status.total ? RF_AUDIO_RECEIVING
                                  : RF_AUDIO_LISTENING;
    status.played_samples = atomic_load(&live->played);
    status.missing_samples = atomic_load(&live->missing);
    status.start_latency_ms = atomic_load(&live->latency_ms);
    publish(&status);
    vTaskDelay(1);
  }
  if (live && player) {
    if (err != ESP_OK || atomic_load(stop))
      atomic_store(&live->cancel, true);
    while (!atomic_load(&live->done))
      vTaskDelay(1);
    if (err == ESP_OK)
      err = atomic_load(&live->error);
    status.played_samples = atomic_load(&live->played);
    status.missing_samples = atomic_load(&live->missing);
    status.start_latency_ms = atomic_load(&live->latency_ms);
  }
  if (prepared)
    do {
      status.cleanup_error = cc1101_bench_restore();
      if (status.cleanup_error != ESP_OK) {
        status.phase = RF_AUDIO_STOPPING;
        publish(&status);
        vTaskDelay(pdMS_TO_TICKS(LIVE_CLEANUP_MS));
      }
    } while (status.cleanup_error != ESP_OK);
  if (lease)
    do {
      status.cleanup_error = cc1101_lease_release();
      if (status.cleanup_error != ESP_OK)
        vTaskDelay(pdMS_TO_TICKS(LIVE_CLEANUP_MS));
    } while (status.cleanup_error != ESP_OK);
  if (power)
    power_manager_no_sleep_release();
  if (live) {
    if (live->mutex)
      vSemaphoreDelete(live->mutex);
    free(live);
  }
  status.error = err;
  status.active = false;
  status.phase = atomic_load(stop) ? RF_AUDIO_IDLE : err == ESP_OK ? RF_AUDIO_DONE : RF_AUDIO_ERROR;
  publish(&status);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Live audio failed: %s", esp_err_to_name(err));
    led_signal_error();
  } else if (status.missing_samples) {
    ESP_LOGW(TAG, "Concealed %lu missing samples", (unsigned long)status.missing_samples);
    led_signal_warning();
  } else {
    ESP_LOGI(TAG, "Live audio done, start=%lu ms", (unsigned long)status.start_latency_ms);
    led_signal_info();
  }
}
