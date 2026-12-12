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

#include "media_player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"

#include "audio_i2s.h"
#include "led_control.h"
#include "mp3dec.h"
#include "power_manager.h"
#include "sys_prio.h"

#define PLAYER_STACK_BYTES     8192U
#define PLAYER_READ_BYTES      4096U
#define PLAYER_PCM_SAMPLES     2304U
#define PLAYER_WAV_FRAMES      512U
#define PLAYER_WAIT_MS         20U
#define PLAYER_CLEANUP_MS      100U
#define PLAYER_RATE_MIN        8000U
#define PLAYER_RATE_MAX        48000U
#define PLAYER_MS_PER_SECOND   1000U
#define PLAYER_RIFF_HEADER     12U
#define PLAYER_CHUNK_HEADER    8U
#define PLAYER_FMT_BYTES       16U
#define PLAYER_MP3_SYNC_MIN    4U
#define PLAYER_MAX_CHANNELS    2U
#define PLAYER_PCM_BITS        16U
#define PLAYER_PCM_FORMAT      1U
#define PLAYER_BYTE_SHIFT      8U
#define PLAYER_ID3_HEADER      10U
#define PLAYER_ID3_FOOTER_FLAG 0x10U
#define PLAYER_ID3_SIZE_MASK   0x7FU
#define PLAYER_ID3_SIZE_SHIFT  7U

static const char *TAG = "MEDIA_PLAYER";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static media_player_status_t s_status;
static atomic_bool s_stop;
static atomic_bool s_pause;
static atomic_bool s_seek_pending;
static uint32_t s_seek_ms;
static bool s_is_wav;
static const void *s_owner;

typedef struct {
  uint32_t rate;
  uint32_t size;
  uint16_t channels;
  long offset;
} media_player_wav_t;

typedef struct {
  FILE *file;
  uint8_t *input;
  int16_t *pcm;
  int16_t *mono;
  media_player_status_t status;
  bool has_audio;
} media_player_context_t;

static void publish(const media_player_status_t *status) {
  portENTER_CRITICAL(&s_lock);
  s_status = *status;
  if (!status->active)
    s_owner = NULL;
  portEXIT_CRITICAL(&s_lock);
}

void media_player_status(media_player_status_t *out_status) {
  if (out_status == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_status = s_status;
  portEXIT_CRITICAL(&s_lock);
}

bool media_player_is_owned_by(const void *owner) {
  portENTER_CRITICAL(&s_lock);
  bool is_owned = owner != NULL && owner == s_owner && s_status.active;
  portEXIT_CRITICAL(&s_lock);
  return is_owned;
}

void media_player_stop(const void *owner) {
  portENTER_CRITICAL(&s_lock);
  if (owner != NULL && owner == s_owner)
    atomic_store(&s_stop, true);
  portEXIT_CRITICAL(&s_lock);
}

void media_player_pause(const void *owner, bool paused) {
  portENTER_CRITICAL(&s_lock);
  if (owner != NULL && owner == s_owner)
    atomic_store(&s_pause, paused);
  portEXIT_CRITICAL(&s_lock);
}

esp_err_t media_player_seek(const void *owner, uint32_t position_ms) {
  portENTER_CRITICAL(&s_lock);
  if (owner == NULL || owner != s_owner || !s_status.active || atomic_load(&s_stop)) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  if (!s_is_wav || s_status.sample_rate == 0) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_NOT_SUPPORTED;
  }
  s_seek_ms = position_ms > s_status.duration_ms ? s_status.duration_ms : position_ms;
  atomic_store(&s_seek_pending, true);
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}

static esp_err_t seek_wav(FILE *file, const media_player_wav_t *wave, uint32_t *consumed) {
  portENTER_CRITICAL(&s_lock);
  bool is_pending = atomic_load(&s_seek_pending);
  uint32_t target = s_seek_ms;
  atomic_store(&s_seek_pending, false);
  portEXIT_CRITICAL(&s_lock);
  if (!is_pending)
    return ESP_OK;
  uint32_t frame_bytes = wave->channels * sizeof(int16_t);
  uint64_t frames = (uint64_t)target * wave->rate / PLAYER_MS_PER_SECOND;
  uint64_t offset = frames * frame_bytes;
  if (offset > wave->size)
    offset = wave->size;
  if (fseek(file, wave->offset + (long)offset, SEEK_SET) != 0)
    return ESP_FAIL;
  *consumed = (uint32_t)offset;
  return ESP_OK;
}

static uint32_t read_u32(const uint8_t *data) {
  return (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16) |
         ((uint32_t)data[3] << 24);
}

static uint16_t read_u16(const uint8_t *data) {
  return (uint16_t)data[0] | ((uint16_t)data[1] << PLAYER_BYTE_SHIFT);
}

static esp_err_t parse_wav(FILE *file, media_player_wav_t *out) {
  uint8_t header[PLAYER_RIFF_HEADER];
  if (fseek(file, 0, SEEK_END) != 0)
    return ESP_FAIL;
  long length = ftell(file);
  if (length < PLAYER_RIFF_HEADER || fseek(file, 0, SEEK_SET) != 0 ||
      fread(header, 1, sizeof(header), file) != sizeof(header) || memcmp(header, "RIFF", 4) != 0 ||
      memcmp(header + 8, "WAVE", 4) != 0)
    return ESP_ERR_INVALID_ARG;
  uint64_t end = (uint64_t)read_u32(header + 4) + PLAYER_CHUNK_HEADER;
  if (end > (uint64_t)length || end < PLAYER_RIFF_HEADER)
    return ESP_ERR_INVALID_SIZE;
  bool has_format = false;
  for (uint64_t offset = PLAYER_RIFF_HEADER; offset + PLAYER_CHUNK_HEADER <= end;) {
    uint8_t chunk[PLAYER_CHUNK_HEADER];
    if (fseek(file, (long)offset, SEEK_SET) != 0 ||
        fread(chunk, 1, sizeof(chunk), file) != sizeof(chunk))
      return ESP_FAIL;
    uint32_t size = read_u32(chunk + 4);
    uint64_t body = offset + PLAYER_CHUNK_HEADER;
    if (body + size > end)
      return ESP_ERR_INVALID_SIZE;
    if (memcmp(chunk, "fmt ", 4) == 0) {
      uint8_t format[PLAYER_FMT_BYTES];
      if (size < sizeof(format) || fread(format, 1, sizeof(format), file) != sizeof(format))
        return ESP_ERR_INVALID_SIZE;
      out->channels = read_u16(format + 2);
      out->rate = read_u32(format + 4);
      if (read_u16(format) != PLAYER_PCM_FORMAT || read_u16(format + 14) != PLAYER_PCM_BITS ||
          out->channels < 1 || out->channels > PLAYER_MAX_CHANNELS || out->rate < PLAYER_RATE_MIN ||
          out->rate > PLAYER_RATE_MAX || read_u16(format + 12) != out->channels * sizeof(int16_t))
        return ESP_ERR_NOT_SUPPORTED;
      has_format = true;
    } else if (memcmp(chunk, "data", 4) == 0) {
      if (!has_format || size == 0 || size % (out->channels * sizeof(int16_t)) != 0)
        return ESP_ERR_INVALID_SIZE;
      out->offset = (long)body;
      out->size = size;
      return fseek(file, out->offset, SEEK_SET) == 0 ? ESP_OK : ESP_FAIL;
    }
    offset = body + size + (size & 1U);
  }
  return ESP_ERR_INVALID_ARG;
}

static esp_err_t wait_playing(media_player_status_t *status) {
  while (atomic_load(&s_pause) && !atomic_load(&s_stop) && !atomic_load(&s_seek_pending)) {
    status->paused = true;
    publish(status);
    vTaskDelay(pdMS_TO_TICKS(PLAYER_WAIT_MS));
  }
  status->paused = atomic_load(&s_pause);
  return atomic_load(&s_stop) ? ESP_ERR_INVALID_STATE : ESP_OK;
}

static esp_err_t play_wav(media_player_context_t *context) {
  FILE *file = context->file;
  uint8_t *input = context->input;
  int16_t *mono = context->mono;
  media_player_status_t *status = &context->status;
  media_player_wav_t wave = {0};
  esp_err_t error = parse_wav(file, &wave);
  if (error != ESP_OK)
    return error;
  status->sample_rate = wave.rate;
  uint32_t frame_bytes = wave.channels * sizeof(int16_t);
  status->duration_ms =
      (uint32_t)((uint64_t)wave.size * PLAYER_MS_PER_SECOND / frame_bytes / wave.rate);
  error = audio_i2s_stream_start(wave.rate);
  if (error != ESP_OK)
    return error;
  context->has_audio = true;
  uint32_t consumed = 0;
  while (consumed < wave.size && !atomic_load(&s_stop)) {
    if (wait_playing(status) != ESP_OK)
      break;
    error = seek_wav(file, &wave, &consumed);
    if (error != ESP_OK)
      return error;
    status->position_ms =
        (uint32_t)((uint64_t)consumed * PLAYER_MS_PER_SECOND / frame_bytes / wave.rate);
    publish(status);
    if (status->paused || consumed == wave.size)
      continue;
    uint32_t bytes = wave.size - consumed;
    if (bytes > PLAYER_WAV_FRAMES * frame_bytes)
      bytes = PLAYER_WAV_FRAMES * frame_bytes;
    if (fread(input, 1, bytes, file) != bytes)
      return ESP_FAIL;
    uint32_t frames = bytes / frame_bytes;
    for (uint32_t i = 0; i < frames; ++i) {
      int32_t sample = (int16_t)read_u16(input + i * frame_bytes);
      if (wave.channels == PLAYER_MAX_CHANNELS)
        sample = (sample + (int16_t)read_u16(input + i * frame_bytes + sizeof(int16_t))) /
                 PLAYER_MAX_CHANNELS;
      mono[i] = (int16_t)sample;
    }
    if (audio_i2s_stream_write(mono, (int)frames) != frames)
      return ESP_FAIL;
    consumed += bytes;
    status->position_ms =
        (uint32_t)((uint64_t)consumed * PLAYER_MS_PER_SECOND / frame_bytes / wave.rate);
    publish(status);
  }
  return ESP_OK;
}

static esp_err_t skip_id3(FILE *file) {
  uint8_t header[PLAYER_ID3_HEADER];
  size_t read = fread(header, 1, sizeof(header), file);
  if (read != sizeof(header) || memcmp(header, "ID3", 3) != 0)
    return fseek(file, 0, SEEK_SET) == 0 ? ESP_OK : ESP_FAIL;
  uint32_t length = 0;
  for (size_t i = 6; i < sizeof(header); ++i) {
    if (header[i] > PLAYER_ID3_SIZE_MASK)
      return ESP_ERR_INVALID_ARG;
    length = (length << PLAYER_ID3_SIZE_SHIFT) | header[i];
  }
  length += PLAYER_ID3_HEADER;
  if (header[3] == 4 && (header[5] & PLAYER_ID3_FOOTER_FLAG))
    length += PLAYER_ID3_HEADER;
  if (fseek(file, 0, SEEK_END) != 0)
    return ESP_FAIL;
  long file_size = ftell(file);
  if (file_size < 0 || (uint64_t)length > (uint64_t)file_size)
    return ESP_ERR_INVALID_SIZE;
  return fseek(file, length, SEEK_SET) == 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t play_mp3(media_player_context_t *context) {
  FILE *file = context->file;
  uint8_t *input = context->input;
  int16_t *pcm = context->pcm;
  int16_t *mono = context->mono;
  media_player_status_t *status = &context->status;
  esp_err_t error = skip_id3(file);
  if (error != ESP_OK)
    return error;
  HMP3Decoder decoder = MP3InitDecoder();
  if (decoder == NULL) {
    ESP_LOGE(TAG, "Cannot allocate MP3 decoder");
    return ESP_ERR_NO_MEM;
  }
  uint8_t *cursor = input;
  int left = 0;
  bool eof = false, refill = true, decoded = false;
  uint64_t samples = 0;
  while (!atomic_load(&s_stop)) {
    vTaskDelay(1);
    if (wait_playing(status) != ESP_OK)
      break;
    if (refill || left < PLAYER_READ_BYTES / 2) {
      if (left != 0 && cursor != input)
        memmove(input, cursor, left);
      cursor = input;
      size_t got = fread(input + left, 1, PLAYER_READ_BYTES - left, file);
      left += (int)got;
      eof = got == 0;
      refill = false;
      if (ferror(file)) {
        error = ESP_FAIL;
        break;
      }
    }
    if (left < PLAYER_MP3_SYNC_MIN && eof)
      break;
    int offset = MP3FindSyncWord(cursor, left);
    if (offset < 0) {
      if (eof)
        break;
      left = 0;
      continue;
    }
    cursor += offset;
    left -= offset;
    int previous = left;
    int result = MP3Decode(decoder, &cursor, &left, pcm, 0);
    if (result != 0) {
      if (result == ERR_MP3_INDATA_UNDERFLOW || result == ERR_MP3_MAINDATA_UNDERFLOW) {
        if (eof)
          break;
        if (previous == left && left == PLAYER_READ_BYTES) {
          error = ESP_FAIL;
          break;
        }
        refill = true;
      } else if (left > 0) {
        ++cursor;
        --left;
      }
      continue;
    }
    MP3FrameInfo frame;
    MP3GetLastFrameInfo(decoder, &frame);
    if (frame.samprate < PLAYER_RATE_MIN || frame.samprate > PLAYER_RATE_MAX || frame.nChans < 1 ||
        frame.nChans > PLAYER_MAX_CHANNELS || frame.outputSamps <= 0 ||
        frame.outputSamps > PLAYER_PCM_SAMPLES || frame.outputSamps % frame.nChans != 0 ||
        (context->has_audio && status->sample_rate != (uint32_t)frame.samprate)) {
      error = ESP_ERR_NOT_SUPPORTED;
      break;
    }
    if (!context->has_audio) {
      error = audio_i2s_stream_start(frame.samprate);
      if (error != ESP_OK)
        break;
      context->has_audio = true;
      status->sample_rate = frame.samprate;
    }
    int count = frame.outputSamps / frame.nChans;
    for (int i = 0; i < count; ++i)
      mono[i] = frame.nChans == PLAYER_MAX_CHANNELS
                    ? (int16_t)(((int32_t)pcm[2 * i] + pcm[2 * i + 1]) / PLAYER_MAX_CHANNELS)
                    : pcm[i];
    if (audio_i2s_stream_write(mono, count) != count) {
      error = ESP_FAIL;
      break;
    }
    decoded = true;
    samples += count;
    status->position_ms = (uint32_t)(samples * PLAYER_MS_PER_SECOND / status->sample_rate);
    publish(status);
  }
  MP3FreeDecoder(decoder);
  return !decoded && !atomic_load(&s_stop) && error == ESP_OK ? ESP_ERR_INVALID_ARG : error;
}

static void worker(void *arg) {
  char *path = arg;
  media_player_context_t context = {.status.active = true};
  bool power = false;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  power = true;
  context.input = heap_caps_malloc(PLAYER_READ_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  context.pcm =
      heap_caps_malloc(PLAYER_PCM_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  context.mono =
      heap_caps_malloc(PLAYER_PCM_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (context.input == NULL || context.pcm == NULL || context.mono == NULL) {
    ESP_LOGE(TAG, "Cannot allocate playback buffers in PSRAM");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  context.file = fopen(path, "rb");
  if (context.file == NULL) {
    error = ESP_ERR_NOT_FOUND;
    goto cleanup;
  }
  ESP_LOGI(TAG, "Playback started");
  led_signal_info();
  error =
      strcasecmp(path + strlen(path) - 4, ".wav") == 0 ? play_wav(&context) : play_mp3(&context);
cleanup:
  if (context.has_audio) {
    while (audio_i2s_stream_stop_checked() != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(PLAYER_CLEANUP_MS));
  }
  if (context.file != NULL && fclose(context.file) != 0 && error == ESP_OK)
    error = ESP_FAIL;
  free(context.input);
  free(context.pcm);
  free(context.mono);
  free(path);
  if (power)
    power_manager_no_sleep_release();
  context.status.active = false;
  context.status.paused = false;
  context.status.error = error;
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Playback stopped: %s", esp_err_to_name(error));
    led_signal_warning();
  } else {
    ESP_LOGI(TAG, "Playback stopped");
    led_signal_info();
  }
  publish(&context.status);
  vTaskDeleteWithCaps(NULL);
}

esp_err_t media_player_start(const char *path, const void *owner) {
  if (path == NULL || owner == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t length = strnlen(path, MEDIA_PLAYER_PATH_MAX);
  if (length >= MEDIA_PLAYER_PATH_MAX || length <= strlen("/sdcard/") ||
      (strncmp(path, "/sdcard/", strlen("/sdcard/")) != 0 &&
       strncmp(path, "/assets/", strlen("/assets/")) != 0) ||
      strstr(path, "..") != NULL || strchr(path, '\\') != NULL ||
      (strcasecmp(path + length - 4, ".wav") != 0 && strcasecmp(path + length - 4, ".mp3") != 0))
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_status.active) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_status = (media_player_status_t){.active = true};
  s_owner = owner;
  atomic_store(&s_stop, false);
  atomic_store(&s_pause, false);
  atomic_store(&s_seek_pending, false);
  s_seek_ms = 0;
  s_is_wav = strcasecmp(path + length - 4, ".wav") == 0;
  portEXIT_CRITICAL(&s_lock);
  char *copy = heap_caps_malloc(length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (copy == NULL) {
    ESP_LOGE(TAG, "Cannot allocate playback path");
    goto failure;
  }
  memcpy(copy, path, length + 1);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "media_player",
                                      PLAYER_STACK_BYTES,
                                      copy,
                                      SYS_PRIO_SERVICE_LO,
                                      NULL,
                                      SYS_CORE_UI,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    free(copy);
    ESP_LOGE(TAG, "Cannot create playback worker");
    goto failure;
  }
  return ESP_OK;
failure: {
  media_player_status_t status = {.error = ESP_ERR_NO_MEM};
  publish(&status);
  return ESP_ERR_NO_MEM;
}
}
