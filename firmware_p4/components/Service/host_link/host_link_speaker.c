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

#include "host_link_speaker.h"

#include <stdatomic.h>
#include <string.h>
#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "audio_i2s.h"
#include "speaker_catalog.h"
#include "host_link_player.h"

#define SPEAKER_STACK_BYTES  8192U
#define SPEAKER_STATUS_BYTES 12U
#define SPEAKER_ERROR_OFFSET 2U
#define SPEAKER_NOTE_OFFSET  6U
#define SPEAKER_COUNT_OFFSET 8U
#define SPEAKER_FREQ_OFFSET  10U
#define SPEAKER_MAX_NOTES    64U
#define SPEAKER_AMP          0.75f
#define SPEAKER_TEMPO        100U
#define SPEAKER_TEXT_BYTES   32U
#define SPEAKER_LIST_HEADER  34U
#define SPEAKER_LIST_ROW     38U

static const char *TAG = "HOST_SPEAKER";
static atomic_bool s_pending, s_cancel;
static atomic_uint_least16_t s_note, s_count, s_frequency;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static const speaker_catalog_song_t *s_song;

bool host_speaker_is_active(void) {
  return atomic_load(&s_pending);
}

void host_speaker_stop(void) {
  if (host_speaker_is_active())
    atomic_store(&s_cancel, true);
}

static bool progress(int index, int count, uint16_t frequency, void *context) {
  (void)context;
  atomic_store(&s_note, index);
  atomic_store(&s_count, count);
  atomic_store(&s_frequency, frequency);
  return !atomic_load(&s_cancel);
}

static void worker(void *context) {
  (void)context;
  audio_note_t notes[SPEAKER_MAX_NOTES];
  uint16_t count = s_song->count;
  uint8_t tempo = s_song->tempo_pct ? s_song->tempo_pct : SPEAKER_TEMPO;
  for (uint16_t index = 0; index < count; index++) {
    notes[index] = s_song->notes[index];
    uint32_t duration = (uint32_t)notes[index].dur_ms * tempo / SPEAKER_TEMPO;
    notes[index].dur_ms = duration ? duration : 1;
  }
  esp_err_t error = audio_i2s_play_song_cb(notes, count, SPEAKER_AMP, progress, NULL);
  atomic_store(&s_frequency, 0);
  if (error == ESP_OK && !atomic_load(&s_cancel)) {
    atomic_store(&s_note, count);
    ESP_LOGI(TAG, "Speaker playback completed");
    led_signal_info();
  } else if (error != ESP_OK) {
    ESP_LOGW(TAG, "Speaker playback failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}

static uint8_t catalog(const uint8_t *payload,
                       uint16_t length,
                       uint8_t *out,
                       uint16_t capacity,
                       uint16_t *out_length) {
  if (length != 1 || payload == NULL)
    return SPI_STATUS_INVALID_ARG;
  const speaker_catalog_category_t *category = speaker_catalog_category(payload[0]);
  if (category == NULL || category->count > UINT8_MAX || speaker_catalog_count() > UINT8_MAX)
    return SPI_STATUS_INVALID_ARG;
  uint32_t size = SPEAKER_LIST_HEADER + category->count * SPEAKER_LIST_ROW;
  if (size > capacity)
    return SPI_STATUS_INVALID_ARG;
  memset(out, 0, size);
  out[0] = speaker_catalog_count();
  out[1] = category->count;
  snprintf((char *)out + 2, SPEAKER_TEXT_BYTES, "%s", category->name);
  for (uint16_t index = 0; index < category->count; index++) {
    const speaker_catalog_song_t *song = &category->songs[index];
    uint8_t *row = out + SPEAKER_LIST_HEADER + index * SPEAKER_LIST_ROW;
    snprintf((char *)row, SPEAKER_TEXT_BYTES, "%s", song->name);
    memcpy(row + SPEAKER_TEXT_BYTES, &song->count, sizeof(song->count));
    uint32_t duration = 0;
    uint8_t tempo = song->tempo_pct ? song->tempo_pct : SPEAKER_TEMPO;
    for (uint16_t note = 0; note < song->count; note++) {
      uint32_t value = (uint32_t)song->notes[note].dur_ms * tempo / SPEAKER_TEMPO;
      duration += value ? value : 1;
    }
    memcpy(row + SPEAKER_TEXT_BYTES + sizeof(song->count), &duration, sizeof(duration));
  }
  *out_length = size;
  return SPI_STATUS_OK;
}

uint8_t host_speaker_handle(uint16_t command,
                            const uint8_t *payload,
                            uint16_t length,
                            uint8_t *out,
                            uint16_t capacity,
                            uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_AUDIO_SPEAKER_CATALOG)
    return catalog(payload, length, out, capacity, out_length);
  if (command == SPI_ID_AUDIO_SPEAKER_START) {
    if (length != 2 || payload == NULL || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    const speaker_catalog_category_t *category = speaker_catalog_category(payload[0]);
    if (category == NULL || payload[1] >= category->count ||
        category->songs[payload[1]].count > SPEAKER_MAX_NOTES)
      return SPI_STATUS_INVALID_ARG;
    if (host_player_is_active())
      return SPI_STATUS_BUSY;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    atomic_store(&s_cancel, false);
    atomic_store(&s_note, 0);
    atomic_store(&s_frequency, 0);
    atomic_store(&s_error, ESP_OK);
    s_song = &category->songs[payload[1]];
    atomic_store(&s_count, s_song->count);
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_speaker",
                                        SPEAKER_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate speaker worker in PSRAM");
      led_signal_error();
      atomic_store(&s_pending, false);
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_AUDIO_SPEAKER_STATUS && command != SPI_ID_AUDIO_SPEAKER_STOP)
    return SPI_STATUS_UNSUPPORTED;
  bool is_session_stop = command == SPI_ID_AUDIO_SPEAKER_STOP && length == 0;
  if ((!is_session_stop && length != sizeof(s_ticket)) || capacity < SPEAKER_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (command == SPI_ID_AUDIO_SPEAKER_STOP)
    host_speaker_stop();
  bool is_pending = atomic_load(&s_pending);
  memset(out, 0, SPEAKER_STATUS_BYTES);
  out[0] = is_pending;
  out[1] = atomic_load(&s_cancel);
  uint16_t note = atomic_load(&s_note), count = atomic_load(&s_count);
  uint16_t frequency = atomic_load(&s_frequency);
  memcpy(out + SPEAKER_NOTE_OFFSET, &note, sizeof(note));
  memcpy(out + SPEAKER_COUNT_OFFSET, &count, sizeof(count));
  memcpy(out + SPEAKER_FREQ_OFFSET, &frequency, sizeof(frequency));
  if (!is_pending) {
    int32_t error = atomic_load(&s_error);
    memcpy(out + SPEAKER_ERROR_OFFSET, &error, sizeof(error));
  }
  *out_length = SPEAKER_STATUS_BYTES;
  return SPI_STATUS_OK;
}
